// The words' places in a take: no models, the recognizer's output is written by hand.

#include "Core/Scoring/PronunciationScorer.h"

#include <cmath>
#include <cstdio>

using namespace LanguageTrainer::core;

namespace
{
	int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	asr::SRecognizedPhone Phone(const char* ipa, uint32_t first, uint32_t last, float confidence = 0.9f)
	{
		asr::SRecognizedPhone phone;
		phone.ipa = ipa;
		phone.firstFrame = first;
		phone.lastFrame = last;
		phone.confidence = confidence;
		return phone;
	}

	bool Near(double a, double b)
	{
		return std::abs(a - b) < 1e-9;
	}

	void TestFrames()
	{
		const scoring::IPronunciationScorerPtr scorer = scoring::CreatePronunciationScorerFactory()->CreateScorer(
			scoring::SScoringCalibration(), phonetics::CreatePanphonInventory());

		// "I think so": every phone heard, "think" with s for th
		const phonetics::TWordPhonemes reference = {
			{ "I", { "a\xC9\xAA" }, "" },
			{ "think", { "\xCE\xB8", "\xC9\xAA", "\xC5\x8B", "k" }, "" },
			{ "so", { "s", "o\xCA\x8A" }, "" },
		};
		asr::TRecognizedPhones heard = {
			Phone("a\xC9\xAA", 10, 12),
			Phone("s", 30, 31), Phone("\xC9\xAA", 34, 35), Phone("\xC5\x8B", 38, 39), Phone("k", 42, 43),
			Phone("s", 60, 61), Phone("o\xCA\x8A", 65, 70),
		};
		scoring::SPronunciationResult result = scorer->Score(reference, heard, scoring::SScoreOptions());
		CHECK(result.words.size() == 3);
		CHECK(result.words[0].firstFrame == 10 && result.words[0].lastFrame == 12);
		CHECK(result.words[1].firstFrame == 30 && result.words[1].lastFrame == 43);
		CHECK(result.words[2].firstFrame == 60 && result.words[2].lastFrame == 70);
		CHECK(result.words[0].startSeconds == -1.0);   // the scorer gives frames; the seconds come from LocateWords

		// the stretches: halfway to the neighbours, a little beyond at the ends of the take
		result.audioSeconds = 1.5;
		scoring::LocateWords(result, 0.02);
		CHECK(Near(result.words[0].startSeconds, 0.0) && Near(result.words[0].endSeconds, (0.26 + 0.60) / 2.0));
		CHECK(Near(result.words[1].startSeconds, 0.43) && Near(result.words[1].endSeconds, (0.88 + 1.20) / 2.0));
		CHECK(Near(result.words[2].startSeconds, 1.04) && Near(result.words[2].endSeconds, 1.5));   // 1.42 + 0.35, cut at the end of the take
		// far apart: no more than a quarter of a second before, a third after
		result.words[2].firstFrame = 200;
		result.words[2].lastFrame = 210;
		result.audioSeconds = 10.0;
		scoring::LocateWords(result, 0.02);
		CHECK(Near(result.words[1].endSeconds, 0.88 + 0.35) && Near(result.words[2].startSeconds, 4.0 - 0.25) && Near(result.words[2].endSeconds, 4.22 + 0.35));

		// a word that was not said has no place; the others keep theirs
		heard = { Phone("a\xC9\xAA", 10, 12), Phone("s", 60, 61), Phone("o\xCA\x8A", 65, 70) };
		result = scorer->Score(reference, heard, scoring::SScoreOptions());
		result.audioSeconds = 1.5;
		scoring::LocateWords(result, 0.02);
		size_t located = 0;
		for (const scoring::SWordScore& word : result.words)
		{
			if (word.heard.empty())
				CHECK(word.firstFrame == -1 && word.startSeconds == -1.0 && word.endSeconds == -1.0);
			else
			{
				CHECK(word.startSeconds >= 0.0 && word.endSeconds > word.startSeconds);
				++located;
			}
		}
		CHECK(located >= 2);

		// nothing heard at all
		result = scorer->Score(reference, {}, scoring::SScoreOptions());
		scoring::LocateWords(result, 0.02);
		for (const scoring::SWordScore& word : result.words)
			CHECK(word.firstFrame == -1 && word.startSeconds == -1.0);
	}
}

int main()
{
	TestFrames();
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
