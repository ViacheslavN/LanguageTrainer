#pragma once

#include "ScoringTypes.h"
#include "Core/Phonetics/PhoneInventory.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace scoring
		{
			struct SScoreOptions
			{
				// "Ceiling" mode (the default): the recognizer output for the TTS reference take.
				// Its own per-phone distance becomes the "flawless" anchor, so reading the phrase
				// as well as the TTS voice scores 100. Empty (no reference audio, or nothing
				// recognized in it): the calibrated phonemeGood ("global" mode).
				asr::TRecognizedPhones ceilingPhones;
			};

			// Expected phones vs heard phones -> score. Pure computation: no models, no I/O,
			// deterministic, thread-safe. The unit tests compare it with the reference numbers.
			class IPronunciationScorer
			{
			public:
				virtual ~IPronunciationScorer() = default;

				virtual const SScoringCalibration& GetCalibration() const = 0;

				// 'reference': one entry per whitespace token of the phrase (IPhonemizer output);
				// 'spoken': the recognizer's raw phones - the confidence gate and NormalizeRecognized
				// are applied here. Throws CommonLib::CExcBase when the reference has no phones.
				virtual SPronunciationResult Score(const phonetics::TWordPhonemes& reference,
					const asr::TRecognizedPhones& spoken, const SScoreOptions& options) const = 0;
			};

			typedef std::shared_ptr<const IPronunciationScorer> IPronunciationScorerPtr;

			// Fills SWordScore::startSeconds / endSeconds from the words' frames: the stretch of
			// the take to play to hear each word as it was said. A recognizer frame marks about
			// the middle of a sound, so the stretch reaches halfway to the neighbouring words,
			// but only a little beyond the word's own sounds. Needs result.audioSeconds.
			void LocateWords(SPronunciationResult& result, double frameSeconds);

			class IPronunciationScorerFactory
			{
			public:
				virtual ~IPronunciationScorerFactory() = default;

				// Reads a calibration JSON (UTF-8 path); missing keys keep the SScoringCalibration
				// defaults, "_"-prefixed keys are ignored. Throws CommonLib::CExcBase.
				virtual SScoringCalibration LoadCalibration(const std::string& path) = 0;

				virtual IPronunciationScorerPtr CreateScorer(const SScoringCalibration& calibration,
					phonetics::IPhoneInventoryPtr inventory) = 0;
			};

			typedef std::shared_ptr<IPronunciationScorerFactory> IPronunciationScorerFactoryPtr;

			// The phoneme scorer: feature-weighted alignment, two axes (phone quality and
			// recall), over-production penalty, 0..5 buckets.
			IPronunciationScorerFactoryPtr CreatePronunciationScorerFactory();

			// The calibration JSON as text ('origin' names it in errors). Throws CommonLib::CExcBase.
			SScoringCalibration ParseCalibration(const std::string& json, const std::string& origin);
		}
	}
}
