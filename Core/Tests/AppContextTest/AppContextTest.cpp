// AppContextTest: the application context (Core/App) against fakes.
//   AppContextTest.exe        -> "ALL OK (0 failures)"

#include "Core/App/AppContext.h"
#include "Core/App/ModelInstaller.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace LanguageTrainer::core;
using namespace LanguageTrainer::core::app;
namespace fs = std::filesystem;

namespace
{
	int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	typedef std::chrono::steady_clock TClock;

	// ---- fakes ---------------------------------------------------------------------------

	class CFakePlayer final : public audio::IAudioPlayer
	{
	public:
		void SetListener(audio::IAudioPlayerListener*) override {}
		void SetPlaybackDevice(audio::IAudioPlaybackDevicePtr) override {}
		audio::IAudioPlaybackDevicePtr GetPlaybackDevice() const override { return nullptr; }
		void Play(audio::SAudioClipPtr clip) override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			played.push_back(clip);
		}
		void Stop() override {}
		bool WaitFinished(uint32_t) override { return true; }
		bool IsPlaying() const override { return false; }   // every clip ends at once
		double GetPositionSeconds() const override { return 0.0; }
		double GetDurationSeconds() const override { return 0.0; }

		size_t Count()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return played.size();
		}

	private:
		std::mutex m_mutex;
		std::vector<audio::SAudioClipPtr> played;
	};

	// Stop() delivers a one-second take whose first sample is 0 ("hello" read well).
	class CFakeRecorder final : public audio::IRecorder
	{
	public:
		void SetListener(audio::IRecorderListener* listener) override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_listener = listener;
		}
		void SetCaptureDevice(audio::IAudioCaptureDevicePtr) override {}
		audio::IAudioCaptureDevicePtr GetCaptureDevice() const override { return nullptr; }

		void Start(const audio::SRecorderParams& params) override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			lastParams = params;
			m_recording = true;
		}

		void Stop() override
		{
			audio::IRecorderListener* listener = nullptr;
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_recording)
					return;
				m_recording = false;
				listener = m_listener;
			}
			auto take = std::make_shared<audio::SUtterance>();
			take->samples.assign(16000, 0.0f);
			take->speechDetected = true;
			if (m_thread.joinable())
				m_thread.join();
			m_thread = std::thread([listener, take]() { listener->OnRecordFinished(take); });
		}

		void Cancel() override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_recording = false;
		}

		bool IsRecording() const override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_recording;
		}

		~CFakeRecorder() override
		{
			if (m_thread.joinable())
				m_thread.join();
		}

		audio::SRecorderParams lastParams;

	private:
		mutable std::mutex m_mutex;
		audio::IRecorderListener* m_listener = nullptr;
		bool m_recording = false;
		std::thread m_thread;
	};

	// Which models are "on disk" is a set the test edits.
	class CFakeModelStore final : public models::IModelStore
	{
	public:
		std::vector<models::SModelInfo> GetCatalog() const override { return catalog; }
		std::string GetRoot() const override { return "fake-root"; }
		bool IsInstalled(const std::string& id) const override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_installed.count(id) != 0;
		}
		std::string GetPath(const std::string& id) const override { return "fake-root/" + id; }
		models::EInstallRoute GetInstallRoute(const std::string& id, std::string& reason) override
		{
			if (id == unavailable)
			{
				reason = "Python lacks torch";
				return models::EInstallRoute::None;
			}
			return models::EInstallRoute::Download;
		}
		// Reports progress for each model; 'hold' keeps it downloading until cancelled or released.
		bool Install(const std::vector<std::string>& ids, common::IProgressListener* progress, const common::ICancelToken* cancel) override
		{
			for (const std::string& id : ids)
			{
				if (id == failing)
					throw CommonLib::CExcBase("HTTP 503 for " + id);
				if (progress != nullptr)
				{
					progress->OnProgress(id + ": model.onnx", 50, 100);
					progress->OnProgress("converting " + id, 0, 0);
				}
				while (hold && !common::IsCancelled(cancel))
					std::this_thread::sleep_for(std::chrono::milliseconds(2));
				if (common::IsCancelled(cancel))
					return false;
				std::lock_guard<std::mutex> lock(m_mutex);
				m_installed.insert(id);
			}
			return true;
		}
		std::vector<models::SModelInfo> catalog;
		std::string unavailable;
		std::string failing;
		std::atomic<bool> hold{ false };
		void Remove(const std::string& id)
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_installed.erase(id);
		}

	private:
		mutable std::mutex m_mutex;
		std::set<std::string> m_installed;
	};

	// Hears "h ə l oʊ" in everything.
	class CFakeRecognizer final : public asr::IPhonemeRecognizer
	{
	public:
		std::string GetModelName() const override { return "fake"; }
		void WarmUp() override {}
		asr::SRecognitionResult Recognize(const float*, size_t count, const common::ICancelToken* cancel) override
		{
			asr::SRecognitionResult result;
			if (!common::IsCancelled(cancel) && count > 0)
			{
				for (const char* ipa : { "h", "ə", "l", "oʊ" })
				{
					asr::SRecognizedPhone phone;
					phone.ipa = ipa;
					phone.confidence = 0.9f;
					result.phones.push_back(phone);
				}
			}
			return result;
		}
	};

	class CFakeRecognizerFactory final : public asr::IPhonemeRecognizerFactory
	{
	public:
		std::vector<asr::EExecutionProvider> GetAvailableProviders() const override { return { asr::EExecutionProvider::Cpu }; }
		asr::IPhonemeRecognizerPtr CreateRecognizer(const asr::SRecognizerConfig& config) override
		{
			creates += 1;
			lastPath = config.modelPath;
			lastThreads = config.threads;
			if (fail)
				throw CommonLib::CExcBase("model.onnx is damaged");
			while (hold)
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			return std::make_shared<CFakeRecognizer>();
		}
		std::atomic<int> creates{ 0 };
		std::atomic<bool> fail{ false };
		std::atomic<bool> hold{ false };
		std::string lastPath;
		uint32_t lastThreads = 0;
	};

	class CFakeSynthesizer final : public tts::ISpeechSynthesizer
	{
	public:
		explicit CFakeSynthesizer(std::string language) : m_language(std::move(language)) {}
		std::string GetBackendName() const override { return "fake " + m_language; }
		std::vector<tts::SVoice> GetVoices() const override
		{
			tts::SVoice voice;
			voice.id = m_language == "en-british" ? "bf_emma" : "af_heart";
			return { voice };
		}
		audio::SAudioClipPtr Synthesize(const std::string& text, const tts::SSynthesisOptions&, const common::ICancelToken*) override
		{
			std::vector<float> samples(text.size() * 240, 0.05f);
			return std::make_shared<audio::SAudioClip>(std::move(samples), audio::SAudioFormat(24000, 1));
		}

	private:
		std::string m_language;
	};

	class CFakeSynthesizerFactory final : public tts::ISpeechSynthesizerFactory
	{
	public:
		tts::ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile& language, common::IProgressListener* progress) override
		{
			creates += 1;
			if (progress != nullptr)
				progress->OnProgress("fake voice", 1, 2);
			if (fail)
				throw CommonLib::CExcBase("voice file missing");
			return std::make_shared<CFakeSynthesizer>(language.id);
		}
		std::atomic<int> creates{ 0 };
		std::atomic<bool> fail{ false };
	};

	// "hello" -> h ə l o, anything else -> ɛ k s.
	class CFakePhonemizer final : public phonetics::IPhonemizer
	{
	public:
		explicit CFakePhonemizer(std::string voice) : m_voice(std::move(voice)) {}
		std::string GetVoice() const override { return m_voice; }
		std::string GetVersion() const override { return "fake"; }
		phonetics::TWordPhonemes Phonemize(const std::string& text) override
		{
			phonetics::TWordPhonemes words(1);
			words[0].word = text;
			if (text == "hello")
				words[0].phones = { "h", "ə", "l", "o" };
			else
				words[0].phones = { "ɛ", "k", "s" };
			return words;
		}

	private:
		std::string m_voice;
	};

	class CFakePhonemizerFactory final : public phonetics::IPhonemizerFactory
	{
	public:
		phonetics::IPhonemizerPtr CreatePhonemizer(const std::string& voice) override
		{
			creates += 1;
			return std::make_shared<CFakePhonemizer>(voice);
		}
		std::atomic<int> creates{ 0 };
	};

	class CCountingListener final : public IAppContextListener
	{
	public:
		void OnSettingsChanged(ESettingsGroup group) override
		{
			settings += 1;
			lastGroup = group;
		}
		void OnResourcesChanged() override { resources += 1; }
		std::atomic<int> settings{ 0 };
		std::atomic<int> resources{ 0 };
		std::atomic<ESettingsGroup> lastGroup{ ESettingsGroup::Audio };
	};

	// ---- the rig -------------------------------------------------------------------------

	// A fresh data folder under the system temp folder, removed at the end.
	struct STempDir
	{
		fs::path path;
		STempDir()
		{
			static std::atomic<int> counter{ 0 };
			path = fs::temp_directory_path() / ("ltctx_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())
				+ "_" + std::to_string(counter++));
			fs::create_directories(path);
		}
		~STempDir()
		{
			std::error_code ec;
			fs::remove_all(path, ec);
		}
	};

	class CFakeSpeechToText final : public stt::ISpeechToText
	{
	public:
		std::string GetBackendName() const override { return "fake"; }
		stt::STranscript Transcribe(const std::vector<float>&, const std::string& languageCode, common::IProgressListener*,
			const common::ICancelToken*) override
		{
			stt::STranscript transcript;
			transcript.text = "the cat sat on the mat (" + languageCode + ")";
			return transcript;
		}
	};

	class CFakeSpeechToTextFactory final : public stt::ISpeechToTextFactory
	{
	public:
		stt::ISpeechToTextPtr Create(const stt::SSpeechToTextConfig& config) override
		{
			++creates;
			lastConfig = config;
			return std::make_shared<CFakeSpeechToText>();
		}

		std::atomic<int> creates{ 0 };
		stt::SSpeechToTextConfig lastConfig;
	};

	class CFakeLanguageModel final : public llm::ILanguageModel
	{
	public:
		std::string GetName() const override { return "fake"; }
		bool IsReady() override { return true; }
		std::string Complete(const std::vector<llm::SChatMessage>&, const llm::SGenerationParams&, const common::ICancelToken*) override
		{
			return "SCORE: 90\nSUMMARY: Well told.\nMISSING:\nnone\nWRONG:\nnone\nLANGUAGE:\nnone";
		}
	};

	class CFakeLanguageModelFactory final : public llm::ILanguageModelFactory
	{
	public:
		llm::ILanguageModelPtr Create(const llm::SLanguageModelConfig& config) override
		{
			++creates;
			lastConfig = config;
			return std::make_shared<CFakeLanguageModel>();
		}

		std::atomic<int> creates{ 0 };
		llm::SLanguageModelConfig lastConfig;
	};

	struct SRig
	{
		std::shared_ptr<CFakeLanguageModelFactory> languageModels = std::make_shared<CFakeLanguageModelFactory>();
		std::shared_ptr<CFakeSpeechToTextFactory> speechToText = std::make_shared<CFakeSpeechToTextFactory>();
		std::shared_ptr<CFakePlayer> player = std::make_shared<CFakePlayer>();
		std::shared_ptr<CFakeRecorder> recorder = std::make_shared<CFakeRecorder>();
		std::shared_ptr<CFakeModelStore> store = std::make_shared<CFakeModelStore>();
		std::shared_ptr<CFakeRecognizerFactory> recognizers = std::make_shared<CFakeRecognizerFactory>();
		std::shared_ptr<CFakeSynthesizerFactory> synthesizers = std::make_shared<CFakeSynthesizerFactory>();
		std::shared_ptr<CFakePhonemizerFactory> phonemizers = std::make_shared<CFakePhonemizerFactory>();

		SAppContextConfig Config(const fs::path& dataDir) const
		{
			SAppContextConfig config;
			config.paths.dataDir = dataDir.u8string();
			config.paths.resourceDir = dataDir.u8string();
			config.recorder = recorder;
			config.player = player;
			config.modelStore = store;
			config.recognizerFactory = recognizers;
			config.synthesizerFactory = synthesizers;
			config.phonemizerFactory = phonemizers;
			config.speechToTextFactory = speechToText;
			config.languageModelFactory = languageModels;
			return config;
		}

		void InstallAll()
		{
			store->Install({ "wav2vec2-phoneme", "kokoro-en" }, nullptr, nullptr);
		}
	};

	bool WaitFor(const std::function<bool()>& condition)
	{
		const auto until = TClock::now() + std::chrono::seconds(3);
		while (TClock::now() < until)
		{
			if (condition())
				return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return condition();
	}

	template <typename F>
	bool Throws(F&& call)
	{
		try
		{
			call();
		}
		catch (const std::exception&)
		{
			return true;
		}
		return false;
	}

	// ---- tests ---------------------------------------------------------------------------

	void TestPathsAndDefaults()
	{
		const SAppPaths defaults = GetDefaultAppPaths();
		CHECK(!defaults.resourceDir.empty() && !defaults.dataDir.empty());
		CHECK(fs::u8path(defaults.settingsFile).filename() == "settings.json");
		CHECK(fs::u8path(defaults.modelsDir).parent_path() == fs::u8path(defaults.dataDir));

		STempDir temp;
		SRig rig;
		IAppContextPtr context = CreateAppContext(rig.Config(temp.path / "nested" / "data"));
		const SAppPaths paths = context->GetPaths();
		CHECK(fs::is_directory(fs::u8path(paths.dataDir)));            // created
		CHECK(fs::u8path(paths.settingsFile) == fs::u8path(paths.dataDir) / "settings.json");
		CHECK(fs::u8path(paths.databaseFile) == fs::u8path(paths.dataDir) / "progress.db");

		// defaults
		CHECK(context->GetLanguage()->id == "en-american");
		CHECK(context->GetLanguages()->GetLanguages().size() == 2);
		CHECK(context->GetLearningSettings().autoPlayPrompt && context->GetLearningSettings().playBackTake);
		CHECK(context->GetLanguageSettings().promptSpeed == 1.0 && context->GetLanguageSettings().level == 3);
		CHECK(context->GetAudioSettings().recorder.maxLengthMs == 120000);
		CHECK(context->GetRecorder() == rig.recorder && context->GetPlayer() == rig.player);
		CHECK(context->GetModelStore() == rig.store);

		const std::vector<std::string> needed = context->GetModelsFor("en-british");
		CHECK(needed.size() == 3 && needed[0] == "wav2vec2-phoneme" && needed[1] == "kokoro-en" && needed[2] == "whisper-base-en");
		CHECK(context->GetModelsFor("xx").empty());
	}

	void TestSettingsPersist()
	{
		STempDir temp;
		SRig rig;
		CCountingListener listener;
		{
			IAppContextPtr context = CreateAppContext(rig.Config(temp.path));
			context->AddListener(&listener);

			SAudioSettings audio = context->GetAudioSettings();
			audio.microphoneId = "mic-\xC4\x8D";                       // non-ASCII survives
			audio.recorder.silenceTimeoutMs = 2000;
			context->SetAudioSettings(audio);
			CHECK(listener.settings == 1 && listener.lastGroup == ESettingsGroup::Audio);

			SLearningSettings learning = context->GetLearningSettings();
			learning.languageId = "en-british";
			learning.playBackTake = false;
			learning.languages["en-british"].voice = "bm_george";
			learning.languages["en-british"].promptSpeed = 0.9;
			learning.languages["en-american"].level = 5;
			context->SetLearningSettings(learning);
			CHECK(context->GetLanguage()->id == "en-british");
			CHECK(context->GetLanguageSettings().voice == "bm_george");

			SModelSettings models = context->GetModelSettings();
			models.threads = 4;
			models.python = "C:/py/python.exe";
			models.seedDir = "D:/hf";
			context->SetModelSettings(models);
			CHECK(listener.settings == 3 && listener.lastGroup == ESettingsGroup::Models);

			// invalid values are refused and change nothing
			audio.recorder.maxLengthMs = 10;
			CHECK(Throws([&]() { context->SetAudioSettings(audio); }));
			learning.languages["en-british"].promptSpeed = 9.0;
			CHECK(Throws([&]() { context->SetLearningSettings(learning); }));
			learning.languages["en-british"].promptSpeed = 0.9;
			learning.languageId = "klingon";
			CHECK(Throws([&]() { context->SetLearningSettings(learning); }));
			CHECK(context->GetLanguage()->id == "en-british");
			CHECK(context->GetAudioSettings().recorder.maxLengthMs == 120000);
			CHECK(listener.settings == 3);
			context->RemoveListener(&listener);
		}
		CHECK(fs::exists(temp.path / "settings.json"));
		CHECK(!fs::exists(temp.path / "settings.json.tmp"));

		// a new context reads them back
		{
			SRig second;
			IAppContextPtr context = CreateAppContext(second.Config(temp.path));
			CHECK(context->GetStatus().settingsProblem.empty());
			CHECK(context->GetAudioSettings().microphoneId == "mic-\xC4\x8D");
			CHECK(context->GetAudioSettings().recorder.silenceTimeoutMs == 2000);
			CHECK(context->GetLanguage()->id == "en-british");
			CHECK(!context->GetLearningSettings().playBackTake);
			CHECK(context->GetLanguageSettings().voice == "bm_george" && context->GetLanguageSettings().promptSpeed == 0.9);
			CHECK(context->GetLearningSettings().languages.at("en-american").level == 5);
			CHECK(context->GetModelSettings().threads == 4);
			CHECK(context->GetModelSettings().python == "C:/py/python.exe" && context->GetModelSettings().seedDir == "D:/hf");
		}

		// a damaged file: defaults, a notice, and the next save repairs it
		{
			std::ofstream(temp.path / "settings.json", std::ios::trunc) << "{ \"audio\": [broken";
			SRig third;
			IAppContextPtr context = CreateAppContext(third.Config(temp.path));
			CHECK(!context->GetStatus().settingsProblem.empty());
			CHECK(context->GetLanguage()->id == "en-american");
			context->SetAudioSettings(context->GetAudioSettings());
			CHECK(context->GetStatus().settingsProblem.empty());
		}
		// values out of range and of the wrong type in the file fall back one by one
		{
			std::ofstream(temp.path / "settings.json", std::ios::trunc)
				<< "{ \"audio\": { \"microphone\": \"m1\", \"recorder\": { \"maxLengthMs\": 5 } },"
				<< "  \"learning\": { \"language\": 7, \"playBackTake\": false,"
				<< "     \"languages\": { \"en-american\": { \"promptSpeed\": 50, \"voice\": \"am_adam\" } } },"
				<< "  \"future\": { \"x\": 1 } }";
			SRig fourth;
			IAppContextPtr context = CreateAppContext(fourth.Config(temp.path));
			CHECK(context->GetStatus().settingsProblem.empty());
			CHECK(context->GetAudioSettings().microphoneId == "m1");
			CHECK(context->GetAudioSettings().recorder.maxLengthMs == 120000);
			CHECK(context->GetLanguage()->id == "en-american" && !context->GetLearningSettings().playBackTake);
			CHECK(context->GetLanguageSettings().promptSpeed == 1.0 && context->GetLanguageSettings().voice.empty());
		}
		// saveSettings = false: nothing is read or written
		{
			STempDir other;
			SRig fifth;
			SAppContextConfig config = fifth.Config(other.path);
			config.saveSettings = false;
			IAppContextPtr context = CreateAppContext(config);
			SLearningSettings learning = context->GetLearningSettings();
			learning.languageId = "en-british";
			context->SetLearningSettings(learning);
			CHECK(context->GetLanguage()->id == "en-british");
			CHECK(!fs::exists(other.path / "settings.json"));
		}
	}

	void TestLoading()
	{
		STempDir temp;
		SRig rig;
		CCountingListener listener;
		IAppContextPtr context = CreateAppContext(rig.Config(temp.path));
		context->AddListener(&listener);

		// nothing installed
		SContextStatus status = context->GetStatus();
		CHECK(status.languageId == "en-american");
		CHECK(status.recognizer.state == EResourceState::NotInstalled && status.recognizer.modelId == "wav2vec2-phoneme");
		CHECK(status.synthesizer.state == EResourceState::NotInstalled && status.synthesizer.modelId == "kokoro-en");
		CHECK(!status.IsReady());
		CHECK(!context->LoadResources());
		CHECK(context->GetVoices().empty());

		// installed: loads in the background, once
		rig.InstallAll();
		rig.recognizers->hold = true;
		CHECK(context->LoadResources());
		CHECK(WaitFor([&]() { return context->GetStatus().recognizer.state == EResourceState::Loading; }));
		CHECK(!context->LoadResources());   // already loading
		rig.recognizers->hold = false;
		CHECK(WaitFor([&]() { return context->GetStatus().IsReady(); }));
		CHECK(rig.recognizers->creates == 1 && rig.synthesizers->creates == 1);
		CHECK(rig.recognizers->lastPath == "fake-root/wav2vec2-phoneme");
		CHECK(listener.resources > 0);
		CHECK(context->GetVoices().size() == 1 && context->GetVoices()[0].id == "af_heart");
		CHECK(WaitFor([&]() { return !context->LoadResources(); }));   // everything is loaded

		// another language: only the synthesizer is replaced
		SLearningSettings learning = context->GetLearningSettings();
		learning.languageId = "en-british";
		context->SetLearningSettings(learning);
		CHECK(WaitFor([&]() { const SContextStatus s = context->GetStatus(); return s.languageId == "en-british" && s.IsReady(); }));
		CHECK(rig.recognizers->creates == 1 && rig.synthesizers->creates == 2);
		CHECK(context->GetVoices().size() == 1 && context->GetVoices()[0].id == "bf_emma");

		// the phonemizer follows the language and is made once per voice
		phonetics::IPhonemizerPtr british = context->GetPhonemizer();
		CHECK(british && british->GetVoice() == "en-gb");
		CHECK(context->GetPhonemizer() == british && rig.phonemizers->creates == 1);

		// new runtime options drop the loaded models; the next load uses them
		SModelSettings models = context->GetModelSettings();
		models.threads = 2;
		context->SetModelSettings(models);
		CHECK(context->GetStatus().recognizer.state == EResourceState::Installed);
		CHECK(context->LoadResources());
		CHECK(WaitFor([&]() { return context->GetStatus().IsReady(); }));
		CHECK(rig.recognizers->creates == 2 && rig.recognizers->lastThreads == 2);

		// a failing load is reported, and LoadResources() tries again
		models.threads = 3;
		context->SetModelSettings(models);
		rig.recognizers->fail = true;
		rig.synthesizers->fail = true;
		CHECK(context->LoadResources());
		CHECK(WaitFor([&]() { const SContextStatus s = context->GetStatus();
			return s.recognizer.state == EResourceState::Failed && s.synthesizer.state == EResourceState::Failed; }));
		CHECK(context->GetStatus().recognizer.error.find("damaged") != std::string::npos);
		CHECK(context->GetStatus().synthesizer.error.find("voice file missing") != std::string::npos);
		rig.recognizers->fail = false;
		rig.synthesizers->fail = false;
		CHECK(WaitFor([&]() { return context->LoadResources(); }));
		CHECK(WaitFor([&]() { return context->GetStatus().IsReady(); }));
		context->RemoveListener(&listener);
	}

	void TestSession()
	{
		STempDir temp;
		SRig rig;
		rig.InstallAll();
		IAppContextPtr context = CreateAppContext(rig.Config(temp.path));

		SLearningSettings learning = context->GetLearningSettings();
		learning.playBackTake = false;
		learning.languages["en-american"].voice = "af_heart";
		context->SetLearningSettings(learning);
		SAudioSettings audio = context->GetAudioSettings();
		audio.recorder.silenceTimeoutMs = 1500;
		context->SetAudioSettings(audio);

		// The session loads the shared models through the context (nothing was loaded yet).
		session::ITrainingSessionPtr session = context->CreateTrainingSession();
		auto state = [&]() { return session->GetStatus().state; };
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Idle; }));
		CHECK(context->GetStatus().IsReady());
		CHECK(rig.recognizers->creates == 1 && rig.synthesizers->creates == 1);
		CHECK(session->GetStatus().scoring);
		CHECK(session->GetConfig().voice == "af_heart" && !session->GetConfig().playBackTake);

		// one phrase, one take, a score
		CHECK(session->SetPhrase("hello"));
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Ready; }));
		CHECK(session->GetStatus().prompt != nullptr && rig.player->Count() == 1);
		CHECK(session->StartAttempt());
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Recording && rig.recorder->IsRecording(); }));
		CHECK(rig.recorder->lastParams.silenceTimeoutMs == 1500);
		session->StopAttempt();
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Ready && session->GetStatus().lastAttempt; }));
		const session::SAttemptPtr attempt = session->GetStatus().lastAttempt;
		CHECK(attempt && attempt->mark.scored && attempt->result.passed);

		// a second session shares the loaded models
		session.reset();
		session = context->CreateTrainingSession();
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Idle; }));
		CHECK(rig.recognizers->creates == 1 && rig.synthesizers->creates == 1);
		session.reset();

		// without a recognizer model: takes are accepted unscored; without a voice model: no prompts
		rig.store->Remove("wav2vec2-phoneme");
		rig.store->Remove("kokoro-en");
		SModelSettings models = context->GetModelSettings();
		models.threads = 1;                       // drops the loaded models
		context->SetModelSettings(models);
		session = context->CreateTrainingSession();
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Idle; }));
		CHECK(!session->GetStatus().scoring);
		CHECK(session->SetPhrase("hello"));
		CHECK(WaitFor([&]() { return state() == session::ESessionState::Ready; }));
		CHECK(session->GetStatus().prompt == nullptr);
		CHECK(context->GetStatus().synthesizer.state == EResourceState::NotInstalled);

		// a session outlives the context safely: its models stay, new loads are refused
		rig.InstallAll();
		context.reset();
		CHECK(session->GetStatus().state == session::ESessionState::Ready);
		session.reset();
	}

	void TestDictation()
	{
		STempDir temp;
		SRig rig;
		rig.InstallAll();
		{
			IAppContextPtr context = CreateAppContext(rig.Config(temp.path));
			SLearningSettings learning = context->GetLearningSettings();
			CHECK(learning.dictation.repeats == 1 && learning.dictation.partWords == 3 && learning.dictation.pause == dictation::EPause::Normal);
			learning.dictation.repeats = 3;
			learning.dictation.dictationSpeed = 0.6;
			learning.dictation.pause = dictation::EPause::Long;
			learning.languages["en-american"].voice = "af_heart";
			context->SetLearningSettings(learning);
			learning.dictation.repeats = 9;
			CHECK(Throws([&]() { context->SetLearningSettings(learning); }));

			// the reader takes the language, the voice and the options; it loads the voice model itself
			dictation::IDictationReaderPtr reader = context->CreateDictationReader();
			const dictation::SReaderConfig config = reader->GetConfig();
			CHECK(config.language && config.language->id == "en-american" && config.voice == "af_heart");
			CHECK(config.options.repeats == 3 && config.options.dictationSpeed == 0.6);
			CHECK(rig.synthesizers->creates == 0);
			const size_t played = rig.player->Count();
			CHECK(reader->Start("Hello there.", dictation::EReadMode::Listen));
			CHECK(WaitFor([&]() { return rig.player->Count() > played; }));
			CHECK(rig.synthesizers->creates == 1 && context->GetStatus().synthesizer.state == EResourceState::Ready);
			reader->Stop();
		}
		{
			IAppContextPtr context = CreateAppContext(rig.Config(temp.path));
			const dictation::SDictationOptions options = context->GetLearningSettings().dictation;
			CHECK(options.repeats == 3 && options.dictationSpeed == 0.6 && options.pause == dictation::EPause::Long && !options.sentenceFirst);
		}
		{
			// values saved for the earlier way of dictating (no "style") are not taken; the speed is
			std::ofstream(temp.path / "settings.json", std::ios::trunc)
				<< "{ \"learning\": { \"dictation\": { \"speed\": 1.2, \"repeats\": 2, \"wordPause\": 1.0, \"partWords\": 5 } } }";
			IAppContextPtr context = CreateAppContext(rig.Config(temp.path));
			const dictation::SDictationOptions options = context->GetLearningSettings().dictation;
			CHECK(options.speed == 1.2 && options.repeats == 1 && options.wordPause == 0.0 && options.partWords == 3);
		}
	}

	void TestRetelling()
	{
		STempDir temp;
		SRig rig;
		rig.InstallAll();
		IAppContextPtr context = CreateAppContext(rig.Config(temp.path));

		// the model is not installed: the session opens, a retelling says why it is not judged
		CHECK(context->GetSpeechToTextProblem().find("not installed") != std::string::npos);
		retelling::IRetellingSessionPtr session = context->CreateRetellingSession();
		session->SetSourceText("The cat sat on the mat.");
		CHECK(session->StartRecording());
		CHECK(rig.recorder->lastParams.silenceTimeoutMs >= 8000 && rig.recorder->lastParams.maxLengthMs >= 300000);
		CHECK(session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().messageId == 1; }));
		CHECK(session->GetStatus().messageIsError && session->GetStatus().message.find("not installed") != std::string::npos);
		CHECK(rig.speechToText->creates == 0);

		// installed: loaded once from the model's file, with the settings' threads, and shared
		rig.store->Install({ "whisper-base-en" }, nullptr, nullptr);
		CHECK(context->GetSpeechToTextProblem().empty());
		SModelSettings models = context->GetModelSettings();
		models.threads = 3;
		context->SetModelSettings(models);
		for (int i = 0; i < 2; ++i)
		{
			CHECK(session->StartRecording() && session->Stop());
			CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == uint64_t(i + 1); }));
		}
		const retelling::SRetellingAttemptPtr attempt = session->GetStatus().attempt;
		CHECK(attempt->transcript == "the cat sat on the mat (en)" && attempt->result.score == 100.0);
		CHECK(rig.speechToText->creates == 1 && rig.speechToText->lastConfig.threads == 3);
		CHECK(fs::u8path(rig.speechToText->lastConfig.modelFile) == fs::u8path("fake-root/whisper-base-en") / "ggml-base.en.bin");

		// other model options: loaded again for the next retelling
		models.threads = 2;
		context->SetModelSettings(models);
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 3; }));
		CHECK(rig.speechToText->creates == 2 && rig.speechToText->lastConfig.threads == 2);
		// judged with the language model: a setting, kept; the model is needed only then
		CHECK(session->GetCheck() == retelling::ERetellingCheck::KeyWords && session->GetStatus().attempt->feedback.IsEmpty());
		CHECK(context->GetModelsFor("en-american").size() == 3);
		session.reset();
		SLearningSettings learning = context->GetLearningSettings();
		learning.retellingCheck = retelling::ERetellingCheck::LanguageModel;
		context->SetLearningSettings(learning);
		const std::vector<std::string> needed = context->GetModelsFor("en-american");
		CHECK(needed.size() == 4 && needed[3] == "qwen3-4b");
		CHECK(context->GetLanguageModelProblem().find("not installed") != std::string::npos);
		session = context->CreateRetellingSession();
		session->SetSourceText("The cat sat on the mat.");
		CHECK(session->GetCheck() == retelling::ERetellingCheck::LanguageModel);
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt != nullptr; }));
		CHECK(session->GetStatus().attempt->feedbackProblem.find("not installed") != std::string::npos && rig.languageModels->creates == 0);
		rig.store->Install({ "qwen3-4b" }, nullptr, nullptr);
		CHECK(context->GetLanguageModelProblem().empty());
		for (int i = 0; i < 2; ++i)
		{
			CHECK(session->StartRecording() && session->Stop());
			CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == uint64_t(i + 2); }));
		}
		CHECK(session->GetStatus().attempt->feedback.score == 90 && session->GetStatus().attempt->feedback.summary == "Well told.");
		CHECK(rig.languageModels->creates == 1 && rig.languageModels->lastConfig.threads == 2 && !rig.languageModels->lastConfig.useGpu);

		// on the graphics card: a setting, kept; both engines are loaded again with it
		models = context->GetModelSettings();
		CHECK(!models.gpu);
		models.gpu = true;
		context->SetModelSettings(models);
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 4; }));
		CHECK(rig.languageModels->creates == 2 && rig.languageModels->lastConfig.useGpu && rig.speechToText->lastConfig.useGpu);
		CHECK(CreateAppContext(rig.Config(temp.path))->GetModelSettings().gpu);
		context->GetGpuName();   // whatever this computer has: it must not fail
		CHECK(fs::u8path(rig.languageModels->lastConfig.modelFile) == fs::u8path("fake-root/qwen3-4b") / "Qwen3-4B-Q4_K_M.gguf");
		session.reset();
		CHECK(CreateAppContext(rig.Config(temp.path))->GetLearningSettings().retellingCheck == retelling::ERetellingCheck::LanguageModel);

		// a build without the engine
		SAppContextConfig config = rig.Config(temp.path);
		config.speechToTextFactory = nullptr;
		if (!stt::CreateWhisperFactory())
			CHECK(CreateAppContext(config)->GetSpeechToTextProblem().find("whisper.cpp") != std::string::npos);
	}

	void TestInstaller()
	{
		auto store = std::make_shared<CFakeModelStore>();
		for (const char* id : { "wav2vec2-phoneme", "kokoro-en", "extra" })
		{
			models::SModelInfo info;
			info.id = id;
			info.displayName = std::string("Model ") + id;
			info.usage = "asr";
			models::SModelFile file;
			file.relativePath = "model.onnx";
			file.size = 1000;
			info.files.push_back(file);
			store->catalog.push_back(info);
		}
		store->unavailable = "extra";
		typedef CModelInstaller::EState EState;
		typedef CModelInstaller::EResult EResult;
		{
			CModelInstaller installer([store]() { return models::IModelStorePtr(store); });
			CHECK(!installer.GetStatus().checked);
			CHECK(installer.Refresh());
			CHECK(WaitFor([&]() { return installer.GetStatus().state == EState::Idle; }));
			CModelInstaller::SStatus status = installer.GetStatus();
			CHECK(status.checked && status.checkCount == 1 && status.models.size() == 3 && status.root == "fake-root");
			CHECK(!status.models[0].installed && status.models[0].route == models::EInstallRoute::Download && status.models[0].size == 1000);
			CHECK(status.models[0].path == "fake-root/wav2vec2-phoneme" && status.models[0].name == "Model wav2vec2-phoneme");
			CHECK(status.models[2].route == models::EInstallRoute::None && status.models[2].reason == "Python lacks torch");

			// one model, held: progress is visible, a second job is refused, Cancel stops it
			store->hold = true;
			CHECK(installer.Install({ "kokoro-en" }));
			CHECK(WaitFor([&]() { return installer.GetStatus().stage == "converting kokoro-en"; }));
			CHECK(!installer.Install({}) && !installer.Refresh());
			status = installer.GetStatus();
			CHECK(status.state == EState::Installing && status.logCount >= 3 && status.total == 0);
			installer.Cancel();
			CHECK(WaitFor([&]() { return installer.GetStatus().state == EState::Idle; }));
			CHECK(installer.GetStatus().lastResult == EResult::Cancelled && !store->IsInstalled("kokoro-en"));
			store->hold = false;

			// a failure is reported, and what did install is listed
			store->failing = "kokoro-en";
			CHECK(installer.Install({ "wav2vec2-phoneme", "kokoro-en" }));
			CHECK(WaitFor([&]() { return installer.GetStatus().state == EState::Idle; }));
			status = installer.GetStatus();
			CHECK(status.lastResult == EResult::Failed && status.error.find("503") != std::string::npos);
			CHECK(status.models[0].installed && !status.models[1].installed);
			store->failing.clear();

			// "all missing": everything not installed is asked for
			store->unavailable.clear();
			CHECK(installer.Install({}));
			CHECK(WaitFor([&]() { return installer.GetStatus().state == EState::Idle; }));
			status = installer.GetStatus();
			CHECK(status.lastResult == EResult::Succeeded && status.error.empty());
			CHECK(status.models[0].installed && status.models[1].installed && status.models[2].installed);
			CHECK(status.log.back() == "Installed.");

			// destroyed while installing: stops, no hang
			store->Remove("extra");
			store->hold = true;
			CHECK(installer.Install({ "extra" }));
			CHECK(WaitFor([&]() { return installer.GetStatus().state == EState::Installing; }));
		}
		CHECK(!store->IsInstalled("extra"));
		CHECK(Throws([]() { CModelInstaller installer(nullptr); }));
	}

	// The real local store: a folder of its own, re-opened when the folder setting changes.
	void TestRealStore()
	{
		STempDir temp;
		SRig rig;
		SAppContextConfig config = rig.Config(temp.path);
		config.modelStore = nullptr;
		IAppContextPtr context = CreateAppContext(config);
		const models::IModelStorePtr first = context->GetModelStore();
		CHECK(fs::u8path(first->GetRoot()) == temp.path / "models");
		CHECK(first->GetCatalog().size() >= 2 && !first->IsInstalled("kokoro-en"));
		std::string reason;
		CHECK(first->GetInstallRoute("kokoro-en", reason) == models::EInstallRoute::Download);
		CHECK(first->GetInstallRoute("wav2vec2-phoneme", reason) == models::EInstallRoute::None && !reason.empty());   // no tools folder

		SModelSettings models = context->GetModelSettings();
		models.root = (temp.path / "elsewhere").u8string();
		context->SetModelSettings(models);
		CHECK(context->GetModelStore() != first);
		CHECK(fs::u8path(context->GetModelStore()->GetRoot()) == temp.path / "elsewhere");
		models.root.clear();
		context->SetModelSettings(models);
		CHECK(fs::u8path(context->GetModelStore()->GetRoot()) == temp.path / "models");
	}
}

int main()
{
#ifdef _WIN32
	SetConsoleOutputCP(CP_UTF8);
#endif
	TestPathsAndDefaults();
	TestSettingsPersist();
	TestLoading();
	TestSession();
	TestDictation();
	TestRetelling();
	TestInstaller();
	TestRealStore();
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
