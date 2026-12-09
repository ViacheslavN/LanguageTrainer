// The application context: owns the settings, the devices, the model store and the loaded
// models, and builds sessions from them. Two locks: m_mutex guards the state (never held
// while a model loads or a listener runs), m_loadMutex makes model loading one at a time.

#include "AppContext.h"

#include "AppSettings.h"
#include "BuiltinLanguages.h"

#include "Core/Audio/AudioPlayer.h"
#include "Core/Audio/AudioRecorder.h"
#include "Core/Downloader/LocalModelStore.h"
#include "Core/Downloader/ModelCatalog.h"
#include "Core/Downloader/PythonModelConverter.h"
#include "Core/Llm/SourceTextPhraseSource.h"
#include "Core/Phonetics/EspeakPhonemizer.h"
#include "Core/Scoring/PronunciationEngine.h"
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
#include "Core/Asr/OnnxPhonemeRecognizerFactory.h"
#include "Core/Tts/KokoroSynthesizer.h"
#endif
#ifdef _WIN32
#include "Core/Audio/Windows/WasapiDeviceFactory.h"
#endif

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <mutex>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			namespace
			{
				namespace fs = std::filesystem;

				class CProgressRelay final : public common::IProgressListener
				{
				public:
					CProgressRelay(std::function<void(const std::string&, double)> report, common::IProgressListener* next)
						: m_report(std::move(report)), m_next(next) {}

					void OnProgress(const std::string& stage, uint64_t done, uint64_t total) override
					{
						m_report(stage, total == 0 ? 0.0 : double(done) / double(total));
						if (m_next != nullptr)
							m_next->OnProgress(stage, done, total);
					}

				private:
					std::function<void(const std::string&, double)> m_report;
					common::IProgressListener* m_next;
				};

				std::string Child(const std::string& directory, const char* name)
				{
					return (fs::u8path(directory) / name).u8string();
				}
			}

			class CAppContext final : public IAppContext, public std::enable_shared_from_this<CAppContext>
			{
			public:
				explicit CAppContext(const SAppContextConfig& config)
					: m_config(config)
				{
					// -- paths: every empty member takes its default --
					const SAppPaths defaults = GetDefaultAppPaths();
					SAppPaths& paths = m_config.paths;
					if (paths.resourceDir.empty())
						paths.resourceDir = defaults.resourceDir;
					if (paths.espeakLibrary.empty())
						paths.espeakLibrary = Child(paths.resourceDir, fs::u8path(defaults.espeakLibrary).filename().u8string().c_str());
					if (paths.toolsDir.empty())
						paths.toolsDir = defaults.toolsDir;
					if (paths.dataDir.empty())
						paths.dataDir = defaults.dataDir;
					if (paths.settingsFile.empty())
						paths.settingsFile = Child(paths.dataDir, "settings.json");
					if (paths.modelsDir.empty())
						paths.modelsDir = Child(paths.dataDir, "models");
					if (paths.databaseFile.empty())
						paths.databaseFile = Child(paths.dataDir, "progress.db");
					if (paths.recordingsDir.empty())
						paths.recordingsDir = Child(paths.dataDir, "recordings");
					try
					{
						fs::create_directories(fs::u8path(paths.dataDir));
					}
					catch (const std::exception& exc)
					{
						throw CommonLib::CExcBase("The data folder '{0}' cannot be created: {1}", paths.dataDir, std::string(exc.what()));
					}

					// -- settings --
					if (m_config.saveSettings)
						m_settings = LoadSettings(paths.settingsFile, m_status.settingsProblem);

					// -- languages --
					m_languages = m_config.languages ? m_config.languages : CreateBuiltinLanguageRegistry();
					m_language = ResolveLanguage(m_settings.learning.languageId);
					if (!m_language)
						throw CommonLib::CExcBase("The language registry has no languages");

					// -- audio --
					m_deviceFactory = m_config.deviceFactory;
#ifdef _WIN32
					if (!m_deviceFactory)
						m_deviceFactory = audio::windows::CreateWasapiDeviceFactory();
#endif
					m_ownRecorder = !m_config.recorder;
					m_ownPlayer = !m_config.player;
					m_recorder = m_config.recorder ? m_config.recorder : std::make_shared<audio::CRecorder>();
					m_player = m_config.player ? m_config.player : std::make_shared<audio::CAudioPlayer>();
					m_devicesDirty = true;
					BindDevices();

					// -- models --
					m_store = m_config.modelStore ? m_config.modelStore : OpenStore(m_settings.models);
					m_recognizerFactory = m_config.recognizerFactory;
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
					if (!m_recognizerFactory)
						m_recognizerFactory = asr::CreateOnnxPhonemeRecognizerFactory();
#endif
					m_phonemizerFactory = m_config.phonemizerFactory;   // null: espeak-ng, loaded when first needed
					m_speechToTextFactory = m_config.speechToTextFactory ? m_config.speechToTextFactory : stt::CreateWhisperFactory();
					m_languageModelFactory = m_config.languageModelFactory ? m_config.languageModelFactory : llm::CreateLlamaFactory();
					RefreshStatus();
				}

				~CAppContext() override
				{
					if (m_worker.joinable())
						m_worker.join();
				}

				// ---- listeners ---------------------------------------------------------------

				void AddListener(IAppContextListener* listener) override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					if (listener != nullptr && std::find(m_listeners.begin(), m_listeners.end(), listener) == m_listeners.end())
						m_listeners.push_back(listener);
				}

				void RemoveListener(IAppContextListener* listener) override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					m_listeners.erase(std::remove(m_listeners.begin(), m_listeners.end(), listener), m_listeners.end());
				}

				// ---- paths and settings ------------------------------------------------------

				SAppPaths GetPaths() const override { return m_config.paths; }

				SAudioSettings GetAudioSettings() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_settings.audio;
				}

				SLearningSettings GetLearningSettings() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_settings.learning;
				}

				SModelSettings GetModelSettings() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_settings.models;
				}

				void SetAudioSettings(const SAudioSettings& settings) override
				{
					Validate(settings);
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const bool devices = settings.microphoneId != m_settings.audio.microphoneId || settings.speakerId != m_settings.audio.speakerId;
						Store([&](SAppSettings& all) { all.audio = settings; });
						m_devicesDirty = m_devicesDirty || devices;
					}
					BindDevices();
					NotifySettings(ESettingsGroup::Audio);
				}

				void SetLearningSettings(const SLearningSettings& settings) override
				{
					for (const auto& item : settings.languages)
						Validate(item.second);
					dictation::Validate(settings.dictation);
					bool languageChanged = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const common::SLanguageProfilePtr language = ResolveLanguage(settings.languageId);
						if (!settings.languageId.empty() && (!language || language->id != settings.languageId))
							throw CommonLib::CExcBase("Settings: there is no language '{0}'", settings.languageId);
						Store([&](SAppSettings& all) { all.learning = settings; });
						languageChanged = language->id != m_language->id;
						m_language = language;
						if (languageChanged)
							RefreshStatusLocked();
					}
					NotifySettings(ESettingsGroup::Learning);
					if (languageChanged)
					{
						NotifyResources();
						LoadResources();   // the new language's synthesizer
					}
				}

				void SetModelSettings(const SModelSettings& settings) override
				{
					Validate(settings);
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const bool rootChanged = settings.root != m_settings.models.root;
						const bool runtimeChanged = settings.provider != m_settings.models.provider || settings.threads != m_settings.models.threads
							|| settings.gpu != m_settings.models.gpu;
						const bool installChanged = settings.python != m_settings.models.python || settings.seedDir != m_settings.models.seedDir;
						models::IModelStorePtr store;
						if ((rootChanged || installChanged) && !m_config.modelStore)
							store = OpenStore(settings);
						Store([&](SAppSettings& all) { all.models = settings; });
						if (store)
							m_store = store;
						if (rootChanged || runtimeChanged)
						{
							// Loaded models stay alive in the sessions that use them; new
							// sessions load from the new place with the new options.
							m_generation += 1;
							m_recognizer.reset();
							m_speechToText.reset();
							m_languageModel.reset();
							m_synthesizer.reset();
							m_synthesizerLanguage.clear();
							m_status.recognizer = SResourceStatus();
							m_status.synthesizer = SResourceStatus();
							RefreshStatusLocked();
						}
					}
					NotifySettings(ESettingsGroup::Models);
					NotifyResources();
				}

				// ---- languages ---------------------------------------------------------------

				common::ILanguageRegistryPtr GetLanguages() const override { return m_languages; }

				common::SLanguageProfilePtr GetLanguage() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_language;
				}

				SLanguageSettings GetLanguageSettings() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return LanguageSettingsLocked(m_language->id);
				}

				// ---- audio ------------------------------------------------------------------

				audio::IAudioDeviceFactoryPtr GetDeviceFactory() const override { return m_deviceFactory; }

				audio::IRecorderPtr GetRecorder() const override
				{
					const_cast<CAppContext*>(this)->BindDevices();   // a change deferred while recording
					return m_recorder;
				}

				audio::IAudioPlayerPtr GetPlayer() const override
				{
					const_cast<CAppContext*>(this)->BindDevices();
					return m_player;
				}

				// ---- models on disk ----------------------------------------------------------

				models::IModelStorePtr GetModelStore() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_store;
				}

				std::vector<std::string> GetModelsFor(const std::string& languageId) const override
				{
					const common::SLanguageProfilePtr language = m_languages->FindLanguage(languageId);
					if (!language)
						return {};
					std::vector<std::string> ids = { RecognizerModelId };
					const std::string synthesizer = GetSynthesizerModelId(*language);
					if (!synthesizer.empty())
						ids.push_back(synthesizer);
					const std::string speechToText = GetSpeechToTextModelId(*language);
					if (!speechToText.empty())
						ids.push_back(speechToText);
					// the language model only when retellings are judged with it (gigabytes)
					bool languageModel = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						languageModel = m_settings.learning.retellingCheck == retelling::ERetellingCheck::LanguageModel;
					}
					if (languageModel)
						ids.push_back(LanguageModelId);
					return ids;
				}

				// ---- models in memory --------------------------------------------------------

				SContextStatus GetStatus() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_status;
				}

				bool LoadResources() override
				{
					common::SLanguageProfilePtr language;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_loading)
							return false;
						RefreshStatusLocked();   // a model may have been installed since
						const bool recognizer = m_status.recognizer.state == EResourceState::Installed || m_status.recognizer.state == EResourceState::Failed;
						const bool synthesizer = m_status.synthesizer.state == EResourceState::Installed || m_status.synthesizer.state == EResourceState::Failed;
						if (!recognizer && !synthesizer)
							return false;
						m_loading = true;
						language = m_language;
					}
					if (m_worker.joinable())
						m_worker.join();   // the previous run has ended (m_loading was false)
					m_worker = std::thread([this, language]()
					{
						// Failures are in the status; the two loads are independent.
						try
						{
							AcquireRecognizer(nullptr);
						}
						catch (const std::exception&)
						{
						}
						try
						{
							AcquireSynthesizer(*language, nullptr);
						}
						catch (const std::exception&)
						{
						}
						bool again = false;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_loading = false;
							again = m_language->id != language->id;   // the language changed meanwhile
						}
						NotifyResources();
						if (again)
						{
							try
							{
								AcquireSynthesizer(*GetLanguage(), nullptr);
							}
							catch (const std::exception&)
							{
							}
							NotifyResources();
						}
					});
					return true;
				}

				std::vector<tts::SVoice> GetVoices() const override
				{
					tts::ISpeechSynthesizerPtr synthesizer;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_synthesizerLanguage == m_language->id)
							synthesizer = m_synthesizer;
					}
					return synthesizer ? synthesizer->GetVoices() : std::vector<tts::SVoice>();
				}

				phonetics::IPhonemizerPtr GetPhonemizer() const override
				{
					common::SLanguageProfilePtr language;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						language = m_language;
						const auto found = m_phonemizers.find(language->espeakVoice);
						if (found != m_phonemizers.end())
							return found->second;
					}
					phonetics::IPhonemizerPtr phonemizer;
					try
					{
						phonemizer = PhonemizerFactory()->CreatePhonemizer(language->espeakVoice);
					}
					catch (const std::exception&)
					{
						return nullptr;   // espeak-ng is missing; not remembered, so a later call tries again
					}
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_phonemizers.emplace(language->espeakVoice, phonemizer).first->second;
				}

				// ---- exercises ---------------------------------------------------------------

				session::ITrainingSessionPtr CreateTrainingSession() override
				{
					BindDevices();
					if (!m_recorder->GetCaptureDevice() && m_ownRecorder)
						throw CommonLib::CExcBase("No microphone was found. Connect one and choose it in the device settings.");
					if (!m_player->GetPlaybackDevice() && m_ownPlayer)
						throw CommonLib::CExcBase("No speaker was found. Connect one and choose it in the device settings.");

					session::SSessionDependencies deps;
					session::SSessionConfig config;
					scoring::SPronunciationEngineConfig engine;
					bool canScore = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						RefreshStatusLocked();
						canScore = m_recognizerFactory != nullptr && m_status.recognizer.state != EResourceState::NotInstalled;

						const SLanguageSettings language = LanguageSettingsLocked(m_language->id);
						config.language = m_language;
						config.voice = language.voice;
						config.randomVoice = language.randomVoice;
						config.promptSpeed = language.promptSpeed;
						config.level = language.level;
						config.translationTarget = language.translationTarget;
						config.autoPlayPrompt = m_settings.learning.autoPlayPrompt;
						config.playBackTake = m_settings.learning.playBackTake;
						config.recorder = m_settings.audio.recorder;
						config.engine = canScore ? scoring::EEngineType::Phoneme : scoring::EEngineType::None;
					}
					deps.recorder = m_recorder;
					deps.player = m_player;
					deps.phraseSource = llm::CreateSourceTextPhraseSource();

					// The session asks these factories for its models; they hand out the
					// context's shared ones, loading them first when needed.
					const std::weak_ptr<CAppContext> self = weak_from_this();
					engine.recognizerFactory = std::make_shared<CSharedRecognizerFactory>(self);
					try
					{
						engine.phonemizerFactory = PhonemizerFactory();
					}
					catch (const std::exception&)
					{
						if (canScore)
							throw;   // espeak-ng is missing: scoring cannot work, and the message says why
					}
					engine.calibrationDir = Child(m_config.paths.resourceDir, "calibration");
					deps.engineFactory = scoring::CreatePronunciationEngineFactory(engine);
					deps.synthesizerFactory = std::make_shared<CSharedSynthesizerFactory>(self);
					return session::CreateTrainingSession(deps, config);
				}

				dictation::IDictationReaderPtr CreateDictationReader() override
				{
					BindDevices();
					if (!m_player->GetPlaybackDevice() && m_ownPlayer)
						throw CommonLib::CExcBase("No speaker was found. Connect one and choose it in the device settings.");
					dictation::SReaderConfig config;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						config.language = m_language;
						config.voice = LanguageSettingsLocked(m_language->id).voice;
						config.options = m_settings.learning.dictation;
					}
					return dictation::CreateDictationReader(std::make_shared<CSharedSynthesizerFactory>(weak_from_this()), m_player, config);
				}

				retelling::IRetellingSessionPtr CreateRetellingSession() override
				{
					BindDevices();
					if (!m_player->GetPlaybackDevice() && m_ownPlayer)
						throw CommonLib::CExcBase("No speaker was found. Connect one and choose it in the device settings.");

					retelling::SRetellingConfig config;
					std::string microphone;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						config.language = m_language;
						config.recorder = m_settings.audio.recorder;
						config.check = m_settings.learning.retellingCheck;
						microphone = m_settings.audio.microphoneId;
					}
					// a retelling has pauses to think and runs longer than a phrase
					config.recorder.silenceTimeoutMs = (std::max)(config.recorder.silenceTimeoutMs, uint32_t(RetellingSilenceMs));
					config.recorder.maxLengthMs = (std::max)(config.recorder.maxLengthMs, uint32_t(RetellingMaxMs));

					// The sessions' recorder reports to the session that holds it: the retelling
					// records with one of its own on the same microphone.
					audio::IRecorderPtr recorder = m_recorder;
					if (m_ownRecorder)
					{
						audio::IAudioDeviceDescriptorPtr descriptor;
						if (m_deviceFactory)
							descriptor = FindDevice(audio::EAudioDirection::Capture, microphone);
						if (!descriptor)
							throw CommonLib::CExcBase("No microphone was found. Connect one and choose it in the device settings.");
						recorder = std::make_shared<audio::CRecorder>();
						recorder->SetCaptureDevice(m_deviceFactory->CreateCaptureDevice(descriptor));
					}

					const std::weak_ptr<CAppContext> self = weak_from_this();
					return retelling::CreateRetellingSession(recorder, m_player,
						[self](common::IProgressListener* progress) { return Lock(self)->AcquireSpeechToText(progress); },
						[self]() { return Lock(self)->AcquireLanguageModel(); }, config);
				}

				std::string GetGpuName() const override
				{
					return llm::GetGpuName();
				}

				std::string GetLanguageModelProblem() const override
				{
					models::IModelStorePtr store;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						store = m_store;
					}
					if (!m_languageModelFactory)
						return "This build of the program has no language-model engine (llama.cpp).";
					if (!store->IsInstalled(LanguageModelId))
						return "The language model is not installed.";
					return std::string();
				}

				std::string GetSpeechToTextProblem() const override
				{
					std::string modelId;
					models::IModelStorePtr store;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						modelId = GetSpeechToTextModelId(*m_language);
						store = m_store;
					}
					if (!m_speechToTextFactory)
						return "This build of the program has no speech-to-text engine (whisper.cpp).";
					if (modelId.empty())
						return "There is no speech-to-text model for this language yet.";
					if (!store->IsInstalled(modelId))
						return "The speech-to-text model is not installed.";
					return std::string();
				}

			private:
				enum
				{
					RetellingSilenceMs = 8000,     // silence that ends a retelling
					RetellingMaxMs = 300000        // 5 minutes
				};

				// The shared speech-to-text engine of the current language, loaded now when it is
				// not yet (seconds). Throws when it cannot be had; the message is for the user.
				stt::ISpeechToTextPtr AcquireSpeechToText(common::IProgressListener* /*progress*/)
				{
					std::lock_guard<std::mutex> loading(m_speechToTextMutex);
					std::string modelId;
					models::IModelStorePtr store;
					stt::SSpeechToTextConfig config;
					uint64_t generation = 0;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						modelId = GetSpeechToTextModelId(*m_language);
						if (m_speechToText && m_speechToTextModel == modelId)
							return m_speechToText;
						store = m_store;
						config.threads = m_settings.models.threads;
						config.useGpu = m_settings.models.gpu;
						generation = m_generation;
					}
					const std::string problem = GetSpeechToTextProblem();
					if (!problem.empty())
						throw CommonLib::CExcBase(problem);
					config.modelFile = (std::filesystem::u8path(store->GetPath(modelId)) / GetSpeechToTextModelFile(modelId)).u8string();
					const stt::ISpeechToTextPtr engine = m_speechToTextFactory->Create(config);
					std::lock_guard<std::mutex> lock(m_mutex);
					if (generation == m_generation)   // else the models folder changed meanwhile: not kept
					{
						m_speechToText = engine;
						m_speechToTextModel = modelId;
					}
					return engine;
				}

				// The shared language model, loaded now when it is not yet (seconds, gigabytes of
				// memory). Throws when it cannot be had; the message is for the user.
				llm::ILanguageModelPtr AcquireLanguageModel()
				{
					std::lock_guard<std::mutex> loading(m_languageModelMutex);
					models::IModelStorePtr store;
					llm::SLanguageModelConfig config;
					uint64_t generation = 0;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_languageModel)
							return m_languageModel;
						store = m_store;
						config.threads = m_settings.models.threads;
						config.useGpu = m_settings.models.gpu;
						generation = m_generation;
					}
					const std::string problem = GetLanguageModelProblem();
					if (!problem.empty())
						throw CommonLib::CExcBase(problem);
					config.modelFile = (std::filesystem::u8path(store->GetPath(LanguageModelId)) / LanguageModelFile).u8string();
					const llm::ILanguageModelPtr model = m_languageModelFactory->Create(config);
					std::lock_guard<std::mutex> lock(m_mutex);
					if (generation == m_generation)   // else the models folder changed meanwhile: not kept
						m_languageModel = model;
					return model;
				}

				// ---- the factories a session gets --------------------------------------------

				// A synthesizer takes one call at a time, and the exercises share one: the
				// calls wait for each other.
				class CSerialSynthesizer final : public tts::ISpeechSynthesizer
				{
				public:
					explicit CSerialSynthesizer(tts::ISpeechSynthesizerPtr synthesizer) : m_synthesizer(std::move(synthesizer)) {}

					std::string GetBackendName() const override { return m_synthesizer->GetBackendName(); }
					std::vector<tts::SVoice> GetVoices() const override { return m_synthesizer->GetVoices(); }

					audio::SAudioClipPtr Synthesize(const std::string& text, const tts::SSynthesisOptions& options,
						const common::ICancelToken* cancel) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (common::IsCancelled(cancel))
							return nullptr;
						return m_synthesizer->Synthesize(text, options, cancel);
					}

				private:
					tts::ISpeechSynthesizerPtr m_synthesizer;
					std::mutex m_mutex;
				};

				static std::shared_ptr<CAppContext> Lock(const std::weak_ptr<CAppContext>& context)
				{
					std::shared_ptr<CAppContext> locked = context.lock();
					if (!locked)
						throw CommonLib::CExcBase("The application context has been closed");
					return locked;
				}

				class CSharedRecognizerFactory final : public asr::IPhonemeRecognizerFactory
				{
				public:
					explicit CSharedRecognizerFactory(std::weak_ptr<CAppContext> context) : m_context(std::move(context)) {}

					std::vector<asr::EExecutionProvider> GetAvailableProviders() const override
					{
						const std::shared_ptr<CAppContext> context = Lock(m_context);
						return context->m_recognizerFactory ? context->m_recognizerFactory->GetAvailableProviders()
							: std::vector<asr::EExecutionProvider>();
					}

					asr::IPhonemeRecognizerPtr CreateRecognizer(const asr::SRecognizerConfig& /*config*/) override
					{
						return Lock(m_context)->AcquireRecognizer(nullptr);
					}

				private:
					std::weak_ptr<CAppContext> m_context;
				};

				class CSharedSynthesizerFactory final : public tts::ISpeechSynthesizerFactory
				{
				public:
					explicit CSharedSynthesizerFactory(std::weak_ptr<CAppContext> context) : m_context(std::move(context)) {}

					// Null without an installed synthesizer model: the session then has no prompts.
					tts::ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile& language,
						common::IProgressListener* progress) override
					{
						return Lock(m_context)->AcquireSynthesizer(language, progress);
					}

				private:
					std::weak_ptr<CAppContext> m_context;
				};

				// ---- loading ------------------------------------------------------------------

				// The shared recognizer, loaded now when it is not yet. Throws when it is not
				// installed, cannot be built in this configuration, or fails to load.
				asr::IPhonemeRecognizerPtr AcquireRecognizer(common::IProgressListener* /*progress*/)
				{
					std::lock_guard<std::mutex> loading(m_loadMutex);
					asr::IPhonemeRecognizerFactoryPtr factory;
					models::IModelStorePtr store;
					asr::SRecognizerConfig config;
					uint64_t generation = 0;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_recognizer)
							return m_recognizer;
						factory = m_recognizerFactory;
						store = m_store;
						config.provider = m_settings.models.provider;
						config.threads = m_settings.models.threads;
						generation = m_generation;
					}
					try
					{
						if (!factory)
							throw CommonLib::CExcBase("This build has no speech recognition (ONNX Runtime is missing)");
						if (!store->IsInstalled(RecognizerModelId))
						{
							SetResource(EResource::Recognizer, generation, [](SResourceStatus& status) { status.state = EResourceState::NotInstalled; });
							throw CommonLib::CExcBase("The speech recognition model is not installed");
						}
						SetResource(EResource::Recognizer, generation, [](SResourceStatus& status)
						{
							status.state = EResourceState::Loading;
							status.stage = "Speech recognition model";
							status.progress = 0.0;
							status.error.clear();
						});
						config.modelPath = store->GetPath(RecognizerModelId);
						asr::IPhonemeRecognizerPtr recognizer = factory->CreateRecognizer(config);
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (generation == m_generation)
							{
								m_recognizer = recognizer;
								m_status.recognizer.state = EResourceState::Ready;
								m_status.recognizer.stage.clear();
								m_status.recognizer.progress = 1.0;
								m_status.revision += 1;
							}
						}
						NotifyResources();
						return recognizer;
					}
					catch (const std::exception& exc)
					{
						const std::string error = exc.what();
						SetResource(EResource::Recognizer, generation, [&error](SResourceStatus& status)
						{
							if (status.state == EResourceState::Loading)
							{
								status.state = EResourceState::Failed;
								status.error = error;
							}
							status.stage.clear();
						});
						throw;
					}
				}

				// The synthesizer of 'language', loaded now when another (or none) is loaded.
				// Null when its model is not installed or its backend has none. Throws when
				// loading fails.
				tts::ISpeechSynthesizerPtr AcquireSynthesizer(const common::SLanguageProfile& language, common::IProgressListener* progress)
				{
					std::lock_guard<std::mutex> loading(m_loadMutex);
					models::IModelStorePtr store;
					uint64_t generation = 0;
					bool current = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_synthesizer && m_synthesizerLanguage == language.id)
							return m_synthesizer;
						store = m_store;
						generation = m_generation;
						current = language.id == m_language->id;
					}
					// The status shows the current language's synthesizer only.
					auto set = [&](const std::function<void(SResourceStatus&)>& change)
					{
						if (current)
							SetResource(EResource::Synthesizer, generation, change);
					};
					const std::string modelId = GetSynthesizerModelId(language);
					const bool installed = m_config.synthesizerFactory ? (modelId.empty() || store->IsInstalled(modelId))
						: (!modelId.empty() && store->IsInstalled(modelId));
					if (!installed)
					{
						set([](SResourceStatus& status) { status.state = EResourceState::NotInstalled; });
						return nullptr;
					}
					try
					{
						set([](SResourceStatus& status)
						{
							status.state = EResourceState::Loading;
							status.stage = "Speech synthesis model";
							status.progress = 0.0;
							status.error.clear();
						});
						CProgressRelay relay([&](const std::string& stage, double fraction)
						{
							set([&](SResourceStatus& status)
							{
								status.stage = stage;
								status.progress = fraction;
							});
						}, progress);
						tts::ISpeechSynthesizerPtr synthesizer = CreateSynthesizer(language, modelId.empty() ? std::string() : store->GetPath(modelId), &relay);
						if (synthesizer)
							synthesizer = std::make_shared<CSerialSynthesizer>(synthesizer);   // shared by the exercises
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (generation == m_generation)
							{
								// the previous language's synthesizer is released here; its
								// model stays loaded while a session still uses it
								m_synthesizer = synthesizer;
								m_synthesizerLanguage = language.id;
								if (language.id == m_language->id)
								{
									m_status.synthesizer.state = EResourceState::Ready;
									m_status.synthesizer.stage.clear();
									m_status.synthesizer.progress = 1.0;
									m_status.revision += 1;
								}
							}
						}
						NotifyResources();
						return synthesizer;
					}
					catch (const std::exception& exc)
					{
						const std::string error = exc.what();
						set([&error](SResourceStatus& status)
						{
							status.state = EResourceState::Failed;
							status.error = error;
							status.stage.clear();
						});
						throw;
					}
				}

				// Under m_loadMutex.
				tts::ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile& language, const std::string& modelDir,
					common::IProgressListener* progress)
				{
					if (m_config.synthesizerFactory)
						return m_config.synthesizerFactory->CreateSynthesizer(language, progress);
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
					if (language.ttsBackend == "kokoro")
					{
						// One factory per model folder and set of options: the accents made by
						// it share the loaded model.
						tts::SKokoroConfig kokoro;
						uint64_t generation = 0;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							kokoro.onnx.intraOpThreads = m_settings.models.threads;
							generation = m_generation;
						}
						if (!m_kokoroFactory || m_kokoroDir != modelDir || m_kokoroGeneration != generation)
						{
							kokoro.modelDir = modelDir;
							kokoro.misakiDataDir = Child(m_config.paths.resourceDir, "misaki-data");
							kokoro.espeak = EspeakConfig();
							m_kokoroFactory = tts::CreateKokoroSynthesizerFactory(kokoro);
							m_kokoroDir = modelDir;
							m_kokoroGeneration = generation;
						}
						return m_kokoroFactory->CreateSynthesizer(language, progress);
					}
