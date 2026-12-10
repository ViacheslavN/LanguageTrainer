// TrainingSessionTest: the practice loop (Core/Session) against fakes.
//   TrainingSessionTest.exe        -> "ALL OK (0 failures)"

#include "Core/Common/Text.h"
#include "Core/Llm/SourceTextPhraseSource.h"
#include "Core/Session/TrainingSession.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace LanguageTrainer::core;
using namespace LanguageTrainer::core::session;

namespace
{
	int g_failures = 0;

	void Check(bool condition, const char* what, int line)
	{
		if (!condition)
		{
			std::printf("FAIL line %d: %s\n", line, what);
			++g_failures;
		}
	}

#define CHECK(x) Check((x), #x, __LINE__)

	typedef std::chrono::steady_clock TClock;

	// ---- fakes ---------------------------------------------------------------------------

	// Plays in 1/20 of real time.
	class CFakePlayer final : public audio::IAudioPlayer
	{
	public:
		void SetListener(audio::IAudioPlayerListener*) override {}
		void SetPlaybackDevice(audio::IAudioPlaybackDevicePtr) override {}
		audio::IAudioPlaybackDevicePtr GetPlaybackDevice() const override { return nullptr; }

		void Play(audio::SAudioClipPtr clip) override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (failNext)
			{
				failNext = false;
				throw CommonLib::CExcBase("device gone");
			}
			played.push_back(clip);
			m_clip = clip;
			m_start = TClock::now();
			m_length = std::chrono::duration<double>(clip->DurationSeconds() * scale);
			m_playing = true;
		}

