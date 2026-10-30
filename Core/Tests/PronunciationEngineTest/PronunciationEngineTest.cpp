// Tests the pronunciation engine's own logic with a fake recognizer and phonemizer (no
// models): wiring to the scorer, ceiling vs global anchor, the ceiling cache, conversion
// of the TTS take to 16 kHz mono, cancellation, errors, the none engine, calibration
// lookup and concurrent calls. The scoring numbers themselves are ScoringParityTest's job,
// the real models PipelineCheck's.

#include "Core/Phonetics/PhoneInventory.h"
#include "Core/Scoring/PronunciationEngine.h"

#include "CommonLib/CommonLib.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

using namespace LanguageTrainer::core;

namespace
{
	int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	// Recognizes "phones" from the input: the first sample selects one of a few phone lists.
	class CFakeRecognizer : public asr::IPhonemeRecognizer
	{
	public:
		std::atomic<int> calls{ 0 };
		std::atomic<size_t> lastCount{ 0 };
		std::atomic<int> active{ 0 };
		std::atomic<bool> overlapped{ false };
		common::CCancelFlag* cancelDuring = nullptr;   // set on the next call

		std::string GetModelName() const override { return "fake"; }
		void WarmUp() override {}

		asr::SRecognitionResult Recognize(const float* samples, size_t count, const common::ICancelToken* cancel) override
		{
			if (active.fetch_add(1) != 0)
				overlapped = true;
			++calls;
			lastCount = count;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
			if (cancelDuring != nullptr)
				cancelDuring->Cancel();
			asr::SRecognitionResult result;
			if (!common::IsCancelled(cancel) && count > 0)
			{
				static const std::vector<std::vector<std::string>> lists = {
					{ "h", "ə", "l", "oʊ" },             // 0: "hello" read well
					{ "h", "ɛ", "l", "oʊ" },             // 1: close
					{ "b", "a", "d" },                   // 2: wrong
					{ "h", "ə", "l", "oʊ", "ʊ" },        // 3: the TTS voice's own read
				};
				const size_t which = size_t(std::lround(samples[0] * 10.0f)) % lists.size();
				for (const std::string& ipa : lists[which])
				{
					asr::SRecognizedPhone phone;
					phone.ipa = ipa;
					phone.confidence = 0.9f;
					result.phones.push_back(phone);
				}
			}
			--active;
			return result;
		}
	};

	class CFakeRecognizerFactory : public asr::IPhonemeRecognizerFactory
	{
	public:
		std::shared_ptr<CFakeRecognizer> recognizer = std::make_shared<CFakeRecognizer>();
		std::vector<asr::EExecutionProvider> GetAvailableProviders() const override { return { asr::EExecutionProvider::Cpu }; }
		asr::IPhonemeRecognizerPtr CreateRecognizer(const asr::SRecognizerConfig& config) override
		{
			CHECK(config.minConfidence == 0.0f);   // the engine leaves the gate to the scorer
			return recognizer;
		}
	};

	// "hello" -> h ə l o; "." -> no phones; anything else -> one word "x".
	class CFakePhonemizer : public phonetics::IPhonemizer
	{
	public:
		std::string GetVoice() const override { return "en-us"; }
		std::string GetVersion() const override { return "fake"; }
		phonetics::TWordPhonemes Phonemize(const std::string& text) override
		{
			phonetics::TWordPhonemes words(1);
			words[0].word = text;
			if (text == "hello")
				words[0].phones = { "h", "ə", "l", "o" };
			else if (text != ".")
				words[0].phones = { "ɛ", "k", "s" };
			return words;
		}
	};

	class CFakePhonemizerFactory : public phonetics::IPhonemizerFactory
	{
	public:
		phonetics::IPhonemizerPtr CreatePhonemizer(const std::string& voice) override
		{
			CHECK(voice == "en-us");
			return std::make_shared<CFakePhonemizer>();
		}
	};

	audio::SUtterancePtr Take(float selector, size_t samples = 16000)
	{
		auto utterance = std::make_shared<audio::SUtterance>();
		utterance->samples.assign(samples, 0.0f);
		utterance->samples[0] = selector;
		return utterance;
	}

