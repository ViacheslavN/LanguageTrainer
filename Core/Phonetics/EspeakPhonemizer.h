#pragma once

#include "Phonemizer.h"
#include "EspeakLibrary.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			struct SEspeakConfig
			{
				// Empty: next to the executable (where the build copies them):
				// espeak-ng.dll / libespeak-ng.so and the espeak-ng-data folder.
				std::string libraryPath;
				std::string dataDir;          // the folder that contains espeak-ng-data
			};

			// The espeak-ng version the scoring calibration was made with; another one may
			// transcribe some words differently (GetVersion() tells which is loaded).
			const char* const CalibratedEspeakVersion = "1.52.0";

			// IPhonemizer over espeak-ng, reproducing the calibrated text pipeline exactly
			// (the phonemizer package's espeak backend with strip, no stress, no punctuation,
			// phones separated by spaces, one call per whitespace-separated word):
			//   1. split the text on whitespace; each token is one word of the result,
			//   2. replace runs of the punctuation marks ;:,.!?¡¿—…"«»“”(){}[] with a space, strip,
			//   3. espeak-ng IPA with '_' between phones; clauses joined with a space,
			//   4. tidy separators, drop stress marks (ˈ ˌ ' -), '_' -> ' '; the words espeak
			//      makes of one token are concatenated ("42" -> "...ɾ it uː"),
			//   5. TokenizeIpa + NormalizePhones.
			class CEspeakPhonemizer final : public IPhonemizer
			{
			public:
				CEspeakPhonemizer(CEspeakLibraryPtr library, const std::string& voice);

				std::string GetVoice() const override { return m_voice; }
				std::string GetVersion() const override { return m_library->GetVersion(); }
				TWordPhonemes Phonemize(const std::string& text) override;

				// Steps 2-4 for one token: the IPA string the calibration tokenized.
				std::string PhonemizeToken(const std::string& token);

			private:
				CEspeakLibraryPtr m_library;
				std::string m_voice;
			};

			// Phonemizers over one process-wide espeak-ng. Throws CommonLib::CExcBase when the
			// library or its data cannot be loaded.
			IPhonemizerFactoryPtr CreateEspeakPhonemizerFactory(const SEspeakConfig& config = SEspeakConfig());

			// The folder of the running executable (UTF-8).
			std::string GetExecutableDirectory();
		}
	}
}
