#pragma once

#include "MisakiG2P.h"

#include "Core/Phonetics/EspeakPhonemizer.h"

#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace english
			{
				// One piece Kokoro reads in one pass (at most 510 phonemes).
				struct SKokoroChunk
				{
					std::string graphemes;   // the text of the piece (UTF-8)
					std::string phonemes;    // Kokoro's phoneme alphabet (UTF-8)
					size_t phonemeCount = 0; // code points: picks the voice style row
				};

				// Text -> Kokoro phoneme chunks for English, as the reference does it:
				// TTSManager.synthesize (whitespace collapsed), KPipeline (lines, misaki G2P with
				// the espeak fallback and unk '', "ɾ" -> "T", chunks of at most 510 phonemes cut at
				// sentence, then clause, then comma punctuation).
				class CKokoroEnglishFrontEnd
				{
				public:
					// misakiDataDir: us_/gb_ gold and silver JSON (empty: <exe dir>/misaki-data).
					// espeak: the fallback for words outside the dictionaries. Throws CommonLib::CExcBase.
					CKokoroEnglishFrontEnd(bool british, const std::string& misakiDataDir, const phonetics::SEspeakConfig& espeak);

					bool IsBritish() const { return m_british; }

					std::vector<SKokoroChunk> Phonemize(const std::string& utf8Text) const;

					// misaki's G2P output for one line (the parity test compares it).
					std::string G2P(const std::string& utf8Line) const;

				private:
					bool m_british;
					std::unique_ptr<CMisakiG2P> m_g2p;
				};

				// "<exe dir>/misaki-data"
				std::string DefaultMisakiDataDir();
			}
		}
	}
}
