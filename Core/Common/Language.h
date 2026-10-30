#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace common
		{
			// One proficiency level of the phrase generator (reference: phrase_gen["levels"], 0..5,
			// roughly pre-A1..C1). Guides the LLM and validates what it returns.
			struct SProficiencyLevel
			{
				std::string name;            // "A1", "B2", ...
				std::string vocabularyHint;  // instruction for the LLM
				std::string grammarHint;
				uint32_t minWords = 0;
				uint32_t maxWords = 0;
				double minZipf = 0.0;        // rarest word allowed (wordfreq Zipf scale)
			};

			// A practice language and accent: everything the modules need to agree on.
			// The language is data, not code: adding one is a new profile plus a scoring
			// calibration, never an "if (language == ...)" (reference LANGUAGE_PROFILES).
			struct SLanguageProfile
			{
				std::string id;                   // "en-american", "en-british", "es-castilian"
				std::string languageCode;         // ISO 639-1: "en", "es"
				std::string displayName;          // "English (American)"
				std::string espeakVoice;          // reference phonemes: "en-us", "en-gb", "es"
				std::string ttsVoice;             // synthesizer voice id: "af_heart"
				std::string ttsBackend;           // "kokoro", "supertonic"
				std::string translationCode;      // NLLB / FLORES-200: "eng_Latn"
				std::string calibrationFile;      // scoring calibration: "en_model_calibration.json"
				bool calibrated = false;          // false: scores are experimental
				std::vector<SProficiencyLevel> levels;

				// Phrase generation prompts (system, "full" and "fragment" asks).
				std::string phraseSystemPrompt;
				std::string phraseFullPrompt;
				std::string phraseFragmentPrompt;
				std::vector<std::string> stopwords;
			};

			typedef std::shared_ptr<const SLanguageProfile> SLanguageProfilePtr;

			// All languages the build knows (loaded from data files shipped with the app).
			class ILanguageRegistry
			{
			public:
				virtual ~ILanguageRegistry() = default;

				virtual std::vector<SLanguageProfilePtr> GetLanguages() const = 0;
				virtual SLanguageProfilePtr FindLanguage(const std::string& id) const = 0;
				virtual SLanguageProfilePtr GetDefaultLanguage() const = 0;
			};

			typedef std::shared_ptr<ILanguageRegistry> ILanguageRegistryPtr;
		}
	}
}