		void Stop() override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_playing)
				++stops;
			m_playing = false;
		}

		bool WaitFinished(uint32_t timeoutMs) override
		{
			const auto until = TClock::now() + std::chrono::milliseconds(timeoutMs);
			while (TClock::now() < until)
			{
				if (!IsPlaying())
					return true;
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}
			return !IsPlaying();
		}

		bool IsPlaying() const override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_playing && TClock::now() - m_start >= m_length)
				m_playing = false;
			return m_playing;
		}

		double GetPositionSeconds() const override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return std::chrono::duration<double>(TClock::now() - m_start).count() / scale;
		}

		double GetDurationSeconds() const override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_clip ? m_clip->DurationSeconds() : 0.0;
		}

		std::vector<audio::SAudioClipPtr> Played()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return played;
		}

		double scale = 0.05;
		bool failNext = false;
		int stops = 0;

	private:
		mutable std::mutex m_mutex;
		std::vector<audio::SAudioClipPtr> played;
		audio::SAudioClipPtr m_clip;
		TClock::time_point m_start;
		std::chrono::duration<double> m_length{ 0.0 };
		mutable bool m_playing = false;
	};

	// The test decides what each take is: Stop() delivers 'nextTake' from another thread.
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
			if (failNext)
			{
				failNext = false;
				throw CommonLib::CExcBase("no microphone");
			}
			lastParams = params;
			m_recording = true;
			++starts;
		}

		void Stop() override
		{
			Deliver(audio::ERecordStopReason::User);
		}

		void Cancel() override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_recording)
				++cancels;
			m_recording = false;
		}

		bool IsRecording() const override
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_recording;
		}

		// The recorder's own end of a take (silence, max length), from its thread.
		void Deliver(audio::ERecordStopReason reason)
		{
			audio::IRecorderListener* listener = nullptr;
			audio::SUtterancePtr take;
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_recording)
					return;
				m_recording = false;
				listener = m_listener;
				auto utterance = std::make_shared<audio::SUtterance>(*nextTake);
				utterance->stopReason = reason;
				take = utterance;
			}
			if (m_thread.joinable())
				m_thread.join();
			m_thread = std::thread([listener, take]() { listener->OnRecordFinished(take); });
		}

		void Level(float rms)
		{
			audio::SAudioLevel level;
			level.rms = rms;
			m_listener->OnLevel(level);
			m_listener->OnSpeechDetected();
		}

		~CFakeRecorder() override
		{
			if (m_thread.joinable())
				m_thread.join();
		}

		std::shared_ptr<audio::SUtterance> nextTake = Take(1.0);
		audio::SRecorderParams lastParams;
		bool failNext = false;
		int starts = 0;
		int cancels = 0;

		static std::shared_ptr<audio::SUtterance> Take(double seconds, float value = 0.1f)
		{
			auto take = std::make_shared<audio::SUtterance>();
			take->samples.assign(size_t(seconds * 16000), value);
			take->speechDetected = true;
			return take;
		}

	private:
		mutable std::mutex m_mutex;
		audio::IRecorderListener* m_listener = nullptr;
		bool m_recording = false;
		std::thread m_thread;
	};

	// Scores the take by its length: 0.5 s -> grade 3, 1 s -> 4, 2 s -> 5 (graded, like the
	// phoneme engine); the none engine leaves it unscored. Can block until released.
	struct SEngineControl
	{
		std::mutex mutex;
		std::condition_variable cv;
		bool block = false;
		bool blocked = false;
		bool failLoad = false;
		bool failAnalyze = false;
		int creates = 0;
		int analyses = 0;
		audio::SAudioClipPtr lastReference;
		std::string lastText;
	};

	class CFakeEngine final : public scoring::IPronunciationEngine
	{
	public:
		CFakeEngine(std::shared_ptr<SEngineControl> control, scoring::EEngineType type, common::SLanguageProfilePtr language)
			: m_control(std::move(control)), m_type(type), m_language(std::move(language)) {}

		scoring::EEngineType GetType() const override { return m_type; }
		common::SLanguageProfilePtr GetLanguage() const override { return m_language; }

		void Load(common::IProgressListener* progress, const common::ICancelToken*) override
		{
			if (progress != nullptr)
				progress->OnProgress("fake engine", 1, 2);
			std::lock_guard<std::mutex> lock(m_control->mutex);
			if (m_control->failLoad)
				throw CommonLib::CExcBase("model file missing");
			m_loaded = true;
		}

		bool IsLoaded() const override { return m_loaded; }
		scoring::SScoringCalibration GetCalibration() const override { return scoring::SScoringCalibration(); }

		scoring::SPronunciationResult Analyze(const scoring::SAnalysisRequest& request, const common::ICancelToken* cancel) override
		{
			{
				std::unique_lock<std::mutex> lock(m_control->mutex);
				m_control->analyses += 1;
				m_control->lastReference = request.referenceAudio;
				m_control->lastText = request.referenceText;
				if (m_control->failAnalyze)
					throw CommonLib::CExcBase("recognizer failed");
				m_control->blocked = true;
				m_control->cv.notify_all();
				while (m_control->block && !common::IsCancelled(cancel))
					m_control->cv.wait_for(lock, std::chrono::milliseconds(5));
				m_control->blocked = false;
			}
			scoring::SPronunciationResult result;
			if (common::IsCancelled(cancel) || m_type == scoring::EEngineType::None)
			{
				result.scored = false;
				result.passed = m_type == scoring::EEngineType::None;
				return result;
			}
			const double seconds = request.utterance->DurationSeconds();
			result.bucket = seconds >= 1.9 ? 5 : seconds >= 0.9 ? 4 : 3;
			result.gradeLabel = std::to_string(result.bucket);
			result.gradeValue = result.bucket;
			result.score = 20.0 * result.bucket;
			result.passed = result.bucket >= 4;
			return result;
		}

	private:
		std::shared_ptr<SEngineControl> m_control;
		scoring::EEngineType m_type;
		common::SLanguageProfilePtr m_language;
		bool m_loaded = false;
	};

	class CFakeEngineFactory final : public scoring::IPronunciationEngineFactory
	{
	public:
		explicit CFakeEngineFactory(std::shared_ptr<SEngineControl> control) : m_control(std::move(control)) {}

		std::vector<scoring::EEngineType> GetEngines(const common::SLanguageProfile&) const override
		{
			return { scoring::EEngineType::Phoneme, scoring::EEngineType::None };
		}

		scoring::IPronunciationEnginePtr CreateEngine(scoring::EEngineType type, common::SLanguageProfilePtr language) override
		{
			{
				std::lock_guard<std::mutex> lock(m_control->mutex);
				m_control->creates += 1;
			}
			return std::make_shared<CFakeEngine>(m_control, type, language);
		}

	private:
		std::shared_ptr<SEngineControl> m_control;
	};

	// 24 kHz, 0.01 s per character; the voice is encoded in the first sample.
	struct SSynthControl
	{
		std::mutex mutex;
		std::vector<std::string> texts;
		std::vector<std::string> voices;
		bool failNext = false;
	};

	class CFakeSynthesizer final : public tts::ISpeechSynthesizer
	{
	public:
		explicit CFakeSynthesizer(std::shared_ptr<SSynthControl> control) : m_control(std::move(control)) {}

		std::string GetBackendName() const override { return "fake"; }

		std::vector<tts::SVoice> GetVoices() const override
		{
			std::vector<tts::SVoice> voices;
			for (const char* id : { "af_a", "af_b", "af_c" })
			{
				tts::SVoice voice;
				voice.id = id;
				voices.push_back(voice);
			}
			return voices;
		}

		audio::SAudioClipPtr Synthesize(const std::string& text, const tts::SSynthesisOptions& options, const common::ICancelToken*) override
		{
			std::lock_guard<std::mutex> lock(m_control->mutex);
			if (m_control->failNext)
			{
				m_control->failNext = false;
				throw CommonLib::CExcBase("voice file missing");
			}
			m_control->texts.push_back(text);
			m_control->voices.push_back(options.voiceId);
			std::vector<float> samples(text.size() * 240, 0.05f);
			return std::make_shared<audio::SAudioClip>(std::move(samples), audio::SAudioFormat(24000, 1));
		}

	private:
		std::shared_ptr<SSynthControl> m_control;
	};

	class CFakeSynthesizerFactory final : public tts::ISpeechSynthesizerFactory
	{
	public:
		explicit CFakeSynthesizerFactory(std::shared_ptr<SSynthControl> control) : m_control(std::move(control)) {}

		tts::ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile&, common::IProgressListener*) override
		{
			return std::make_shared<CFakeSynthesizer>(m_control);
		}

	private:
		std::shared_ptr<SSynthControl> m_control;
	};

	class CFakeTranslator final : public translation::ITranslator
	{
	public:
		std::string GetModelName() const override { return "fake"; }
		bool IsLanguageSupported(const std::string&) const override { return true; }
		std::string Translate(const std::string& text, const std::string& sourceCode, const std::string& targetCode,
			const common::ICancelToken*) override
		{
			return "[" + sourceCode + ">" + targetCode + "] " + text;
		}
	};

	class CFakeTranslatorFactory final : public translation::ITranslatorFactory
	{
	public:
		translation::ITranslatorPtr CreateTranslator(const std::string&, common::IProgressListener*) override
		{
			creates += 1;
			return std::make_shared<CFakeTranslator>();
		}
		std::atomic<int> creates{ 0 };
	};

	class CCountingListener final : public ISessionListener
	{
	public:
		void OnSessionChanged() override { calls += 1; }
		std::atomic<int> calls{ 0 };
	};

	common::SLanguageProfilePtr English(const std::string& id = "en-american")
	{
		auto language = std::make_shared<common::SLanguageProfile>();
		language->id = id;
		language->languageCode = "en";
		language->ttsVoice = "af_a";
		language->translationCode = "eng_Latn";
		return language;
	}

	// ---- the rig -------------------------------------------------------------------------

	struct SRig
	{
		std::shared_ptr<CFakePlayer> player = std::make_shared<CFakePlayer>();
		std::shared_ptr<CFakeRecorder> recorder = std::make_shared<CFakeRecorder>();
		std::shared_ptr<SEngineControl> engine = std::make_shared<SEngineControl>();
		std::shared_ptr<SSynthControl> synth = std::make_shared<SSynthControl>();
		std::shared_ptr<CFakeTranslatorFactory> translator = std::make_shared<CFakeTranslatorFactory>();
		ITrainingSessionPtr session;

		explicit SRig(SSessionConfig config = DefaultConfig(), bool withTts = true)
		{
			SSessionDependencies deps;
			deps.player = player;
			deps.recorder = recorder;
			deps.phraseSource = llm::CreateSourceTextPhraseSource();
			deps.engineFactory = std::make_shared<CFakeEngineFactory>(engine);
			if (withTts)
				deps.synthesizerFactory = std::make_shared<CFakeSynthesizerFactory>(synth);
			deps.translatorFactory = translator;
			session = CreateTrainingSession(deps, config);
		}

		static SSessionConfig DefaultConfig()
		{
			SSessionConfig config;
			config.language = English();
			config.sourceText = "Hello there. How are you?\nFine thanks";
			return config;
		}

		SSessionStatus Status() { return session->GetStatus(); }

		// Waits until 'condition' holds (2 s at most).
		bool WaitFor(const std::function<bool(const SSessionStatus&)>& condition)
		{
			const auto until = TClock::now() + std::chrono::seconds(2);
			while (TClock::now() < until)
			{
				if (condition(session->GetStatus()))
					return true;
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			}
			return condition(session->GetStatus());
		}

		bool WaitState(ESessionState state)
		{
			return WaitFor([state](const SSessionStatus& s) { return s.state == state; });
		}

		bool WaitSettled()
		{
			return WaitFor([](const SSessionStatus& s) { return s.state == ESessionState::Ready || s.state == ESessionState::Idle; });
		}

		// One take of 'seconds', recorded and analysed; returns the attempt.
		SAttemptPtr Take(double seconds)
		{
			recorder->nextTake = CFakeRecorder::Take(seconds);
			const uint64_t before = Status().lastAttempt ? Status().lastAttempt->id : 0;
			if (!session->StartAttempt())
				return nullptr;
			if (!WaitFor([this](const SSessionStatus& s) { return s.state == ESessionState::Recording && recorder->IsRecording(); }))
				return nullptr;
			session->StopAttempt();
			if (!WaitFor([before](const SSessionStatus& s)
				{ return s.state == ESessionState::Ready && s.lastAttempt && s.lastAttempt->id != before; }))
				return nullptr;
			return Status().lastAttempt;
		}
	};

	// ---- tests ---------------------------------------------------------------------------

	struct SSplitCase
	{
		const char* text;
		std::vector<std::string> sentences;
	};

	void TestSplitSentences()
	{
		// expected: the reference split_sentences (Python re.split + strip)
		const SSplitCase cases[] = {
		{ "Hello there. How are you?\nFine", { "Hello there.", "How are you?", "Fine" } },
		{ "", {  } },
		{ "   \n\n  ", {  } },
		{ "One. Two! Three? Four", { "One.", "Two!", "Three?", "Four" } },
		{ "Title\n\nFirst line.  Second line.\n- item one\n- item two", { "Title", "First line.", "Second line.", "- item one", "- item two" } },
		{ "Dr. Smith went home.Then he slept.", { "Dr.", "Smith went home.Then he slept." } },
		{ "Wait...  what?" "\u00A0" "Really!" "\u2003" "Yes.", { "Wait...", "what?", "Really!", "Yes." } },
		{ "No end punctuation", { "No end punctuation" } },
		{ "a.\n\n b", { "a.", "b" } },
		{ "Mr.\tX\r\nY.", { "Mr.", "X", "Y." } },
		{ "Ünïcödé. Ещё раз! 你好。 OK?  x", { "Ünïcödé.", "Ещё раз!", "你好。 OK?", "x" } },
		{ "e.g. this, i.e. that", { "e.g.", "this, i.e.", "that" } },
		{ "\n\nlead\n", { "lead" } },
		{ "Ends with space. ", { "Ends with space." } },
		{ "x!" "\u2028" "y", { "x!", "y" } },
		{ "tab\tonly. \x1C" " next", { "tab\tonly.", "next" } },
		};
		for (const SSplitCase& c : cases)
		{
			const std::vector<std::string> got = common::SplitSentences(c.text);
			if (got != c.sentences)
			{
				std::printf("FAIL split of '%s': %zu parts, expected %zu\n", c.text, got.size(), c.sentences.size());
				++g_failures;
			}
		}
		CHECK(common::StripText("\xC2\xA0 x y \t\n") == "x y");
		CHECK(common::StripText(" \xE3\x80\x80 ") == "");
	}

	void TestPhraseSource()
	{
		llm::IPhraseSourcePtr source = llm::CreateSourceTextPhraseSource();
		llm::SPhraseRequest request;
		request.sourceText = "A one. B two.";
		CHECK(source->NextPhrase(request, nullptr) == "A one.");
		CHECK(source->NextPhrase(request, nullptr) == "B two.");
		CHECK(source->NextPhrase(request, nullptr) == "A one.");    // wraps around
		request.sourceText = "  A one. B two.\n";                   // the same text stripped: no restart
		CHECK(source->NextPhrase(request, nullptr) == "B two.");
		request.sourceText = "New text. Second.";                   // edited: from the start
		CHECK(source->NextPhrase(request, nullptr) == "New text.");
		source->Reset();
		CHECK(source->NextPhrase(request, nullptr) == "New text.");
		request.sourceText = " \n ";
		CHECK(source->NextPhrase(request, nullptr).empty());
	}

	void TestTally()
	{
		auto attempt = [](const std::string& phrase, const std::string& label, double value, bool passed)
		{
			auto a = std::make_shared<SAttempt>();
			a->phrase = phrase;
			a->result.bucket = int32_t(value);
			a->result.gradeLabel = label;
			a->result.gradeValue = value;
			a->result.passed = passed;
			a->mark = MarkOf(a->result);
			return SAttemptPtr(a);
		};
		CSessionTally tally(4);
		tally.AddAttempt(attempt("p1", "3", 3.0, false));
		tally.AddAttempt(attempt("p1", "4-", 3.67, false));
		tally.AddAttempt(attempt("p1", "4-", 3.67, false));
		tally.AddAttempt(attempt("p2", "5", 5.0, true));
		std::vector<SHistoryEntry> history = tally.GetHistory();
		CHECK(history.size() == 4);
		CHECK(history[0].trend == ETrend::None);
		CHECK(history[1].trend == ETrend::Up);
		CHECK(history[2].trend == ETrend::Same);
		CHECK(history[3].trend == ETrend::None);
		const SSessionStats& stats = tally.GetStats();
		CHECK(stats.phrases == 2);
		CHECK(std::abs(stats.average - (3.67 + 5.0) / 2) < 1e-9);   // best per phrase
		CHECK(stats.maximum == 5.0);
		CHECK(stats.currentAttempts.size() == 1);                   // p2 restarted the column
		CHECK(stats.takes == 4 && stats.passed == 1);
		tally.AddAttempt(attempt("p1", "3", 3.0, false));            // back to p1: down vs 4-
		history = tally.GetHistory();
		CHECK(history.size() == 4);                                 // bounded
		CHECK(history.back().trend == ETrend::Down);
		CHECK(tally.GetStats().currentAttempts.size() == 1);
		tally.AddError("p1", "too short");
		CHECK(tally.GetHistory().back().kind == SHistoryEntry::EKind::Error);

		// ungraded scores compare rounded (Python round: half to even)
		CSessionTally raw;
		auto scored = [](double score)
		{
			auto a = std::make_shared<SAttempt>();
			a->phrase = "p";
			a->result.score = score;
			a->mark = MarkOf(a->result);
			a->mark.text.clear();   // no displayed text: the rounded comparison
			return SAttemptPtr(a);
		};
		raw.AddAttempt(scored(82.4));
		raw.AddAttempt(scored(81.6));
		CHECK(raw.GetHistory().back().trend == ETrend::Same);
		raw.AddAttempt(scored(82.5));   // rounds to 82
		CHECK(raw.GetHistory().back().trend == ETrend::Same);
		raw.AddAttempt(scored(83.5));   // rounds to 84
		CHECK(raw.GetHistory().back().trend == ETrend::Up);
		CHECK(raw.GetStats().maximum == 100.0);

		scoring::SPronunciationResult r;
		r.score = 72.4;
		CHECK(MarkOf(r).text == "72" && MarkOf(r).quality == EQuality::Good && !MarkOf(r).graded);
		r.bucket = 3;
		r.gradeLabel = "3+";
		r.gradeValue = 3.33;
		CHECK(MarkOf(r).quality == EQuality::NeedsWork && MarkOf(r).graded && MarkOf(r).text == "3+");
		r.scored = false;
		CHECK(!MarkOf(r).scored && MarkOf(r).quality == EQuality::Unscored);
	}

	void TestBasicLoop()
	{
		SRig rig;
		CCountingListener listener;
		rig.session->SetListener(&listener);
		CHECK(rig.WaitState(ESessionState::Idle));
		SSessionStatus s = rig.Status();
		CHECK(s.canNextPhrase && !s.canRecord && !s.canPlayPrompt && s.scoring);
		CHECK(!rig.session->StartAttempt());   // no phrase yet

		CHECK(rig.session->NextPhrase());
		CHECK(!rig.session->NextPhrase());     // a double click is refused
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Playing && st.playback == EPlayback::Prompt; }));
		CHECK(rig.WaitState(ESessionState::Ready));
		s = rig.Status();
		CHECK(s.phrase == "Hello there.");
		CHECK(s.voice == "af_a");
		CHECK(s.prompt && s.prompt->format.sampleRate == 24000);
		CHECK(rig.player->Played().size() == 1 && rig.player->Played()[0] == s.prompt);
		CHECK(s.canRecord && s.canPlayPrompt && !s.canPlayTake && s.canSelfTest);
		CHECK(listener.calls > 0);

		// a take: recorded, played back, analysed against the prompt
		SAttemptPtr a = rig.Take(1.0);
		CHECK(a != nullptr);
		if (a)
		{
			CHECK(a->mark.text == "4" && a->mark.quality == EQuality::Good);
			CHECK(a->phrase == "Hello there." && a->repeatIndex == 0 && a->reference == s.prompt);
			CHECK(rig.engine->lastReference == s.prompt && rig.engine->lastText == "Hello there.");
		}
		std::vector<audio::SAudioClipPtr> played = rig.player->Played();
		CHECK(played.size() == 2 && played.back()->format.sampleRate == 16000);   // the take, before the analysis
		CHECK(rig.recorder->lastParams.maxLengthMs == 120000);

		SAttemptPtr b = rig.Take(2.0);
		CHECK(b && b->repeatIndex == 1 && b->mark.text == "5");
		s = rig.Status();
		CHECK(s.stats.phrases == 1 && s.stats.currentAttempts.size() == 2 && s.stats.average == 5.0 && s.stats.maximum == 5.0);
		std::vector<SHistoryEntry> history = rig.session->GetHistory();
		CHECK(history.size() == 2 && history[1].trend == ETrend::Up);
		CHECK(s.canPlayTake);

		// too short: refused, noted, nothing scored
		const uint64_t messages = s.messageId;
		rig.recorder->nextTake = CFakeRecorder::Take(0.1);
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		rig.recorder->Level(0.2f);
		CHECK(rig.Status().inputLevel.rms == 0.2f && rig.Status().speechHeard);
		rig.session->StopAttempt();
		CHECK(rig.WaitFor([messages](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.messageId > messages; }));
		s = rig.Status();
		CHECK(s.message.find("too short") != std::string::npos);
		CHECK(s.stats.takes == 2 && s.inputLevel.rms == 0.0f);
		CHECK(rig.session->GetHistory().back().kind == SHistoryEntry::EKind::Error);

		// the next phrase, then wrap-around through the line break
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.phrase == "How are you?"; }));
		s = rig.Status();
		CHECK(!s.lastAttempt && !s.canPlayTake && s.phraseId == 2);
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.phrase == "Fine thanks"; }));
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.phrase == "Hello there."; }));
		rig.session->SetListener(nullptr);
	}

	void TestPlayback()
	{
		SSessionConfig config = SRig::DefaultConfig();
		config.autoPlayPrompt = false;
		config.promptSpeed = 1.0;
		SRig rig(config);
		CHECK(rig.WaitState(ESessionState::Idle));
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.player->Played().empty());   // no auto-play

		CHECK(rig.session->PlayPrompt(true));
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(!rig.player->Played().empty() && rig.player->Played().back()->format.sampleRate == 21600);   // 0.9x
		CHECK(rig.session->PlayPrompt(false));
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.player->Played().back()->format.sampleRate == 24000);

		// a word: synthesized, played slowly
		CHECK(rig.session->SpeakWord("there", true));
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.synth->texts.back() == "there");
		CHECK(rig.player->Played().back()->format.sampleRate == 21600);
		CHECK(rig.session->SpeakWord("put", false));
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.player->Played().back()->format.sampleRate == 24000);

		// recording interrupts a playback
		rig.player->scale = 1.0;   // long playbacks now
		CHECK(rig.session->PlayPrompt(false));
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Playing; }));
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		CHECK(!rig.player->IsPlaying());

		// a take played back before analysis: StopPlayback cuts it short, the analysis still runs
		rig.recorder->nextTake = CFakeRecorder::Take(3.0);
		rig.session->StopAttempt();
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Playing && st.analyzeAfterPlayback && st.playback == EPlayback::Take; }));
		CHECK(!rig.session->PlayPrompt(false));   // busy
		CHECK(!rig.Status().canRecord);
		CHECK(rig.session->StopPlayback());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.lastAttempt; }));
		CHECK(rig.Status().lastAttempt->mark.text == "5");

		// replay the take; stop it
		CHECK(rig.session->PlayTake());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Playing && st.playback == EPlayback::Take; }));
		CHECK(rig.session->StopPlayback());
		CHECK(rig.WaitState(ESessionState::Ready));
		rig.player->scale = 0.05;

		// a stretch of the take (a word as it was said): only those samples are played
		const size_t takeSamples = rig.Status().lastAttempt->recording->samples.size();
		CHECK(rig.session->PlayTakePart(nullptr, 0.25, 0.75));
		CHECK(rig.WaitFor([&](const SSessionStatus&) { return rig.player->Played().back()->samples.size() == 8000; }));
		CHECK(rig.WaitState(ESessionState::Ready));
		// to the end of the take when the stretch runs past it; nothing for an empty or reversed one
		CHECK(rig.session->PlayTakePart(rig.Status().lastAttempt, 0.5, 1000.0));
		CHECK(rig.WaitFor([&](const SSessionStatus&) { return rig.player->Played().back()->samples.size() == takeSamples - 8000; }));
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(!rig.session->PlayTakePart(nullptr, 0.5, 0.5) && !rig.session->PlayTakePart(nullptr, 0.7, 0.2) && !rig.session->PlayTakePart(nullptr, 5000.0, 6000.0));

		// a playback that fails is a notice, not a hang
		rig.player->failNext = true;
		CHECK(rig.session->PlayPrompt(false));
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.message.find("device gone") != std::string::npos; }));
	}

	void TestOptionsAndErrors()
	{
		SSessionConfig config = SRig::DefaultConfig();
		config.playBackTake = false;
		config.translationTarget = "ces_Latn";
		config.translationModelPath = "nllb";
		SRig rig(config);
		CHECK(rig.WaitState(ESessionState::Idle));

		// translation arrives after the phrase
		CHECK(rig.session->SetPhrase("  My own phrase. "));
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.translation == "[eng_Latn>ces_Latn] My own phrase."; }));
		CHECK(rig.Status().phrase == "My own phrase.");
		CHECK(!rig.session->SetPhrase("   "));
		CHECK(rig.WaitState(ESessionState::Ready));

		// no playback of the take
		const size_t playedBefore = rig.player->Played().size();
		CHECK(rig.Take(1.0) != nullptr);
		CHECK(rig.player->Played().size() == playedBefore);

		// max length: noted, still scored
		rig.recorder->nextTake = CFakeRecorder::Take(1.0);
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		const uint64_t takes = rig.Status().stats.takes;
		rig.recorder->Deliver(audio::ERecordStopReason::MaxLength);
		CHECK(rig.WaitFor([takes](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.stats.takes == takes + 1; }));
		CHECK(rig.Status().message.find("maximum record limit") != std::string::npos);

		// the analysis fails: a notice, back to Ready
		rig.engine->failAnalyze = true;
		rig.recorder->nextTake = CFakeRecorder::Take(1.0);
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		rig.session->StopAttempt();
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.message.find("recognizer failed") != std::string::npos; }));
		rig.engine->failAnalyze = false;

		// the microphone cannot start
		rig.recorder->failNext = true;
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.message.find("no microphone") != std::string::npos; }));

		// synthesis fails: the phrase stays as it was
		rig.synth->failNext = true;
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.message.find("Could not synthesize") != std::string::npos; }));
		CHECK(rig.Status().phrase == "My own phrase.");

		// no practice text
		config.sourceText = " ";
		CHECK(rig.session->Configure(config));
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.message == "Please enter some practice text first."; }));

		// the self-test: scored, not tallied
		const SSessionStats before = rig.Status().stats;
		CHECK(rig.session->TestWithReference());
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.lastIsSelfTest; }));
		CHECK(rig.Status().stats.takes == before.takes);
		CHECK(rig.Status().lastAttempt && rig.Status().lastAttempt->recording->format.sampleRate == 24000);
	}

	void TestVoices()
	{
		SRig rig;
		CHECK(rig.WaitState(ESessionState::Idle));
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));
		const uint64_t phraseId = rig.Status().phraseId;

		// a new voice re-speaks the same phrase
		SSessionConfig config = rig.session->GetConfig();
		config.voice = "af_b";
		CHECK(rig.session->Configure(config));
		CHECK(rig.WaitFor([](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.voice == "af_b"; }));
		CHECK(rig.Status().phraseId == phraseId && rig.Status().phrase == "Hello there.");
		CHECK(rig.synth->voices.back() == "af_b");

		// random voices: never the same twice in a row
		config.randomVoice = true;
		CHECK(rig.session->Configure(config));
		std::string last = rig.Status().voice;
		bool changed = true;
		for (int i = 0; i < 6; ++i)
		{
			const uint64_t id = rig.Status().phraseId;
			CHECK(rig.session->NextPhrase());
			CHECK(rig.WaitFor([id](const SSessionStatus& st) { return st.state == ESessionState::Ready && st.phraseId == id + 1; }));
			changed = changed && rig.Status().voice != last;
			last = rig.Status().voice;
		}
		CHECK(changed);
	}

	void TestCancel()
	{
		SRig rig;
		CHECK(rig.WaitState(ESessionState::Idle));
		CHECK(!rig.session->Cancel());
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));

		// while recording: the take is dropped
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		CHECK(rig.session->Cancel());
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.recorder->cancels == 1 && !rig.Status().lastAttempt);

		// while analysing
		{
			std::lock_guard<std::mutex> lock(rig.engine->mutex);
			rig.engine->block = true;
		}
		rig.recorder->nextTake = CFakeRecorder::Take(1.0);
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		rig.session->StopAttempt();
		CHECK(rig.WaitState(ESessionState::Analyzing));
		{
			std::unique_lock<std::mutex> lock(rig.engine->mutex);
			rig.engine->cv.wait_for(lock, std::chrono::seconds(2), [&]() { return rig.engine->blocked; });
		}
		CHECK(!rig.session->StartAttempt());
		CHECK(rig.session->Cancel());
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(!rig.Status().lastAttempt && rig.Status().stats.takes == 0);
		{
			std::lock_guard<std::mutex> lock(rig.engine->mutex);
			rig.engine->block = false;
		}

		// the session still works
		CHECK(rig.Take(1.0) != nullptr);

		// destroyed while recording and while playing: no hang
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		rig.session.reset();
		CHECK(!rig.recorder->IsRecording());

		SRig rig2;
		CHECK(rig2.WaitState(ESessionState::Idle));
		rig2.player->scale = 1.0;
		CHECK(rig2.session->NextPhrase());
		CHECK(rig2.WaitState(ESessionState::Playing));
		rig2.session.reset();
		CHECK(!rig2.player->IsPlaying());
	}

	void TestReloads()
	{
		SRig rig;
		// a failing load: Error, then Reload
		{
			SRig failing;
			SSessionConfig config = SRig::DefaultConfig();
			config.language = English("en-british");
			CHECK(failing.WaitState(ESessionState::Idle));
			{
				std::lock_guard<std::mutex> lock(failing.engine->mutex);
				failing.engine->failLoad = true;
			}
			CHECK(failing.session->Configure(config));
			CHECK(failing.WaitState(ESessionState::Error));
			CHECK(failing.Status().error == "model file missing");
			CHECK(!failing.session->NextPhrase());
			{
				std::lock_guard<std::mutex> lock(failing.engine->mutex);
				failing.engine->failLoad = false;
			}
			CHECK(failing.session->Reload());
			CHECK(failing.WaitState(ESessionState::Idle));
		}

		CHECK(rig.WaitState(ESessionState::Idle));
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.Take(1.0) != nullptr);

		// another language reloads and starts over
		SSessionConfig config = rig.session->GetConfig();
		config.language = English("en-british");
		CHECK(rig.session->Configure(config));
		CHECK(rig.WaitState(ESessionState::Idle));
		SSessionStatus s = rig.Status();
		CHECK(s.phrase.empty() && !s.prompt && !s.lastAttempt && !s.canPlayTake);
		CHECK(rig.engine->creates == 2);
		CHECK(s.stats.takes == 1);   // the session's tally is kept

		// the none engine: takes are accepted, not scored
		config.engine = scoring::EEngineType::None;
		CHECK(rig.session->Configure(config));
		CHECK(rig.WaitState(ESessionState::Idle));
		CHECK(!rig.Status().scoring);
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));
		SAttemptPtr a = rig.Take(1.0);
		CHECK(a && !a->mark.scored);
		CHECK(rig.session->GetHistory().back().kind == SHistoryEntry::EKind::Unscored);
		CHECK(rig.Status().stats.takes == 1);

		// a reload is refused mid-take
		CHECK(rig.session->StartAttempt());
		CHECK(rig.WaitFor([&](const SSessionStatus& st) { return st.state == ESessionState::Recording && rig.recorder->IsRecording(); }));
		config.engine = scoring::EEngineType::Phoneme;
		CHECK(!rig.session->Configure(config));
		CHECK(rig.session->Cancel());
		CHECK(rig.WaitState(ESessionState::Ready));
	}

	void TestWithoutTts()
	{
		SRig rig(SRig::DefaultConfig(), false);
		CHECK(rig.WaitState(ESessionState::Idle));
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));
		SSessionStatus s = rig.Status();
		CHECK(s.phrase == "Hello there." && !s.prompt && !s.canPlayPrompt && !s.canSelfTest && s.voice.empty());
		CHECK(!rig.session->PlayPrompt(false) && !rig.session->SpeakWord("hello", true));
		SAttemptPtr a = rig.Take(1.0);
		CHECK(a && a->mark.scored && !a->reference);
		CHECK(rig.engine->lastReference == nullptr);
	}

	// Commands from several threads at once: nothing deadlocks, the state stays legal.
	void TestHammer()
	{
		SRig rig;
		CHECK(rig.WaitState(ESessionState::Idle));
		std::atomic<bool> stop{ false };
		std::vector<std::thread> threads;
		for (int t = 0; t < 4; ++t)
		{
			threads.emplace_back([&rig, &stop, t]()
			{
				uint32_t n = uint32_t(t) * 7919u;
				while (!stop)
				{
					n = n * 1103515245u + 12345u;
					switch ((n >> 16) % 9)
					{
					case 0: rig.session->NextPhrase(); break;
					case 1: rig.session->PlayPrompt((n & 1) != 0); break;
					case 2: rig.session->StartAttempt(); break;
					case 3: rig.session->StopAttempt(); break;
					case 4: rig.session->Cancel(); break;
					case 5: rig.session->PlayTake(); break;
					case 6: rig.session->StopPlayback(); break;
					case 7: rig.session->SpeakWord("word", true); break;
					default: rig.session->GetHistory(); break;
					}
					rig.session->GetStatus();
					std::this_thread::sleep_for(std::chrono::microseconds(300));
				}
			});
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1500));
		stop = true;
		for (std::thread& thread : threads)
			thread.join();
		if (rig.Status().state == ESessionState::Recording)
			rig.session->Cancel();
		CHECK(rig.WaitSettled());
		CHECK(rig.session->NextPhrase());
		CHECK(rig.WaitState(ESessionState::Ready));
		CHECK(rig.Take(1.0) != nullptr);
	}
}

int main()
{
#ifdef _WIN32
	SetConsoleOutputCP(CP_UTF8);
#endif
	TestSplitSentences();
	TestPhraseSource();
	TestTally();
	TestBasicLoop();
	TestPlayback();
	TestOptionsAndErrors();
	TestVoices();
	TestCancel();
	TestReloads();
	TestWithoutTts();
	TestHammer();
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
