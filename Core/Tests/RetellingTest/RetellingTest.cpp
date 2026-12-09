// The Retelling exercise with fakes: no models, no audio devices.

#include "Core/Llm/LlamaLanguageModel.h"
#include "Core/Retelling/RetellingSession.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <thread>

using namespace LanguageTrainer::core;
using namespace LanguageTrainer::core::retelling;

namespace
{
	int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	typedef std::chrono::steady_clock TClock;
	typedef std::vector<std::string> TStrings;

	bool WaitFor(const std::function<bool()>& condition, int seconds = 5)
	{
		const auto until = TClock::now() + std::chrono::seconds(seconds);
		while (TClock::now() < until)
		{
			if (condition())
				return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return condition();
	}

	common::SLanguageProfilePtr English()
	{
		auto language = std::make_shared<common::SLanguageProfile>();
		language->id = "en-american";
		language->languageCode = "en";
		return language;
	}

	const char* const Text =
		"Tom lives in a small village near the sea. Every morning he walks to the harbour and buys fresh fish. "
		"Last winter a big storm destroyed 17 boats. The villagers repaired them together, and in spring they celebrated with a festival.";

	// ---- words ---------------------------------------------------------------------------

	void TestWords()
	{
		CHECK((SplitWords("Don't stop! It's Tom\xE2\x80\x99s 'boat' - well-known, 3.5 km.")
			== TStrings{ "don't", "stop", "it's", "tom's", "boat", "well", "known", "3", "5", "km" }));
		CHECK(SplitWords("  \n").empty());
		CHECK((SplitWords("\xC4\x8C" "ERN\xC3\x9D K\xC5\xAF\xC5\x87.") == TStrings{ "\xC4\x8D" "ern\xC3\xBD", "k\xC5\xAF\xC5\x88" }));   // Czech upper case

		auto same = [](const char* a, const char* b)
		{
			return SameWord(NormalizeWord(a, "en"), NormalizeWord(b, "en"), "en");
		};
		CHECK(same("celebrated", "celebrate") && same("celebrates", "celebrating") && same("celebration", "celebrate"));
		CHECK(same("boats", "boat") && same("villagers", "villager") && same("stories", "story") && same("boxes", "box"));
		CHECK(same("running", "run") && same("stopped", "stop") && same("tom's", "tom") && same("carried", "carry"));
		CHECK(same("17", "17th") && same("seventeenth", "17") && same("seventeen", "17") && same("first", "1st"));
		CHECK(same("officially", "official") && same("nation", "national"));
		CHECK(!same("17", "70") && !same("sea", "seat") && !same("storm", "story") && !same("interest", "internal") && !same("the", "them"));
		CHECK(!same("walk", "work") && !same("harbour", "hard"));
		// another language: no English endings, forms share their beginning
		CHECK(SameWord("prahy", "praha", "cs") && !SameWord("pes", "pero", "cs") && NormalizeWord("boats", "cs") == "boats");
	}

	// ---- judging -------------------------------------------------------------------------

	void TestEvaluate()
	{
		const common::SLanguageProfilePtr language = English();

		// the text itself: everything is covered, in order, nothing of one's own
		SRetellingResult result = EvaluateRetelling(Text, Text, 30.0, *language);
		CHECK(result.sentences.size() == 4 && result.covered == 4 && result.partly == 0 && result.missed == 0);
		CHECK(std::abs(result.score - 100.0) < 1e-9 && result.keyWords == result.keyWordsSaid && result.keyWords > 15);
		CHECK(result.order == 1.0 && result.ownWordsShare == 0.0);
		CHECK(result.wordsSpoken == 41 && std::abs(result.wordsPerMinute - 82.0) < 1e-9);
		for (const SSentenceCoverage& sentence : result.sentences)
			CHECK(sentence.coverage == ECoverage::Covered && sentence.missedWords.empty() && sentence.share == 1.0);
		// function words are not key words
		CHECK((result.sentences[0].saidWords == TStrings{ "tom", "lives", "small", "village", "near", "sea" }));

		// a retelling in other word forms, one sentence left out, one half told
		result = EvaluateRetelling(Text,
			"There is a man, Tom, living in a little village by the sea. A storm came in winter and seventeen boats were destroyed. "
			"Then the people had a celebration.", 20.0, *language);
		CHECK(result.sentences.size() == 4);
		CHECK(result.sentences[0].coverage == ECoverage::Covered);                 // tom, lives(living), village, sea; small, near missed
		CHECK((result.sentences[0].missedWords == TStrings{ "small", "near" }));
		CHECK(result.sentences[1].coverage == ECoverage::Missed && result.sentences[1].saidWords.empty());
		CHECK(result.sentences[2].coverage == ECoverage::Covered);                 // winter, storm, destroyed, 17, boats
		CHECK((result.sentences[2].missedWords == TStrings{ "last", "big" }));
		CHECK(result.sentences[3].coverage == ECoverage::Partly);                  // "village" stands for the villagers, "celebration"
		CHECK((result.sentences[3].saidWords == TStrings{ "villagers", "celebrated" }));
		CHECK(result.covered == 2 && result.partly == 1 && result.missed == 1);
		CHECK(result.score > 35.0 && result.score < 60.0);
		CHECK(result.ownWordsShare > 0.2 && result.ownWordsShare < 0.6);            // man, little, came, people ...
		CHECK(result.order == 1.0);
		CHECK(std::abs(result.wordsPerMinute - double(result.wordsSpoken) * 3.0) < 1e-9);

		// the sentences in another order
		result = EvaluateRetelling(Text,
			"The villagers repaired the boats together and celebrated in spring with a festival. Tom lives in a small village near the sea.",
			0.0, *language);
		CHECK(result.sentences[0].coverage == ECoverage::Covered && result.sentences[3].coverage == ECoverage::Covered);
		CHECK(result.order >= 0.0 && result.order < 1.0 && result.wordsPerMinute == 0.0);

		// something else entirely
		result = EvaluateRetelling(Text, "I like football and my dog is brown.", 5.0, *language);
		CHECK(result.score == 0.0 && result.missed == 4 && result.ownWordsShare == 1.0 && result.order == -1.0);

		// nothing said, no text
		result = EvaluateRetelling(Text, "", 0.0, *language);
		CHECK(result.score == 0.0 && result.wordsSpoken == 0 && result.sentences.size() == 4 && result.ownWordsShare == 0.0);
		result = EvaluateRetelling("", "Hello there.", 2.0, *language);
		CHECK(result.sentences.empty() && result.score == 0.0 && result.keyWords == 0 && result.wordsSpoken == 2);

		// a sentence of function words only is judged by all its words
		result = EvaluateRetelling("Yes, it is. No, it was not.", "Yes it is", 2.0, *language);
		CHECK(result.sentences.size() == 2 && result.sentences[0].coverage == ECoverage::Covered && result.sentences[0].share == 1.0);

		// the language's own stopwords replace the built-in list
		auto custom = std::make_shared<common::SLanguageProfile>(*language);
		custom->stopwords = { "tom", "sea" };
		result = EvaluateRetelling("Tom saw the sea.", "saw the", 1.0, *custom);
		CHECK((result.sentences[0].saidWords == TStrings{ "saw", "the" }) && result.sentences[0].share == 1.0);
	}

	// ---- the session ---------------------------------------------------------------------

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
			if (failStart)
				throw CommonLib::CExcBase("the microphone is gone");
			lastParams = params;
			m_recording = true;
			Listener()->OnRecordStarted();
			audio::SAudioLevel level;
			level.peak = 0.5f;
			Listener()->OnLevel(level);
			Listener()->OnSpeechDetected();
		}