	audio::SAudioClipPtr Clip(float selector, uint32_t rate = 24000, uint16_t channels = 1, size_t frames = 24000)
	{
		std::vector<float> samples(frames * channels, 0.0f);
		for (uint16_t c = 0; c < channels; ++c)
			samples[c] = selector;
		// a constant tail so soxr's output starts with the selector value (its filter is
		// symmetric around the impulse; the fake only reads sample 0, so give it a plateau)
		for (size_t f = 0; f < 2000 && f < frames; ++f)
			for (uint16_t c = 0; c < channels; ++c)
				samples[f * channels + c] = selector;
		return std::make_shared<audio::SAudioClip>(samples, audio::SAudioFormat(rate, channels));
	}

	struct SFixture
	{
		std::shared_ptr<CFakeRecognizerFactory> recognizers = std::make_shared<CFakeRecognizerFactory>();
		scoring::SPronunciationEngineConfig config;
		common::SLanguageProfilePtr english;

		SFixture()
		{
			config.recognizerFactory = recognizers;
			config.phonemizerFactory = std::make_shared<CFakePhonemizerFactory>();
			auto language = std::make_shared<common::SLanguageProfile>();
			language->id = "en-american";
			language->languageCode = "en";
			language->espeakVoice = "en-us";
			language->calibrationFile = "calibration_en.json";
			english = language;
		}

		scoring::IPronunciationEnginePtr Engine(scoring::EGoodMode mode = scoring::EGoodMode::Ceiling)
		{
			config.goodMode = mode;
			scoring::IPronunciationEnginePtr engine = scoring::CreatePronunciationEngineFactory(config)->CreateEngine(scoring::EEngineType::Phoneme, english);
			engine->Load(nullptr, nullptr);
			return engine;
		}
	};

	class CProgress : public common::IProgressListener
	{
	public:
		std::vector<std::string> stages;
		void OnProgress(const std::string& stage, uint64_t, uint64_t) override { stages.push_back(stage); }
	};

	void TestWiringAndAnchors()
	{
		SFixture f;
		scoring::IPronunciationEnginePtr engine = f.Engine();
		CHECK(engine->IsLoaded());
		CHECK(engine->GetCalibration().phonemeGood == scoring::EnglishCalibration().phonemeGood);

		// The engine's result is the scorer's result for the same phones (global: no TTS take).
		scoring::SAnalysisRequest request;
		request.utterance = Take(0.1f);   // "h ɛ l oʊ"
		request.referenceText = "hello";
		const scoring::SPronunciationResult global = engine->Analyze(request, nullptr);
		phonetics::TWordPhonemes words = CFakePhonemizer().Phonemize("hello");
		asr::TRecognizedPhones heard = f.recognizers->recognizer->Recognize(request.utterance->samples.data(), 16000, nullptr).phones;
		const scoring::SPronunciationResult direct = scoring::CreatePronunciationScorerFactory()->CreateScorer(
			scoring::EnglishCalibration(), phonetics::CreatePanphonInventory())->Score(words, heard, scoring::SScoreOptions());
		CHECK(global.scored && global.score == direct.score && global.heardPhones == direct.heardPhones);
		CHECK(!global.ceilingAnchor && global.goodAnchor == scoring::EnglishCalibration().phonemeGood);
		CHECK(global.audioSeconds == 1.0 && global.analyzeSeconds >= global.recognizeSeconds);

		// Ceiling: the TTS take's own distance becomes the anchor.
		request.referenceAudio = Clip(0.3f);   // the TTS voice reads "h ə l oʊ ʊ"
		const int before = f.recognizers->recognizer->calls;
		const scoring::SPronunciationResult ceiling = engine->Analyze(request, nullptr);
		CHECK(f.recognizers->recognizer->calls == before + 2);
		CHECK(ceiling.ceilingAnchor && ceiling.goodAnchor != global.goodAnchor);
		CHECK(f.recognizers->recognizer->lastCount == 16000);   // 24 kHz, 1 s -> 16000 samples

		// The same take again: recognized from the cache (only the user's take is recognized).
		const scoring::SPronunciationResult again = engine->Analyze(request, nullptr);
		CHECK(f.recognizers->recognizer->calls == before + 3);
		CHECK(again.score == ceiling.score && again.goodAnchor == ceiling.goodAnchor);

		// Global mode ignores the TTS take.
		SFixture g;
		scoring::IPronunciationEnginePtr globalEngine = g.Engine(scoring::EGoodMode::Global);
		const scoring::SPronunciationResult ignored = globalEngine->Analyze(request, nullptr);
		CHECK(g.recognizers->recognizer->calls == 1 && !ignored.ceilingAnchor && ignored.score == global.score);

		// A TTS take with nothing recognized falls back to the calibrated anchor.
		request.referenceAudio = std::make_shared<audio::SAudioClip>(std::vector<float>(), audio::SAudioFormat(24000, 1));
		CHECK(!engine->Analyze(request, nullptr).ceilingAnchor);
	}