#else
					(void)modelDir;
					(void)progress;
#endif
					throw CommonLib::CExcBase("No speech synthesis backend '{0}' in this build", language.ttsBackend);
				}

				// ---- helpers ------------------------------------------------------------------

				// espeak-ng is loaded on first use, so the app starts (settings, devices, models)
				// without it. Throws CommonLib::CExcBase while it is missing; a later call tries again.
				phonetics::IPhonemizerFactoryPtr PhonemizerFactory() const
				{
					std::lock_guard<std::mutex> lock(m_phonemizerMutex);
					if (!m_phonemizerFactory)
						m_phonemizerFactory = phonetics::CreateEspeakPhonemizerFactory(EspeakConfig());
					return m_phonemizerFactory;
				}

				phonetics::SEspeakConfig EspeakConfig() const
				{
					phonetics::SEspeakConfig espeak;
					espeak.libraryPath = m_config.paths.espeakLibrary;
					espeak.dataDir = m_config.paths.resourceDir;
					return espeak;
				}

				// The local store for these settings: the default catalogue under the models
				// folder, with the Python converter when the app has its conversion scripts.
				models::IModelStorePtr OpenStore(const SModelSettings& settings) const
				{
					downloader::SModelStoreConfig store;
					store.root = settings.root.empty() ? m_config.paths.modelsDir : settings.root;
					store.catalog = downloader::GetDefaultCatalog();
					const std::string& tools = m_config.paths.toolsDir;
					if (!tools.empty())
					{
						downloader::SPythonConverterConfig python;
						python.script = Child(tools, "export_wav2vec2.py");
						python.python = settings.python;
						if (python.python.empty())
						{
							// the environment tools/export_wav2vec2.bat creates, else Python from PATH
#ifdef _WIN32
							const fs::path venv = fs::u8path(tools) / ".venv-export" / "Scripts" / "python.exe";
#else
							const fs::path venv = fs::u8path(tools) / ".venv-export" / "bin" / "python";
#endif
							std::error_code ec;
							python.python = fs::is_regular_file(venv, ec) ? venv.u8string() : std::string("python");
						}
						store.converters.push_back(std::make_shared<downloader::CPythonModelConverter>(python));
					}
					if (!settings.seedDir.empty())
						store.seedDirectories.push_back(settings.seedDir);
					return downloader::CreateLocalModelStore(store);
				}

				// The language of an id; the default one for an empty or unknown id.
				common::SLanguageProfilePtr ResolveLanguage(const std::string& id) const
				{
					common::SLanguageProfilePtr language = id.empty() ? nullptr : m_languages->FindLanguage(id);
					return language ? language : m_languages->GetDefaultLanguage();
				}

				SLanguageSettings LanguageSettingsLocked(const std::string& id) const
				{
					const auto found = m_settings.learning.languages.find(id);
					return found != m_settings.learning.languages.end() ? found->second : SLanguageSettings();
				}

				// Under m_mutex: changes the settings and writes the file; on a failed write
				// the old settings stay.
				void Store(const std::function<void(SAppSettings&)>& change)
				{
					SAppSettings updated = m_settings;
					change(updated);
					if (m_config.saveSettings)
						SaveSettings(m_config.paths.settingsFile, updated);
					m_settings = updated;
					if (!m_status.settingsProblem.empty())
					{
						m_status.settingsProblem.clear();   // the file is whole again
						m_status.revision += 1;
					}
				}

				// Binds the recorder and the player to the devices of the settings (the system
				// default for an empty or vanished id). Skipped while recording: the next call
				// does it. Given (not own) recorders and players are left alone.
				void BindDevices()
				{
					std::string microphone;
					std::string speaker;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!m_devicesDirty || !m_deviceFactory)
							return;
						if (m_ownRecorder && m_recorder->IsRecording())
							return;
						m_devicesDirty = false;
						microphone = m_settings.audio.microphoneId;
						speaker = m_settings.audio.speakerId;
					}
					try
					{
						if (m_ownRecorder)
						{
							const audio::IAudioDeviceDescriptorPtr descriptor = FindDevice(audio::EAudioDirection::Capture, microphone);
							m_recorder->SetCaptureDevice(descriptor ? m_deviceFactory->CreateCaptureDevice(descriptor) : nullptr);
						}
						if (m_ownPlayer)
						{
							const audio::IAudioDeviceDescriptorPtr descriptor = FindDevice(audio::EAudioDirection::Playback, speaker);
							m_player->SetPlaybackDevice(descriptor ? m_deviceFactory->CreatePlaybackDevice(descriptor) : nullptr);
						}
					}
					catch (const std::exception&)
					{
						// a device that cannot be created (unplugged this moment): try again later
						std::lock_guard<std::mutex> lock(m_mutex);
						m_devicesDirty = true;
					}
				}

				audio::IAudioDeviceDescriptorPtr FindDevice(audio::EAudioDirection direction, const std::string& id) const
				{
					audio::IAudioDeviceDescriptorPtr descriptor;
					if (!id.empty())
						descriptor = m_deviceFactory->FindDevice(direction, id);
					return descriptor ? descriptor : m_deviceFactory->GetDefaultDevice(direction);
				}

				void RefreshStatus()
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					RefreshStatusLocked();
				}

				// What is on disk and what is loaded, for the current language. Loading and
				// Failed are kept (they end through the load itself or LoadResources()).
				void RefreshStatusLocked()
				{
					SContextStatus updated = m_status;
					updated.languageId = m_language->id;

					updated.recognizer.modelId = RecognizerModelId;
					if (m_recognizer)
						updated.recognizer.state = EResourceState::Ready;
					else if (updated.recognizer.state != EResourceState::Loading && updated.recognizer.state != EResourceState::Failed)
						updated.recognizer.state = m_store->IsInstalled(RecognizerModelId) ? EResourceState::Installed : EResourceState::NotInstalled;

					const std::string synthesizerId = GetSynthesizerModelId(*m_language);
					const bool sameLanguage = updated.synthesizer.modelId == synthesizerId && m_status.languageId == m_language->id;
					updated.synthesizer.modelId = synthesizerId;
					if (m_synthesizer && m_synthesizerLanguage == m_language->id)
						updated.synthesizer.state = EResourceState::Ready;
					else if (!sameLanguage || (updated.synthesizer.state != EResourceState::Loading && updated.synthesizer.state != EResourceState::Failed))
					{
						const bool installed = m_config.synthesizerFactory ? (synthesizerId.empty() || m_store->IsInstalled(synthesizerId))
							: (!synthesizerId.empty() && m_store->IsInstalled(synthesizerId));
						updated.synthesizer = SResourceStatus();
						updated.synthesizer.modelId = synthesizerId;
						updated.synthesizer.state = installed ? EResourceState::Installed : EResourceState::NotInstalled;
					}

					if (updated.languageId != m_status.languageId || !Same(updated.recognizer, m_status.recognizer)
						|| !Same(updated.synthesizer, m_status.synthesizer))
					{
						updated.revision = m_status.revision + 1;
						m_status = updated;
					}
				}

				static bool Same(const SResourceStatus& a, const SResourceStatus& b)
				{
					return a.state == b.state && a.modelId == b.modelId && a.stage == b.stage && a.progress == b.progress && a.error == b.error;
				}

				// Changes one resource's status (unless the models were reset meanwhile) and
				// tells the listeners.
				void SetResource(EResource resource, uint64_t generation, const std::function<void(SResourceStatus&)>& change)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (generation != m_generation)
							return;
						change(resource == EResource::Recognizer ? m_status.recognizer : m_status.synthesizer);
						m_status.revision += 1;
					}
					NotifyResources();
				}

				std::vector<IAppContextListener*> Listeners() const
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_listeners;
				}

				void NotifySettings(ESettingsGroup group)
				{
					for (IAppContextListener* listener : Listeners())
						listener->OnSettingsChanged(group);
				}

				void NotifyResources()
				{
					for (IAppContextListener* listener : Listeners())
						listener->OnResourcesChanged();
				}

			private:
				SAppContextConfig m_config;                    // paths resolved; fixed after the constructor
				common::ILanguageRegistryPtr m_languages;
				audio::IAudioDeviceFactoryPtr m_deviceFactory;
				audio::IRecorderPtr m_recorder;
				audio::IAudioPlayerPtr m_player;
				bool m_ownRecorder = true;
				bool m_ownPlayer = true;
				asr::IPhonemeRecognizerFactoryPtr m_recognizerFactory;
				mutable std::mutex m_phonemizerMutex;                  // guards m_phonemizerFactory
				mutable phonetics::IPhonemizerFactoryPtr m_phonemizerFactory;
				stt::ISpeechToTextFactoryPtr m_speechToTextFactory;   // null: the build has no engine
				std::mutex m_speechToTextMutex;                // one load at a time
				stt::ISpeechToTextPtr m_speechToText;          // guarded by m_mutex, as the other loaded models
				std::string m_speechToTextModel;
				llm::ILanguageModelFactoryPtr m_languageModelFactory;   // null: the build has no engine
				std::mutex m_languageModelMutex;               // one load at a time
				llm::ILanguageModelPtr m_languageModel;        // guarded by m_mutex

				mutable std::mutex m_mutex;                    // guards everything below
				std::vector<IAppContextListener*> m_listeners;
				SAppSettings m_settings;
				common::SLanguageProfilePtr m_language;        // the one being learned; never null
				bool m_devicesDirty = false;
				models::IModelStorePtr m_store;
				SContextStatus m_status;
				uint64_t m_generation = 0;                     // increases when the loaded models are dropped
				asr::IPhonemeRecognizerPtr m_recognizer;
				tts::ISpeechSynthesizerPtr m_synthesizer;
				std::string m_synthesizerLanguage;
				mutable std::map<std::string, phonetics::IPhonemizerPtr> m_phonemizers;   // by espeak voice
				bool m_loading = false;                        // the LoadResources() worker runs

				std::mutex m_loadMutex;                        // one model loads at a time
#ifdef LANGUAGETRAINER_HAVE_ONNXRUNTIME
				tts::ISpeechSynthesizerFactoryPtr m_kokoroFactory;   // these three: under m_loadMutex
				std::string m_kokoroDir;
				uint64_t m_kokoroGeneration = 0;
#endif
				std::thread m_worker;
			};

			IAppContextPtr CreateAppContext(const SAppContextConfig& config)
			{
				return std::make_shared<CAppContext>(config);
			}
		}
	}
}
