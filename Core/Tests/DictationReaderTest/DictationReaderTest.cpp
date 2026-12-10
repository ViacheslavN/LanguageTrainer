// The dictation reader with fakes: no models, no audio devices.

#include "Core/Dictation/DictationReader.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

using namespace LanguageTrainer::core;
using namespace LanguageTrainer::core::dictation;

namespace
{
	int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	typedef std::chrono::steady_clock TClock;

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

	// What was asked of the synthesizer: "text@speed".
	struct SLog
	{
		std::mutex mutex;
		std::vector<std::string> synthesized;
		std::vector<std::string> played;      // the text of each clip played, in order

		std::vector<std::string> Played()
		{
			std::lock_guard<std::mutex> lock(mutex);
			return played;
		}
	};

	// A clip remembers its text in its sample count: the fakes look it up by pointer.
	class CFakeSynthesizer final : public tts::ISpeechSynthesizer
	{
	public:
		explicit CFakeSynthesizer(std::shared_ptr<SLog> log) : m_log(std::move(log)) {}

		std::string GetBackendName() const override { return "fake"; }
		std::vector<tts::SVoice> GetVoices() const override { return { { "v1", "Voice one", "en", "american" } }; }

		audio::SAudioClipPtr Synthesize(const std::string& text, const tts::SSynthesisOptions& options, const common::ICancelToken* cancel) override
		{
			if (text.find("BOOM") != std::string::npos)
				throw CommonLib::CExcBase("synthesis failed");
			if (delayMs > 0)
				std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
			if (common::IsCancelled(cancel))
				return nullptr;
			audio::SAudioFormat format;
			format.sampleRate = 1000;
			format.channels = 1;
			auto clip = std::make_shared<audio::SAudioClip>(std::vector<float>(100, 0.0f), format);   // 0.1 s
			std::lock_guard<std::mutex> lock(m_log->mutex);
			char speed[16];
			std::snprintf(speed, sizeof(speed), "%.2f", double(options.speed));
			m_log->synthesized.push_back(text + "@" + speed + "/" + options.voiceId);
			texts[clip.get()] = text;
			return clip;
		}

		int delayMs = 0;
		std::map<const audio::SAudioClip*, std::string> texts;   // guarded by the log's mutex

	private:
		std::shared_ptr<SLog> m_log;
	};

	class CFakeFactory final : public tts::ISpeechSynthesizerFactory
	{
	public:
		tts::ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile&, common::IProgressListener*) override
		{
			++creates;
			return synthesizer;
		}

