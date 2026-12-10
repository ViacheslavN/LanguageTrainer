#pragma once

#include "Core/Asr/PhonemeRecognizer.h"
#include "Core/Phonetics/Phonemizer.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace scoring
		{
			// Scoring constants of one language, from <lang> calibration JSON (Core/Scoring/
			// calibration_en.json). The member defaults are the values used when a key is
			// missing from the file; EnglishCalibration() has the fitted English values.
			// Fitted against a pinned espeak-ng and recognizer: change them together.
			// Doubles throughout, like the reference, so the scores match to the last bit.
			struct SScoringCalibration
			{
				std::string language;                   // "en"

				double phonemeGood = 0.0;               // per-phone distance scored 100 ("global" mode)
				double badShrinkPhones = 12;            // short-phrase widening of the bad anchor; 0 = off
				double badCeiling = 0.40;               // conservative "completely wrong" anchor
				double badMinSpan = 0.10;               // keeps bad strictly above good (not in the file)
				double badBaselineDefault = 0.5;        // bad anchor when a sequence is empty (not in the file)

				double insertionCapPerPhone = 0.25;     // insertion cost capped per reference phone; 0 = off
				double insertionConfidenceMin = 0.0;    // drop recognizer phones below this; 0 = keep all
				std::string insertionConfidenceAggregation = "max";   // how a phone's frame posteriors pool;
				                                        // the recognizer pools with max (SRecognizedPhone)
				double recallMaxDistance = 0.13;        // a phone closer than this counts as recalled / correct

				double weightPhoneme = 0.7;             // score = wP * phoneme score + wW * recall * 100
				double weightWord = 0.3;
				double wordGoodFraction = 0.33;         // word level by its place in the [good, bad] window
				double wordBadFraction = 0.66;
				double overproductionTolerance = 0.5;   // extra spoken phones tolerated, share of reference
				double overproductionStrength = 1.0;    // 0 = no penalty

				// Score -> grade: bucket = number of cutpoints the score reaches. Empty: no grades,
				// 'passed' is score >= scoreThreshold.
				std::vector<double> bucketCutpoints;
				std::map<int32_t, std::pair<double, double>> bucketPercent;   // bucket -> shown percent band
				int32_t passBucket = 4;
				double scoreThreshold = 70.0;           // pass mark without buckets (a host setting)
			};

			// The calibration fitted for English (en-us espeak reference, wav2vec2-xlsr-53-espeak-cv-ft).
			SScoringCalibration EnglishCalibration();

			enum class EWordLevel
			{
				Good,   // close to a native read
				Ok,     // acceptable
				Bad     // listed in "you need to better pronounce"
			};

			const char* WordLevelName(EWordLevel level);   // "good" / "ok" / "bad"

			// One step of the alignment between expected and heard phones.
			struct SPhoneAlignment
			{
				std::string reference;   // empty: the speaker inserted a phone
				std::string spoken;      // empty: the speaker dropped the phone
				double cost = 0.0;       // substitution cost, 1 for an insertion or a deletion
				int32_t wordIndex = -1;  // index into SPronunciationResult::words, -1 for insertions
			};

			struct SWordScore
			{
				std::string word;                   // as written in the phrase
				EWordLevel level = EWordLevel::Good;
				double distance = 0.0;              // mean per-phone distance (a dropped phone counts 1)
				uint32_t recalled = 0;              // phones heard closer than recallMaxDistance
				std::vector<std::string> expected;
				std::vector<std::string> heard;

				// Where the word is in the take: the recognizer frames of the first and the last
				// of its heard phones (-1: none of its phones was heard, or the frames are not
				// known), and by IPronunciationEngine the stretch to play to hear the word as it
				// was said - widened to the neighbouring words, since a frame marks the middle of
				// a sound, not its edges (-1: unknown).
				int32_t firstFrame = -1;
				int32_t lastFrame = -1;
				double startSeconds = -1.0;
				double endSeconds = -1.0;
			};

			// A phone the speaker should practise (the "work on" badges).
			struct SWeakPhone
			{
				std::string phone;
				double severity = 0.0;      // summed over occurrences, 1 per dropped phone (rounded to 4 places)
				uint32_t occurrences = 0;
				std::string exampleWord;    // "θ" -> "think"; may be empty
			};

			// One recognized phone on the "Heard" line.
			struct SRecognizedUnit
			{
				std::string phone;
				bool correct = false;       // matched a reference phone closer than recallMaxDistance
			};

			struct SPronunciationResult
			{
				bool scored = true;           // false: the "none" engine, or nothing usable to score

				double score = 0.0;           // 0..100, one decimal
				double phonemeScore = 0.0;    // the phone-quality axis, 0..100
				double recall = 0.0;          // share of reference phones recalled, 0..1
				double perPhoneDistance = 0.0;
				double badBaseline = 0.0;     // the "completely wrong" anchor of this attempt
				double goodAnchor = 0.0;      // the "flawless" anchor (ceiling or calibrated)
				bool ceilingAnchor = false;   // goodAnchor is the reference (TTS) take's own distance
				double overproduction = 0.0;  // penalty share 0..1

				int32_t bucket = -1;          // grade 0..5, -1 without buckets
				double displayPercent = 0.0;  // the bucket's band midpoint (the score without buckets)
				std::string gradeLabel;       // "4+", "3", "2-"; empty without buckets
				double gradeValue = -1.0;     // the same on a continuous axis: 4.33, 3, 1.67
				bool passed = false;

				std::vector<SWordScore> words;
				std::vector<std::string> wordsWithErrors;   // words at level Bad, in order
				std::vector<SWeakPhone> weakPhones;         // worst first, at most three
				std::vector<SPhoneAlignment> alignment;
				std::vector<SRecognizedUnit> recognizedUnits;
				std::vector<std::string> expectedPhones;
				std::vector<std::string> heardPhones;       // after the confidence gate and normalization
				std::string feedback;                       // "Score: 87/100 (passed)\n..."

				// Filled by IPronunciationEngine (diagnostics).
				double audioSeconds = 0.0;                  // of the take
				double recognizeSeconds = 0.0;              // recognizer time for the take
				double analyzeSeconds = 0.0;                // the whole Analyze() call
			};

			typedef std::shared_ptr<const SPronunciationResult> SPronunciationResultPtr;
		}
	}
}
