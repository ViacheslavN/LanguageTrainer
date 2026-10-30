#pragma once

#include "EnglishText.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace english
			{
				// A C++ port of misaki 0.7 English G2P (misaki/en.py, Apache-2.0, hexgrad), the text
				// front end Kokoro was trained with: text -> Kokoro's phoneme alphabet
				// ("hˈɛlO wˈɜɹld"). Ported function by function; the differences from the Python
				// package are the tokenizer's tags (ShapeTags instead of spaCy's tagger, so
				// heteronyms take the dictionary default) and nothing else - KokoroG2PParityTest
				// compares the two on a sentence corpus.

				struct SMToken
				{
					TText text;
					std::string tag;
					TText whitespace;                  // "" or " "
					bool isHead = true;
					std::optional<TText> alias;
					std::optional<TText> phonemes;
					std::optional<double> stress;
					std::optional<TText> currency;
					TText numFlags;
					bool prespace = false;
					std::optional<int> rating;
				};

				typedef std::pair<std::optional<TText>, std::optional<int>> TPhonemes;   // (phonemes, rating)

				struct STokenContext
				{
					std::optional<bool> futureVowel;
					bool futureTo = false;
				};

				// Pronunciation dictionaries: misaki's us/gb gold and silver JSON files.
				class CMisakiLexicon
				{
				public:
					// dataDir holds us_gold.json, us_silver.json (gb_* for British). Throws CommonLib::CExcBase.
					CMisakiLexicon(const std::string& dataDir, bool british);

					TPhonemes operator()(const SMToken& token, const STokenContext& ctx) const;

					struct SValue
					{
						bool isMap = false;
						std::optional<TText> text;                             // a plain entry
						std::map<std::string, std::optional<TText>> tags;      // tag -> phonemes (null allowed)
					};

				private:
					TPhonemes GetNNP(const TText& word) const;
					TPhonemes GetSpecialCase(const TText& word, const std::string& tag, std::optional<double> stress, const STokenContext* ctx) const;
					bool IsKnown(const TText& word) const;
					TPhonemes Lookup(TText word, std::optional<std::string> tag, std::optional<double> stress, const STokenContext* ctx) const;
					std::optional<TText> S(const std::optional<TText>& stem) const;
					std::optional<TText> Ed(const std::optional<TText>& stem) const;
					std::optional<TText> Ing(const std::optional<TText>& stem) const;
					TPhonemes StemS(const TText& word, const std::optional<std::string>& tag, std::optional<double> stress, const STokenContext* ctx) const;
					TPhonemes StemEd(const TText& word, const std::optional<std::string>& tag, std::optional<double> stress, const STokenContext* ctx) const;
					TPhonemes StemIng(const TText& word, const std::optional<std::string>& tag, std::optional<double> stress, const STokenContext* ctx) const;
					TPhonemes GetWord(const TText& word, const std::string& tag, std::optional<double> stress, const STokenContext* ctx) const;
					TPhonemes GetNumber(TText word, const std::optional<TText>& currency, bool isHead, const TText& numFlags) const;
					std::optional<TText> AppendCurrency(const std::optional<TText>& ps, const std::optional<TText>& currency) const;
					const SValue* Gold(const TText& word) const;
					const SValue* Silver(const TText& word) const;

				private:
					bool m_british;
					std::unordered_map<TText, SValue> m_golds;
					std::unordered_map<TText, SValue> m_silvers;
				};

				// The last resort for words outside the dictionaries (misaki/espeak.py EspeakFallback).
				typedef std::function<TPhonemes(const SMToken&)> TFallback;

				class CMisakiG2P
				{
				public:
					CMisakiG2P(std::shared_ptr<const CMisakiLexicon> lexicon, bool british, TFallback fallback, const TText& unk);

					// G2P.__call__: the phoneme string and the tokens (with phonemes and whitespace).
					std::pair<TText, std::vector<SMToken>> operator()(const TText& text) const;

				private:
					std::shared_ptr<const CMisakiLexicon> m_lexicon;
					bool m_british;
					TFallback m_fallback;
					TText m_unk;
				};

				// Exposed for tests.
				TText ApplyStress(const TText& ps, std::optional<double> stress);
				std::vector<TText> Subtokenize(const TText& word);
				SMToken MergeTokens(const std::vector<SMToken>& tokens, const std::optional<TText>& unk);
			}
		}
	}
}
