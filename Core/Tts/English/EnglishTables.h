#pragma once

#include "EnglishText.h"

#include <unordered_map>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace english
			{
				// spaCy 3.8 English tokenizer data (EnglishTextTables.inc).
				namespace spacy
				{
					bool IsAlpha(char32_t c);
					bool IsAlphaLower(char32_t c);
					bool IsAlphaUpper(char32_t c);
					bool IsIcon(char32_t c);          // LIST_ICONS: other symbols
					bool IsQuote(char32_t c);         // CONCAT_QUOTES
					bool IsPrefixChar(char32_t c);    // a prefix on its own
					bool IsSuffixChar(char32_t c);    // a suffix on its own
					bool IsBeforeSuffixDot(char32_t c);   // may precede a "." suffix

					const std::vector<TText>& Units();        // longest first
					const std::vector<TText>& Currencies();   // longest first
					const std::vector<TText>& Hyphens();      // in regex order

					// "don't" -> {"do", "n't"}
					const std::unordered_map<TText, std::vector<TText>>& SpecialCases();
				}
			}
		}
	}
}
