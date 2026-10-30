#pragma once

#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			// The expected pronunciation of one word of the phrase.
			struct SWordPhonemes
			{
				std::string word;                 // as written in the phrase
				std::vector<std::string> phones;  // IPA tokens, normalized like the recognizer's
				std::string ipa;                  // espeak's transcription before tokenizing (diagnostics)
			};

			typedef std::vector<SWordPhonemes> TWordPhonemes;

			// Text -> reference phones (espeak-ng). This is the "correct answer" the score is
			// measured against, so the espeak-ng build is pinned: another version transcribes
			// differently and silently moves every score (the reference pins espeakng-loader 0.2.x).
			// Thread-safe implementations may serialize internally (espeak-ng has global state).
			class IPhonemizer
			{
			public:
				virtual ~IPhonemizer() = default;

				virtual std::string GetVoice() const = 0;     // "en-us"
				virtual std::string GetVersion() const = 0;   // espeak-ng version, logged with scores

				// Word by word, punctuation dropped. Throws CommonLib::CExcBase.
				virtual TWordPhonemes Phonemize(const std::string& text) = 0;
			};

			typedef std::shared_ptr<IPhonemizer> IPhonemizerPtr;

			class IPhonemizerFactory
			{
			public:
				virtual ~IPhonemizerFactory() = default;

				// 'espeakVoice' from SLanguageProfile::espeakVoice. Throws if the voice is unknown.
				virtual IPhonemizerPtr CreatePhonemizer(const std::string& espeakVoice) = 0;
			};

			typedef std::shared_ptr<IPhonemizerFactory> IPhonemizerFactoryPtr;
		}
	}
}