	void TestCeilingCache()
	{
		SFixture f;
		f.config.ceilingCacheSize = 3;
		scoring::IPronunciationEnginePtr engine = f.Engine();
		scoring::SAnalysisRequest request;
		request.utterance = Take(0.0f);
		request.referenceText = "hello";
		auto& recognizer = *f.recognizers->recognizer;
		// three different takes fill the cache; the first is still there
		for (int i = 0; i < 3; ++i)
		{
			request.referenceAudio = Clip(0.3f, 24000, 1, 24000 + size_t(i));
			engine->Analyze(request, nullptr);
		}
		int calls = recognizer.calls;
		request.referenceAudio = Clip(0.3f, 24000, 1, 24000);
		engine->Analyze(request, nullptr);
		CHECK(recognizer.calls == calls + 1);   // cached
		// a fourth one clears the cache: the first is recognized again
		request.referenceAudio = Clip(0.3f, 24000, 1, 30000);
		engine->Analyze(request, nullptr);
		calls = recognizer.calls;
		request.referenceAudio = Clip(0.3f, 24000, 1, 24000);
		engine->Analyze(request, nullptr);
		CHECK(recognizer.calls == calls + 2);
	}

	void TestConversion()
	{
		SFixture f;
		scoring::IPronunciationEnginePtr engine = f.Engine();
		scoring::SAnalysisRequest request;
		request.referenceText = "hello";
		// a 48 kHz stereo take of 0.5 s: mono, 16 kHz, ceil(24000 * 1/3) = 8000 samples
		auto utterance = std::make_shared<audio::SUtterance>();
		utterance->format = audio::SAudioFormat(48000, 2);
		utterance->samples.assign(48000, 0.0f);
		for (size_t i = 0; i < 4000; ++i)
			utterance->samples[i] = 0.2f;   // both channels: the "wrong" take
		request.utterance = utterance;
		const scoring::SPronunciationResult result = engine->Analyze(request, nullptr);
		CHECK(f.recognizers->recognizer->lastCount == 8000);
		CHECK(result.audioSeconds == 0.5);
		// a 22050 Hz TTS take of 22051 frames (recognized after the user's take):
		// ceil(22051 * 16000 / 22050) = ceil(16000.73) = 16001 samples, as librosa fixes the length
		request.referenceAudio = Clip(0.3f, 22050, 1, 22051);
		engine->Analyze(request, nullptr);
		CHECK(f.recognizers->recognizer->lastCount == 16001);
	}