		// Ends the take the way the real recorder does, on another thread.
		void Stop() override
		{
			if (!m_recording.exchange(false))
				return;
			Join();
			m_thread = std::thread([this]()
			{
				auto utterance = std::make_shared<audio::SUtterance>();
				utterance->samples.assign(size_t(takeSeconds * 16000.0), 0.1f);
				utterance->speechDetected = speech;
				if (audio::IRecorderListener* listener = Listener())
					listener->OnRecordFinished(utterance);
			});
		}

		void Cancel() override { m_recording = false; ++cancels; }
		bool IsRecording() const override { return m_recording; }

		~CFakeRecorder() override { Join(); }
		void Join() { if (m_thread.joinable()) m_thread.join(); }

		audio::IRecorderListener* Listener()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_listener;
		}

		bool failStart = false;
		bool speech = true;
		double takeSeconds = 12.0;
		audio::SRecorderParams lastParams;
		std::atomic<int> cancels{ 0 };

	private:
		std::mutex m_mutex;
		audio::IRecorderListener* m_listener = nullptr;
		std::atomic<bool> m_recording{ false };
		std::thread m_thread;
	};

	class CFakePlayer final : public audio::IAudioPlayer
	{
	public:
		void SetListener(audio::IAudioPlayerListener*) override {}
		void SetPlaybackDevice(audio::IAudioPlaybackDevicePtr) override {}
		audio::IAudioPlaybackDevicePtr GetPlaybackDevice() const override { return nullptr; }
		void Play(audio::SAudioClipPtr clip) override { lastSamples = clip->samples.size(); playing = true; ++plays; }
		void Stop() override { playing = false; ++stops; }
		bool WaitFinished(uint32_t) override { return !playing; }
		bool IsPlaying() const override { return playing; }
		double GetPositionSeconds() const override { return 0.0; }
		double GetDurationSeconds() const override { return 0.0; }

		std::atomic<bool> playing{ false };
		std::atomic<int> plays{ 0 };
		std::atomic<int> stops{ 0 };
		std::atomic<size_t> lastSamples{ 0 };
	};

	class CFakeSpeechToText final : public stt::ISpeechToText
	{
	public:
		std::string GetBackendName() const override { return "fake"; }

		stt::STranscript Transcribe(const std::vector<float>& samples, const std::string& languageCode,
			common::IProgressListener* progress, const common::ICancelToken* cancel) override
		{
			lastSamples = samples.size();
			lastLanguage = languageCode;
			++calls;
			if (progress != nullptr)
				progress->OnProgress("Speech to text", 50, 100);
			while (hold && !common::IsCancelled(cancel))
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			if (common::IsCancelled(cancel))
				return stt::STranscript();
			if (fail)
				throw CommonLib::CExcBase("the model is damaged");
			stt::STranscript transcript;
			transcript.text = text;
			return transcript;
		}

		std::string text = "Tom lives in a village near the sea and a storm destroyed the boats.";
		std::atomic<bool> hold{ false };
		bool fail = false;
		std::atomic<int> calls{ 0 };
		size_t lastSamples = 0;
		std::string lastLanguage;
	};

	class CFakeLanguageModel final : public llm::ILanguageModel
	{
	public:
		std::string GetName() const override { return "fake"; }
		bool IsReady() override { return true; }

		std::string Complete(const std::vector<llm::SChatMessage>& messages, const llm::SGenerationParams& params,
			const common::ICancelToken* cancel) override
		{
			lastMessages = messages;
			lastParams = params;
			++calls;
			if (params.progress)
				params.progress(300, 1000);
			while (hold && !common::IsCancelled(cancel))
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
			if (common::IsCancelled(cancel))
				return std::string();
			if (fail)
				throw CommonLib::CExcBase("out of memory");
			return answer;
		}

		std::string answer = "SCORE: 70\nSUMMARY: You told the main events.\nMISSING:\n- Tom buys fish every morning.\nWRONG:\nnone\nLANGUAGE:\n- a storm destroy -> a storm destroyed";
		std::atomic<bool> hold{ false };
		bool fail = false;
		std::atomic<int> calls{ 0 };
		std::vector<llm::SChatMessage> lastMessages;
		llm::SGenerationParams lastParams;
	};

	struct SRig
	{
		std::shared_ptr<CFakeLanguageModel> model = std::make_shared<CFakeLanguageModel>();
		bool modelInstalled = true;
		bool withModel = true;
		std::shared_ptr<CFakeRecorder> recorder = std::make_shared<CFakeRecorder>();
		std::shared_ptr<CFakePlayer> player = std::make_shared<CFakePlayer>();
		std::shared_ptr<CFakeSpeechToText> engine = std::make_shared<CFakeSpeechToText>();
		bool installed = true;
		std::atomic<int> provided{ 0 };
		SRetellingConfig config;

		SRig()
		{
			config.language = English();
			config.recorder.silenceTimeoutMs = 8000;
		}

		IRetellingSessionPtr Session()
		{
			return CreateRetellingSession(recorder, player, [this](common::IProgressListener* progress) -> stt::ISpeechToTextPtr
			{
				++provided;
				if (!installed)
					throw CommonLib::CExcBase("The speech-to-text model is not installed");
				if (progress != nullptr)
					progress->OnProgress("load", 1, 2);
				return engine;
			}, !withModel ? TLanguageModelProvider() : [this]() -> llm::ILanguageModelPtr
			{
				if (!modelInstalled)
					throw CommonLib::CExcBase("The language model is not installed");
				return model;
			}, config);
		}
	};

	void TestSession()
	{
		SRig rig;
		IRetellingSessionPtr session = rig.Session();
		SRetellingStatus status = session->GetStatus();
		CHECK(status.state == ERetellingState::Idle && status.canRecord && !status.canStop && !status.canPlayTake && !status.attempt);
		CHECK(!session->Stop() && !session->PlayTake());

		session->SetSourceText(Text);
		CHECK(session->GetSourceText() == Text);
		CHECK(session->StartRecording());
		status = session->GetStatus();
		CHECK(status.state == ERetellingState::Recording && status.speechHeard && status.inputLevel == 0.5f && status.canStop && !status.canRecord);
		CHECK(rig.recorder->lastParams.silenceTimeoutMs == 8000);
		CHECK(!session->StartRecording() && !session->PlayTake());

		// Stop: the take is turned into text and judged
		rig.engine->hold = true;
		CHECK(session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().state == ERetellingState::Transcribing && rig.engine->calls == 1; }));
		status = session->GetStatus();
		CHECK(status.stage == "Turning speech into text" && status.progress == 0.5 && status.canStop && !status.canRecord && !status.attempt);
		CHECK(status.step == 1 && status.steps == 1);
		rig.engine->hold = false;
		CHECK(WaitFor([&]() { return session->GetStatus().state == ERetellingState::Idle; }));
		status = session->GetStatus();
		CHECK(status.attempt && status.attempt->id == 1 && status.attempt->transcript == rig.engine->text && status.attempt->sourceText == Text);
		CHECK(std::abs(status.attempt->seconds - 12.0) < 1e-6 && status.attempt->result.sentences.size() == 4);
		CHECK(status.attempt->result.sentences[0].coverage == ECoverage::Covered && status.attempt->result.score > 20.0);
		CHECK(std::abs(status.attempt->result.wordsPerMinute - 14.0 * 5.0) < 1e-6);
		CHECK(rig.engine->lastSamples == 12 * 16000 && rig.engine->lastLanguage == "en" && rig.provided == 1);
		CHECK(status.canRecord && status.canPlayTake && status.hasTake && status.message.empty());
		CHECK(status.attempt->check == ERetellingCheck::KeyWords && status.attempt->feedback.IsEmpty() && status.attempt->feedbackProblem.empty() && rig.model->calls == 0);

		// the take is played back; Stop ends it
		CHECK(session->PlayTake());
		CHECK(rig.player->plays == 1 && rig.player->lastSamples == 12 * 16000);
		status = session->GetStatus();
		CHECK(status.playingTake && status.canStop && !status.canPlayTake);
		CHECK(session->Stop() && rig.player->stops == 1 && !session->GetStatus().playingTake);
		CHECK(session->PlayTake());
		rig.player->playing = false;   // it ended by itself
		CHECK(!session->GetStatus().playingTake && session->GetStatus().canPlayTake);

		// a second retelling: cancelled while it is judged, the first result stays
		CHECK(session->StartRecording());
		rig.engine->hold = true;
		CHECK(session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().state == ERetellingState::Transcribing && rig.engine->calls == 2; }));
		CHECK(session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().state == ERetellingState::Idle; }));
		status = session->GetStatus();
		CHECK(status.attempt && status.attempt->id == 1 && status.message == "Cancelled." && !status.messageIsError && status.messageId == 1);
		rig.engine->hold = false;

		// nothing was said; too short
		rig.recorder->speech = false;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().messageId == 2; }));
		CHECK(session->GetStatus().state == ERetellingState::Idle && session->GetStatus().message.find("Nothing was heard") == 0 && rig.engine->calls == 2);
		rig.recorder->speech = true;
		rig.recorder->takeSeconds = 0.4;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().messageId == 3; }));
		CHECK(rig.engine->calls == 2);
		rig.recorder->takeSeconds = 12.0;

		// no words recognized; the engine fails; the model is not installed
		rig.engine->text.clear();
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().messageId == 4; }));
		CHECK(session->GetStatus().message.find("No words") == 0 && !session->GetStatus().messageIsError);
		rig.engine->fail = true;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().messageId == 5; }));
		CHECK(session->GetStatus().messageIsError && session->GetStatus().message.find("damaged") != std::string::npos);
		rig.engine->fail = false;
		rig.installed = false;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().messageId == 6; }));
		CHECK(session->GetStatus().messageIsError && session->GetStatus().message.find("not installed") != std::string::npos);
		CHECK(session->GetStatus().attempt && session->GetStatus().attempt->id == 1 && session->GetStatus().canRecord);
		rig.installed = true;

		// the microphone fails to start
		rig.recorder->failStart = true;
		CHECK(!session->StartRecording());
		CHECK(session->GetStatus().state == ERetellingState::Idle && session->GetStatus().messageIsError && session->GetStatus().messageId == 7);
		rig.recorder->failStart = false;

		// a new result replaces the old one, judged against the text of that moment
		rig.engine->text = "The villagers celebrated with a festival in spring.";
		session->SetSourceText("In spring the villagers celebrated with a festival.");
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 2; }));
		CHECK(session->GetStatus().attempt->result.score == 100.0);

		// destroyed while recording, and while judging
		CHECK(session->StartRecording());
		session.reset();
		CHECK(rig.recorder->cancels >= 1 && rig.recorder->Listener() == nullptr);
		rig.recorder->Join();
		session = rig.Session();
		rig.engine->hold = true;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().state == ERetellingState::Transcribing; }));
		session.reset();   // cancels and waits
		rig.engine->hold = false;

		auto throws = [](const std::function<void()>& call) { try { call(); } catch (const std::exception&) { return true; } return false; };
		CHECK(throws([&]() { CreateRetellingSession(nullptr, rig.player, [](common::IProgressListener*) { return stt::ISpeechToTextPtr(); }, nullptr, rig.config); }));
		CHECK(throws([&]() { CreateRetellingSession(rig.recorder, rig.player, nullptr, nullptr, rig.config); }));
		SRetellingConfig bad = rig.config;
		bad.language = nullptr;
		CHECK(throws([&]() { CreateRetellingSession(rig.recorder, rig.player, [](common::IProgressListener*) { return stt::ISpeechToTextPtr(); }, nullptr, bad); }));
	}

	// ---- the language model's feedback ----------------------------------------------------

	void TestFeedbackText()
	{
		// the format that is asked for
		SRetellingFeedback feedback = ParseFeedback(
			"SCORE: 65\nSUMMARY: You told the main events but left out the morning routine.\nMISSING:\n- Tom buys fresh fish every morning.\n- The villagers repaired the boats.\n"
			"WRONG:\n- You said seven boats; the text says 17.\nLANGUAGE:\n- a storm destroy -> a storm destroyed\n");
		CHECK(feedback.score == 65 && feedback.summary == "You told the main events but left out the morning routine.");
		CHECK((feedback.missing == TStrings{ "Tom buys fresh fish every morning.", "The villagers repaired the boats." }));
		CHECK((feedback.wrong == TStrings{ "You said seven boats; the text says 17." }));
		CHECK((feedback.language == TStrings{ "a storm destroy -> a storm destroyed" }) && !feedback.IsEmpty());

		// what models really write: markdown, other bullets, "none", a score out of 100, a summary on two lines
		feedback = ParseFeedback(
			"**SCORE:** 85/100\n\n**Summary:** Well done.\nYou kept the order.\n\n### Missing:\n* the festival in spring\n\xE2\x80\xA2 the harbour\n1. the fish\n\n"
			"**WRONG:** None.\n**LANGUAGE:**\n- none\n");
		CHECK(feedback.score == 85 && feedback.summary == "Well done. You kept the order.");
		CHECK((feedback.missing == TStrings{ "the festival in spring", "the harbour", "the fish" }) && feedback.wrong.empty() && feedback.language.empty());
		// an item on the heading's line; a score above 100; unknown text before the sections is ignored
		feedback = ParseFeedback("Here is my feedback.\nScore: 120\nWrong: you said Tim; the text says Tom\nLanguage: n/a");
		CHECK(feedback.score == 100 && (feedback.wrong == TStrings{ "you said Tim; the text says Tom" }) && feedback.language.empty() && feedback.summary.empty());
		// nothing usable; too many items
		CHECK(ParseFeedback("I cannot help with that.").IsEmpty() && ParseFeedback("").IsEmpty());
		CHECK(ParseFeedback("MISSING:\n- a\n- b\n- c\n- d\n- e\n- f\n- g\n- h").missing.size() == 6);

		// the prompt: both texts, the format, long texts cut
		const common::SLanguageProfilePtr language = English();
		std::vector<llm::SChatMessage> prompt = MakeFeedbackPrompt("  The cat sat.  ", "A cat was sitting.", *language);
		CHECK(prompt.size() == 2 && prompt[0].role == llm::EChatRole::System && prompt[1].role == llm::EChatRole::User);
		CHECK(prompt[0].content.find("teacher of English") != std::string::npos && prompt[0].content.find("SCORE:") != std::string::npos);
		CHECK(prompt[1].content == "ORIGINAL TEXT:\nThe cat sat.\n\nRETELLING:\nA cat was sitting.");
		prompt = MakeFeedbackPrompt(std::string(20000, 'a'), "short", *language);
		CHECK(prompt[1].content.size() < 5100 && prompt[1].content.find(" ...\n\nRETELLING:\nshort") != std::string::npos);

		// a thinking model's reasoning is not the answer
		CHECK(llm::StripThinking("<think>\nLet me see.\n</think>\n\nSCORE: 50") == "SCORE: 50");
		CHECK(llm::StripThinking("  plain  ") == "plain" && llm::StripThinking("a<think>x</think>b<think>y</think>c") == "abc");
		CHECK(llm::StripThinking("<think>never ends").empty() && llm::StripThinking("").empty());

		// WriteFeedback: low temperature, thinking off; an unusable answer is an error
		CFakeLanguageModel model;
		struct SProgress : common::IProgressListener
		{
			void OnProgress(const std::string& stage, uint64_t done, uint64_t total) override { last = stage; share = double(done) / double(total); }
			std::string last;
			double share = 0.0;
		} progress;
		feedback = WriteFeedback(model, "The cat sat.", "A cat sat.", *language, &progress, nullptr);
		CHECK(progress.last == "Writing feedback" && progress.share == 0.3);
		CHECK(feedback.score == 70 && model.lastParams.temperature < 0.5f && model.lastParams.disableThinking && model.lastParams.maxTokens >= 300);
		CHECK(model.lastMessages.size() == 2);
		model.answer = "Sorry.";
		bool threw = false;
		try { WriteFeedback(model, "a", "b", *language, nullptr, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);
	}

	void TestSessionFeedback()
	{
		SRig rig;
		rig.config.check = ERetellingCheck::LanguageModel;
		IRetellingSessionPtr session = rig.Session();
		CHECK(session->GetCheck() == ERetellingCheck::LanguageModel);
		session->SetSourceText(Text);

		// the key words first, then the model: its stage is shown, its feedback is in the result
		rig.model->hold = true;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().stage == "Writing feedback" && rig.model->calls == 1; }));
		SRetellingStatus working = session->GetStatus();
		CHECK(working.state == ERetellingState::Transcribing && !working.attempt);
		CHECK(working.step == 2 && working.steps == 2 && working.progress == 0.3 && working.stageSeconds >= 0.0);
		std::this_thread::sleep_for(std::chrono::milliseconds(60));
		CHECK(session->GetStatus().stageSeconds >= 0.05);
		rig.model->hold = false;
		CHECK(WaitFor([&]() { return session->GetStatus().attempt != nullptr; }));
		SRetellingAttemptPtr attempt = session->GetStatus().attempt;
		CHECK(attempt->check == ERetellingCheck::LanguageModel && attempt->feedback.score == 70 && attempt->feedbackProblem.empty());
		CHECK(attempt->feedback.missing.size() == 1 && attempt->feedback.language.size() == 1 && attempt->result.sentences.size() == 4);
		CHECK(rig.model->lastMessages.back().content.find(rig.engine->text) != std::string::npos
			&& rig.model->lastMessages.back().content.find("Tom lives in a small village") != std::string::npos);

		// the model fails, or is not installed: the key-word result stands, the reason is kept
		rig.model->fail = true;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 2; }));
		attempt = session->GetStatus().attempt;
		CHECK(attempt->feedback.IsEmpty() && attempt->feedbackProblem.find("out of memory") != std::string::npos && attempt->result.score > 0.0);
		rig.model->fail = false;
		rig.modelInstalled = false;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 3; }));
		CHECK(session->GetStatus().attempt->feedbackProblem.find("not installed") != std::string::npos);
		rig.modelInstalled = true;

		// Stop while the feedback is written: the result comes without it
		rig.model->hold = true;
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().stage == "Writing feedback"; }));
		CHECK(session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 4; }));
		CHECK(session->GetStatus().attempt->feedback.IsEmpty() && session->GetStatus().attempt->feedbackProblem.find("cancelled") != std::string::npos);
		rig.model->hold = false;

		// switched to key words: the model is not asked
		const int calls = rig.model->calls;
		session->SetCheck(ERetellingCheck::KeyWords);
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt && session->GetStatus().attempt->id == 5; }));
		CHECK(rig.model->calls == calls && session->GetStatus().attempt->check == ERetellingCheck::KeyWords && session->GetStatus().attempt->feedbackProblem.empty());

		// a program without a language model
		rig.withModel = false;
		session.reset();   // it takes itself off the recorder: before the next one puts itself on
		session = rig.Session();
		session->SetSourceText(Text);
		CHECK(session->StartRecording() && session->Stop());
		CHECK(WaitFor([&]() { return session->GetStatus().attempt != nullptr; }));
		CHECK(!session->GetStatus().attempt->feedbackProblem.empty() && session->GetStatus().attempt->result.score > 0.0);
	}

	// The real llama.cpp engine, when a model is given: it loads, answers and can be cancelled.
	void TestLlama()
	{
		const char* file = std::getenv("LANGUAGETRAINER_LLAMA_TEST_MODEL");
		const llm::ILanguageModelFactoryPtr factory = llm::CreateLlamaFactory();
		if (!factory)
		{
			std::printf("llama.cpp: not in this build\n");
			return;
		}
		bool threw = false;
		try
		{
			llm::SLanguageModelConfig config;
			config.modelFile = "no-such-model.gguf";
			factory->Create(config);
		}
		catch (const std::exception&)
		{
			threw = true;
		}
		CHECK(threw);
		if (file == nullptr || file[0] == '\0')
		{
			std::printf("llama.cpp: in this build; no test model given\n");
			return;
		}
		llm::SLanguageModelConfig config;
		config.modelFile = file;
		config.threads = 2;
		config.contextTokens = 256;
		// asked for the graphics card: used when this build and computer have one, else the CPU
		config.useGpu = true;
		const std::string gpu = llm::GetGpuName();
		const llm::ILanguageModelPtr model = factory->Create(config);
		std::printf("llama.cpp: graphics card '%s', model '%s'\n", gpu.c_str(), model->GetName().c_str());
		CHECK(gpu.empty() == (model->GetName().find("(GPU)") == std::string::npos));
		CHECK(model->IsReady() && !model->GetName().empty());
		llm::SGenerationParams params;
		params.maxTokens = 12;
		std::vector<llm::SChatMessage> messages = { { llm::EChatRole::System, "You are brief." }, { llm::EChatRole::User, "Say hello." } };
		uint32_t reports = 0, lastDone = 0, most = 0;
		params.progress = [&](uint32_t done, uint32_t total) { ++reports; CHECK(done >= lastDone && done <= total); lastDone = done; most = total; };
		const std::string first = model->Complete(messages, params, nullptr);
		CHECK(reports >= 3 && most > 12 && lastDone > 0);
		params.progress = nullptr;
		params.temperature = 0.0f;
		const std::string greedy = model->Complete(messages, params, nullptr);
		CHECK(greedy == model->Complete(messages, params, nullptr));   // a fresh context each time, the same answer
		std::printf("llama.cpp: ran; sampled %zu bytes, greedy %zu bytes\n", first.size(), greedy.size());

		common::CCancelFlag cancel;
		cancel.Cancel();
		CHECK(model->Complete(messages, params, &cancel).empty());
		// a prompt that does not fit is refused, and the model still works after it
		messages.back().content = std::string(4000, 'a');
		threw = false;
		try { model->Complete(messages, params, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);
		messages.back().content = "Say hello.";
		CHECK(greedy == model->Complete(messages, params, nullptr));
	}

	// ---- the engine ----------------------------------------------------------------------

	void TestTranscriptText()
	{
		CHECK(stt::CleanTranscriptText("  Hello   there. ") == "Hello there.");
		CHECK(stt::CleanTranscriptText("[BLANK_AUDIO]").empty());
		CHECK(stt::CleanTranscriptText(" (music) So, *laughs* we went [inaudible] home.\n") == "So, we went home.");
	}

	// The real engine, when a model is given: it loads, runs and can be cancelled.
	void TestWhisper()
	{
		const char* model = std::getenv("LANGUAGETRAINER_WHISPER_TEST_MODEL");
		const stt::ISpeechToTextFactoryPtr factory = stt::CreateWhisperFactory();
		if (!factory)
		{
			std::printf("whisper.cpp: not in this build\n");
			return;
		}
		bool threw = false;
		try
		{
			stt::SSpeechToTextConfig config;
			config.modelFile = "no-such-model.bin";
			factory->Create(config);
		}
		catch (const std::exception&)
		{
			threw = true;
		}
		CHECK(threw);
		if (model == nullptr || model[0] == '\0')
		{
			std::printf("whisper.cpp: in this build; no test model given\n");
			return;
		}
		stt::SSpeechToTextConfig config;
		config.modelFile = model;
		config.threads = 2;
		config.useGpu = true;   // falls back to the CPU where there is no card
		const stt::ISpeechToTextPtr engine = factory->Create(config);
		CHECK(engine->GetBackendName() == "whisper.cpp");

		struct SProgress : common::IProgressListener
		{
			void OnProgress(const std::string&, uint64_t done, uint64_t total) override { last = done; all = total; ++calls; }
			uint64_t last = 0, all = 0;
			int calls = 0;
		} progress;
		// 12 s of a quiet tone: whatever the words, the call runs through and reports progress
		std::vector<float> samples(12 * 16000);
		for (size_t i = 0; i < samples.size(); ++i)
			samples[i] = 0.05f * float(std::sin(double(i) * 2.0 * 3.14159265358979 * 220.0 / 16000.0));
		const stt::STranscript transcript = engine->Transcribe(samples, "en", &progress, nullptr);
		std::printf("whisper.cpp: ran, %zu segments, text '%.60s', progress calls %d (last %llu of %llu)\n", transcript.segments.size(),
			transcript.text.c_str(), progress.calls, (unsigned long long)progress.last, (unsigned long long)progress.all);
		CHECK(progress.all == 100 || progress.calls == 0);

		common::CCancelFlag cancel;
		cancel.Cancel();
		CHECK(engine->Transcribe(samples, "en", nullptr, &cancel).text.empty());
		CHECK(engine->Transcribe({}, "en", nullptr, nullptr).text.empty());
	}
}

int main()
{
	TestWords();
	TestEvaluate();
	TestSession();
	TestFeedbackText();
	TestSessionFeedback();
	TestTranscriptText();
	TestLlama();
	TestWhisper();
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