		std::shared_ptr<CFakeSynthesizer> synthesizer;
		std::atomic<int> creates{ 0 };
	};

	// Plays a clip for 'playMs' of real time.
	class CFakePlayer final : public audio::IAudioPlayer
	{
	public:
		CFakePlayer(std::shared_ptr<SLog> log, std::shared_ptr<CFakeSynthesizer> synthesizer) : m_log(std::move(log)), m_synthesizer(std::move(synthesizer)) {}

		void SetListener(audio::IAudioPlayerListener*) override {}
		void SetPlaybackDevice(audio::IAudioPlaybackDevicePtr) override {}
		audio::IAudioPlaybackDevicePtr GetPlaybackDevice() const override { return nullptr; }

		void Play(audio::SAudioClipPtr clip) override
		{
			if (failPlay)
				throw CommonLib::CExcBase("the speaker is gone");
			std::lock_guard<std::mutex> lock(m_log->mutex);
			m_log->played.push_back(m_synthesizer->texts[clip.get()]);
			m_until = TClock::now() + std::chrono::milliseconds(playMs);
			m_playing = true;
		}

		void Stop() override
		{
			std::lock_guard<std::mutex> lock(m_log->mutex);
			m_playing = false;
			++stops;
		}

		bool WaitFinished(uint32_t timeoutMs) override
		{
			const auto until = TClock::now() + std::chrono::milliseconds(timeoutMs);
			for (;;)
			{
				if (!IsPlaying())
					return true;
				if (TClock::now() >= until)
					return false;
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}

		bool IsPlaying() const override
		{
			std::lock_guard<std::mutex> lock(m_log->mutex);
			return m_playing && TClock::now() < m_until;
		}

		double GetPositionSeconds() const override { return 0.0; }
		double GetDurationSeconds() const override { return 0.0; }

		std::atomic<int> playMs{ 0 };
		std::atomic<bool> failPlay{ false };
		int stops = 0;

	private:
		std::shared_ptr<SLog> m_log;
		std::shared_ptr<CFakeSynthesizer> m_synthesizer;
		bool m_playing = false;
		TClock::time_point m_until;
	};

	struct SRig
	{
		std::shared_ptr<SLog> log = std::make_shared<SLog>();
		std::shared_ptr<CFakeSynthesizer> synthesizer = std::make_shared<CFakeSynthesizer>(log);
		std::shared_ptr<CFakeFactory> factory = std::make_shared<CFakeFactory>();
		std::shared_ptr<CFakePlayer> player = std::make_shared<CFakePlayer>(log, synthesizer);
		SReaderConfig config;

		SRig()
		{
			factory->synthesizer = synthesizer;
			auto language = std::make_shared<common::SLanguageProfile>();
			language->id = "en-american";
			language->ttsVoice = "v1";
			config.language = language;
			config.pauseScale = 0.0;
			// plain parts of up to five words, said twice; the tests of the other ways change this
			config.options.partWords = 5;
			config.options.repeats = 2;
			config.options.dictationSpeed = 0.8;
			config.options.wordPause = 0.0;
			config.options.speakPunctuation = false;
		}

		void English(bool british = false)
		{
			auto language = std::make_shared<common::SLanguageProfile>(*config.language);
			language->languageCode = "en";
			language->id = british ? "en-british" : "en-american";
			config.language = language;
		}

		IDictationReaderPtr Reader() { return CreateDictationReader(factory, player, config); }
	};

	typedef std::vector<std::string> TStrings;

	void TestSplitParts()
	{
		CHECK(SplitParts("", 5).empty());
		CHECK(SplitParts("Hello.", 5) == TStrings{ "Hello." });
		CHECK(SplitParts("  The   cat sat\ton the mat. ", 6) == TStrings{ "The cat sat on the mat." });
		// clauses
		CHECK((SplitParts("When it rains, we stay at home.", 5) == TStrings{ "When it rains,", "we stay at home." }));
		// a long clause: pieces of about equal length (7 words -> 4 + 3, not 5 + 2)
		CHECK((SplitParts("I think we should go there tomorrow.", 5) == TStrings{ "I think we should", "go there tomorrow." }));
		CHECK((SplitParts("one two three four five six seven eight nine ten eleven", 5) == TStrings{ "one two three four", "five six seven eight", "nine ten eleven" }));
		// a one-word clause joins its neighbour
		CHECK((SplitParts("However, we stayed.", 5) == TStrings{ "However, we stayed." }));
		CHECK((SplitParts("We stayed at home, however.", 5) == TStrings{ "We stayed at home, however." }));
		CHECK((SplitParts("Yes, no, maybe.", 5) == TStrings{ "Yes, no, maybe." }));
		// a dash closes the clause before it
		CHECK((SplitParts("He came late \xE2\x80\x94 as he always does.", 5) == TStrings{ "He came late \xE2\x80\x94", "as he always does." }));
		// every word is kept, in order
		const std::string sentence = "Although the weather was bad, the children, who had waited all week, went out to play in the garden; nobody stopped them.";
		for (uint32_t words = 2; words <= 12; ++words)
		{
			std::string joined;
			for (const std::string& part : SplitParts(sentence, words))
			{
				joined += (joined.empty() ? "" : " ") + part;
				size_t count = 1;
				for (char c : part)
					count += c == ' ';
				CHECK(count <= words || words < 2);
			}
			CHECK(joined == sentence);
		}
	}

	void TestListen()
	{
		SRig rig;
		rig.config.options.speed = 1.1;
		IDictationReaderPtr reader = rig.Reader();
		CHECK(reader->GetStatus().state == EReaderState::Idle && !reader->GetStatus().finished);
		CHECK(!reader->Start("   \n ", EReadMode::Listen));
		CHECK(reader->Start("First one. Second one, with a clause!\nThird", EReadMode::Listen));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		SReaderStatus status = reader->GetStatus();
		CHECK(status.state == EReaderState::Idle && status.error.empty() && status.sentence == 3 && status.sentenceCount == 3 && status.mode == EReadMode::Listen);
		CHECK((rig.log->Played() == TStrings{ "First one.", "Second one, with a clause!", "Third" }));
		CHECK(rig.log->synthesized[0] == "First one.@1.10/v1");
		CHECK(rig.factory->creates == 1);
	}

	void TestDictation()
	{
		SRig rig;
		rig.config.voice = "v2";
		rig.config.options.dictationSpeed = 0.7;
		rig.config.options.repeats = 2;
		rig.config.options.sentenceFirst = true;
		IDictationReaderPtr reader = rig.Reader();
		CHECK(reader->Start("When it rains, we stay at home. Short one.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		// the sentence whole, then each part twice; a one-part sentence is not read whole first
		CHECK((rig.log->Played() == TStrings{ "When it rains, we stay at home.", "When it rains,", "When it rains,", "we stay at home.", "we stay at home.",
			"Short one.", "Short one." }));
		std::vector<std::string> synthesized;
		{
			std::lock_guard<std::mutex> lock(rig.log->mutex);
			synthesized = rig.log->synthesized;
		}
		CHECK((synthesized == TStrings{ "When it rains, we stay at home.@1.00/v2", "When it rains,@0.70/v2", "we stay at home.@0.70/v2", "Short one.@0.70/v2" }));
		const SReaderStatus status = reader->GetStatus();
		CHECK(status.sentence == 2 && status.part == 1 && status.partCount == 1 && status.repeat == 2 && status.repeats == 2);

		// without the whole sentence first, three repeats
		SReaderConfig config = reader->GetConfig();
		config.options.sentenceFirst = false;
		config.options.repeats = 3;
		reader->SetConfig(config);
		{
			std::lock_guard<std::mutex> lock(rig.log->mutex);
			rig.log->played.clear();
		}
		CHECK(reader->Start("When it rains, we stay at home.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		CHECK((rig.log->Played() == TStrings{ "When it rains,", "When it rains,", "When it rains,", "we stay at home.", "we stay at home.", "we stay at home." }));
	}

	// The default: the dictation starts with the first part at once.
	void TestDictationStartsAtOnce()
	{
		SRig rig;
		IDictationReaderPtr reader = rig.Reader();
		CHECK(!CreateDictationReader(rig.factory, rig.player, SReaderConfig{ rig.config.language, "", SDictationOptions(), 0.0 })->GetConfig().options.sentenceFirst);
		CHECK(reader->Start("When it rains, we stay at home.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		CHECK((rig.log->Played() == TStrings{ "When it rains,", "When it rains,", "we stay at home.", "we stay at home." }));
		std::lock_guard<std::mutex> lock(rig.log->mutex);
		CHECK(rig.log->synthesized.front() == "When it rains,@0.80/v1");
	}

	typedef std::vector<SSpokenPiece> TPieces;

	void TestPlanPart()
	{
		SRig rig;
		rig.English();
		const common::SLanguageProfilePtr americanProfile = rig.config.language;   // kept: the rig takes another below
		const common::SLanguageProfile& american = *americanProfile;
		SDictationOptions options;
		CHECK(options.wordPause == 0.0 && options.speakPunctuation && options.repeats == 1 && options.partWords == 3);
		options.wordPause = 1.0;   // word by word first
		CHECK(CanSpeakPunctuation(american));
		bool quote = false;
		CHECK((PlanPart("When it rains,", options, american, quote) == TPieces{ { "When", false }, { "it", false }, { "rains", false }, { "comma", true } }));
		CHECK((PlanPart("we stay at home.", options, american, quote) == TPieces{ { "we", false }, { "stay", false }, { "at", false }, { "home", false }, { "period", true } }));
		// marks inside a word stay; several marks in a row; brackets
		CHECK((PlanPart("Don't pay 3.5 (well-known)!?", options, american, quote)
			== TPieces{ { "Don't", false }, { "pay", false }, { "3.5", false }, { "open parenthesis", true }, { "well-known", false },
				{ "close parenthesis", true }, { "exclamation point", true }, { "question mark", true } }));
		CHECK((PlanPart("Wait... what\xE2\x80\xA6 [sic]", options, american, quote)
			== TPieces{ { "Wait", false }, { "ellipsis", true }, { "what", false }, { "ellipsis", true }, { "open square bracket", true }, { "sic", false }, { "close square bracket", true } }));
		// quotes: curly ones by their shape, straight ones in turn, also across parts
		CHECK((PlanPart("\xE2\x80\x9CYes,\xE2\x80\x9D she said.", options, american, quote)
			== TPieces{ { "open quotes", true }, { "Yes", false }, { "comma", true }, { "close quotes", true }, { "she", false }, { "said", false }, { "period", true } }));
		quote = false;
		CHECK((PlanPart("He said, \"No", options, american, quote) == TPieces{ { "He", false }, { "said", false }, { "comma", true }, { "open quotes", true }, { "No", false } }));
		CHECK(quote);
		CHECK((PlanPart("way.\"", options, american, quote) == TPieces{ { "way", false }, { "period", true }, { "close quotes", true } }));
		CHECK(!quote);
		// dashes
		CHECK((PlanPart("late \xE2\x80\x94 again -", options, american, quote) == TPieces{ { "late", false }, { "dash", true }, { "again", false }, { "dash", true } }));

		// British names
		rig.English(true);
		CHECK((PlanPart("(Stop.)!", options, *rig.config.language, quote)
			== TPieces{ { "open bracket", true }, { "Stop", false }, { "full stop", true }, { "close bracket", true }, { "exclamation mark", true } }));

		// in one go: the words up to a mark are one piece, and the voice still gets the mark
		options.wordPause = 0.0;
		CHECK((PlanPart("When it rains, we stay (mostly) at home.", options, american, quote)
			== TPieces{ { "When it rains,", false }, { "comma", true }, { "we stay", false }, { "open parenthesis", true }, { "mostly", false },
				{ "close parenthesis", true }, { "at home.", false }, { "period", true } }));
		// the marks are not said: the text as it is
		options.speakPunctuation = false;
		CHECK((PlanPart("When it rains, we stay.", options, american, quote) == TPieces{ { "When it rains, we stay.", false } }));
		options.wordPause = 1.0;
		CHECK((PlanPart("When it rains,", options, american, quote) == TPieces{ { "When", false }, { "it", false }, { "rains,", false } }));

		// a language without names: nothing is said for the marks
		common::SLanguageProfile other;
		other.languageCode = "es";
		options.speakPunctuation = true;
		CHECK(!CanSpeakPunctuation(other));
		CHECK((PlanPart("Hola, amigo.", options, other, quote) == TPieces{ { "Hola,", false }, { "amigo.", false } }));
		// Czech: its own names, and the left quote closes
		common::SLanguageProfile czech;
		czech.languageCode = "cs";
		quote = false;
		const TPieces pieces = PlanPart("\xE2\x80\x9E" "Ano,\xE2\x80\x9C", options, czech, quote);
		CHECK(pieces.size() == 4 && pieces[0].text == "uvozovky" && pieces[1].text == "Ano" && pieces[2].punctuation && pieces[3].text == "konec uvozovek");
	}

	// The teacher's way through the reader: every word, the marks by name, each mark's clip made once.
	void TestTeacherDictation()
	{
		SRig rig;
		rig.English(true);
		rig.config.options = SDictationOptions();
		rig.config.options.repeats = 2;
		rig.config.options.wordPause = 1.0;
		IDictationReaderPtr reader = rig.Reader();
		CHECK(reader->Start("Yes, we stay. No, we go.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		CHECK((rig.log->Played() == TStrings{ "Yes", "comma", "we", "stay", "full stop", "Yes", "comma", "we", "stay", "full stop",
			"No", "comma", "we", "go", "full stop", "No", "comma", "we", "go", "full stop" }));
		std::lock_guard<std::mutex> lock(rig.log->mutex);
		size_t commas = 0;
		for (const std::string& text : rig.log->synthesized)
			commas += text.rfind("comma@", 0) == 0;
		CHECK(commas == 1 && rig.log->synthesized.size() == 8);   // Yes comma we stay "full stop" No we go
	}

	// The defaults, as in recorded dictations for learners: two or three words said once,
	// time to write them, the mark named after that time, then the next words.
	void TestDefaultDictation()
	{
		SRig rig;
		rig.English();
		rig.config.options = SDictationOptions();
		IDictationReaderPtr reader = rig.Reader();
		CHECK(reader->Start("When it rains, we always stay at home.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		CHECK((rig.log->Played() == TStrings{ "When it rains,", "comma", "we always stay", "at home.", "period" }));
		{
			std::lock_guard<std::mutex> lock(rig.log->mutex);
			CHECK(rig.log->synthesized.front() == "When it rains,@0.70/v1");
		}

		// the mark is named right after its words and the one pause to write follows it:
		// with real pauses the reader has said both and is still waiting for the writer
		rig.config.pauseScale = 1.0;      // words of 0.1 s: 0.1 * 4 + 1 = 1.4 s to write
		reader = rig.Reader();
		{
			std::lock_guard<std::mutex> lock(rig.log->mutex);
			rig.log->played.clear();
		}
		CHECK(reader->Start("When it rains, we stay.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return rig.log->Played().size() >= 2; }));
		std::this_thread::sleep_for(std::chrono::milliseconds(700));
		CHECK((rig.log->Played() == TStrings{ "When it rains,", "comma" }));
		CHECK(reader->GetStatus().state == EReaderState::Pausing);
		CHECK(WaitFor([&]() { return rig.log->Played().size() >= 3; }));
		CHECK(rig.log->Played()[2] == "we stay.");
		reader->Stop();
	}

	// The pause after a word is real time between the words.
	void TestWordPause()
	{
		SRig rig;
		rig.config.pauseScale = 1.0;
		rig.config.options.wordPause = 0.3;
		rig.config.options.repeats = 1;
		IDictationReaderPtr reader = rig.Reader();
		const auto start = TClock::now();
		CHECK(reader->Start("One two three", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return rig.log->Played().size() == 3; }));
		const double seconds = std::chrono::duration<double>(TClock::now() - start).count();
		CHECK(seconds >= 0.55 && seconds < 2.0);   // two pauses of 0.3 s before the third word
		reader->Stop();
		SReaderConfig bad = rig.config;
		bad.options.wordPause = 9.0;
		bool threw = false;
		try { reader->SetConfig(bad); } catch (const std::exception&) { threw = true; }
		CHECK(threw);
	}

	void TestPausesAndStop()
	{
		SRig rig;
		rig.config.pauseScale = 1.0;      // a part of 0.1 s: 0.1 * 4 + 1 = 1.4 s to write
		rig.config.options.repeats = 1;
		IDictationReaderPtr reader = rig.Reader();
		CHECK(reader->Start("One two three.", EReadMode::Dictation));
		CHECK(WaitFor([&]() { return reader->GetStatus().state == EReaderState::Pausing; }));
		std::this_thread::sleep_for(std::chrono::milliseconds(150));
		CHECK(reader->GetStatus().state == EReaderState::Pausing && !reader->GetStatus().finished);   // still writing time
		const auto before = TClock::now();
		reader->Stop();
		CHECK(TClock::now() - before < std::chrono::milliseconds(500));
		CHECK(reader->GetStatus().state == EReaderState::Idle && !reader->GetStatus().finished);

		// Stop while speaking; the queue fills only so far while the player is busy
		rig.player->playMs = 60000;
		CHECK(reader->Start("A b. C d. E f. G h. I j. K l. M n. O p. Q r. S t. U v. W x.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return reader->GetStatus().state == EReaderState::Speaking; }));
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
		{
			std::lock_guard<std::mutex> lock(rig.log->mutex);
			CHECK(rig.log->synthesized.size() >= 7 + 1 && rig.log->synthesized.size() <= 9 + 1);   // one playing + the queue + one waiting
		}
		reader->Stop();
		CHECK(reader->GetStatus().state == EReaderState::Idle && rig.player->stops >= 1);

		// Start while reading restarts from the beginning; a slow synthesizer shows Preparing
		rig.player->playMs = 0;
		rig.synthesizer->delayMs = 150;
		CHECK(reader->Start("Slow one. Slow two.", EReadMode::Listen));
		CHECK(reader->GetStatus().state == EReaderState::Preparing);
		CHECK(reader->Start("Again.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		CHECK(rig.log->Played().back() == "Again.");

		// destroyed while reading
		rig.player->playMs = 60000;
		CHECK(reader->Start("Never ends.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return reader->GetStatus().state == EReaderState::Speaking; }));
		reader.reset();
	}

	void TestFailures()
	{
		SRig rig;
		IDictationReaderPtr reader = rig.Reader();
		CHECK(reader->Start("Fine. BOOM here. Never said.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return !reader->GetStatus().error.empty(); }));
		CHECK(reader->GetStatus().state == EReaderState::Idle && !reader->GetStatus().finished);
		CHECK(reader->GetStatus().error.find("synthesis failed") != std::string::npos);

		// a new reading clears the error; a failing speaker
		rig.player->failPlay = true;
		CHECK(reader->Start("Hello.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return !reader->GetStatus().error.empty(); }));
		CHECK(reader->GetStatus().error.find("speaker") != std::string::npos);
		rig.player->failPlay = false;
		CHECK(reader->Start("Hello.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return reader->GetStatus().finished; }));
		CHECK(reader->GetStatus().error.empty());

		// no voice model
		rig.factory->synthesizer = nullptr;
		CHECK(reader->Start("Hello.", EReadMode::Listen));
		CHECK(WaitFor([&]() { return !reader->GetStatus().error.empty(); }));
		CHECK(reader->GetStatus().error.find("not installed") != std::string::npos);

		// invalid configurations
		auto throws = [](const std::function<void()>& call) { try { call(); } catch (const std::exception&) { return true; } return false; };
		SReaderConfig bad = rig.config;
		bad.options.repeats = 0;
		CHECK(throws([&]() { reader->SetConfig(bad); }));
		bad = rig.config;
		bad.options.dictationSpeed = 3.0;
		CHECK(throws([&]() { reader->SetConfig(bad); }));
		bad = rig.config;
		bad.language = nullptr;
		CHECK(throws([&]() { CreateDictationReader(rig.factory, rig.player, bad); }));
		CHECK(throws([&]() { CreateDictationReader(nullptr, rig.player, rig.config); }));
		EPause pause = EPause::Normal;
		CHECK(ParsePause("long", pause) && pause == EPause::Long && !ParsePause("x", pause) && std::string(ToString(EPause::Short)) == "short");
	}
}

int main()
{
	TestSplitParts();
	TestListen();
	TestDictation();
	TestDictationStartsAtOnce();
	TestPlanPart();
	TestTeacherDictation();
	TestDefaultDictation();
	TestWordPause();
	TestPausesAndStop();
	TestFailures();
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