	void TestErrorsAndCancel()
	{
		SFixture f;
		scoring::IPronunciationEnginePtr engine = scoring::CreatePronunciationEngineFactory(f.config)->CreateEngine(scoring::EEngineType::Phoneme, f.english);
		scoring::SAnalysisRequest request;
		request.utterance = Take(0.0f);
		request.referenceText = "hello";
		bool threw = false;
		try { engine->Analyze(request, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);   // not loaded

		// Load: progress stages, and a cancelled load leaves it unloaded
		common::CCancelFlag cancel;
		cancel.Cancel();
		engine->Load(nullptr, &cancel);
		CHECK(!engine->IsLoaded());
		CProgress progress;
		engine->Load(&progress, nullptr);
		CHECK(engine->IsLoaded() && progress.stages.size() == 5 && progress.stages.back() == "Ready");

		threw = false;
		request.referenceText = ".";
		try { engine->Analyze(request, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);   // no phonemes

		threw = false;
		request.referenceText = "hello";
		request.utterance.reset();
		try { engine->Analyze(request, nullptr); } catch (const std::exception&) { threw = true; }
		CHECK(threw);   // no take

		// cancelled before, and while the recognizer runs
		request.utterance = Take(0.0f);
		CHECK(!engine->Analyze(request, &cancel).scored);
		common::CCancelFlag during;
		f.recognizers->recognizer->cancelDuring = &during;
		CHECK(!engine->Analyze(request, &during).scored);
		f.recognizers->recognizer->cancelDuring = nullptr;

		// an empty take scores as "nothing heard" without calling the recognizer
		const int calls = f.recognizers->recognizer->calls;
		request.utterance = std::make_shared<audio::SUtterance>();
		const scoring::SPronunciationResult silent = engine->Analyze(request, nullptr);
		CHECK(silent.scored && silent.heardPhones.empty() && !silent.passed && f.recognizers->recognizer->calls == calls);
	}

	void TestFactoryAndNone()
	{
		SFixture f;
		scoring::IPronunciationEngineFactoryPtr factory = scoring::CreatePronunciationEngineFactory(f.config);
		CHECK(factory->GetEngines(*f.english).size() == 2);
		bool threw = false;
		try { factory->CreateEngine(scoring::EEngineType::Acoustic, f.english); } catch (const std::exception&) { threw = true; }
		CHECK(threw);

		scoring::IPronunciationEnginePtr none = factory->CreateEngine(scoring::EEngineType::None, f.english);
		CHECK(none->IsLoaded() && none->GetType() == scoring::EEngineType::None);
		scoring::SAnalysisRequest request;
		request.utterance = Take(0.0f);
		const scoring::SPronunciationResult result = none->Analyze(request, nullptr);
		CHECK(!result.scored && result.passed && result.audioSeconds == 1.0 && !result.feedback.empty());

		// Without a recognizer only the none engine is offered.
		scoring::SPronunciationEngineConfig empty;
		CHECK(scoring::CreatePronunciationEngineFactory(empty)->GetEngines(*f.english).size() == 1);
		threw = false;
		try { scoring::CreatePronunciationEngineFactory(empty)->CreateEngine(scoring::EEngineType::Phoneme, f.english); }
		catch (const std::exception&) { threw = true; }
		CHECK(threw);
	}

	void TestCalibration(const std::filesystem::path& folder)
	{
		common::SLanguageProfile english;
		english.languageCode = "en";
		english.calibrationFile = "calibration_en.json";
		bool fallback = true;
		CHECK(scoring::ResolveCalibration(english, "", &fallback).phonemeGood == 0.065705 && !fallback);

		// a file in the folder wins
		std::filesystem::create_directories(folder);
		{
			std::ofstream file(folder / "calibration_xx.json");
			file << "{ \"phoneme_good\": 0.05, \"buckets\": { \"cutpoints\": [10, 20, 30, 40, 50] } }";
		}
		common::SLanguageProfile other;
		other.languageCode = "xx";
		other.calibrationFile = "calibration_xx.json";
		scoring::SScoringCalibration loaded = scoring::ResolveCalibration(other, folder.u8string(), &fallback);
		CHECK(!fallback && loaded.phonemeGood == 0.05 && loaded.bucketCutpoints.size() == 5 && loaded.language == "xx");

		// missing: English numbers, the language's own code
		other.calibrationFile = "calibration_missing.json";
		loaded = scoring::ResolveCalibration(other, folder.u8string(), &fallback);
		CHECK(fallback && loaded.phonemeGood == 0.065705 && loaded.language == "xx");
	}

	void TestConcurrency()
	{
		SFixture f;
		scoring::IPronunciationEnginePtr engine = f.Engine();
		std::vector<std::thread> threads;
		std::atomic<int> scored{ 0 };
		for (int t = 0; t < 4; ++t)
		{
			threads.emplace_back([&, t]()
			{
				for (int i = 0; i < 10; ++i)
				{
					scoring::SAnalysisRequest request;
					request.utterance = Take(0.1f * float((t + i) % 3));
					request.referenceText = "hello";
					request.referenceAudio = Clip(0.3f, 24000, 1, 24000 + size_t(i % 2));
					if (engine->Analyze(request, nullptr).scored)
						++scored;
				}
			});
		}
		for (std::thread& thread : threads)
			thread.join();
		CHECK(scored == 40);
		CHECK(!f.recognizers->recognizer->overlapped);   // the recognizer never ran twice at once
	}
}

int main(int argc, char* argv[])
{
	try
	{
		const std::filesystem::path temp = std::filesystem::temp_directory_path() / "pronunciation-engine-test";
		TestWiringAndAnchors();
		TestCeilingCache();
		TestConversion();
		TestErrorsAndCancel();
		TestFactoryAndNone();
		TestCalibration(temp);
		TestConcurrency();
		std::error_code ec;
		std::filesystem::remove_all(temp, ec);
	}
	catch (const std::exception& exc)
	{
		std::printf("error: %s\n", exc.what());
		return 2;
	}
	(void)argc;
	(void)argv;
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
