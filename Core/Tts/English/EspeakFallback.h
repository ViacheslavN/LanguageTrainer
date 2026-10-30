#pragma once

#include "MisakiG2P.h"

#include "Core/Phonetics/EspeakLibrary.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace english
			{
				// misaki's EspeakFallback for words outside the dictionaries: espeak-ng (en-us / en-gb)
				// through the phonemizer package's backend settings (punctuation preserved, stress
				// kept, ties) mapped onto Kokoro's phonemes (E2M). Rating 2.
				class CEspeakFallback
				{
				public:
					CEspeakFallback(phonetics::CEspeakLibraryPtr espeak, bool british);

					TPhonemes operator()(const SMToken& token) const;

					// phonemizer EspeakBackend(preserve_punctuation=True, with_stress=True, tie='^')
					// .phonemize([text])[0] - exposed for tests.
					// .phonemize([text]): nothing when that list is empty.
					std::optional<TText> Phonemize(const TText& text) const;

				private:
					phonetics::CEspeakLibraryPtr m_espeak;
					bool m_british;
					std::string m_voice;
				};
			}
		}
	}
}
