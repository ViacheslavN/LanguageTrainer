#pragma once

#include "EnglishText.h"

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
				struct SToken
				{
					TText text;
					bool whitespace = false;   // a space follows (spaCy's whitespace_ == " ")
					std::string tag;           // Penn Treebank tag, or "" (see ShapeTags)
				};

				// spaCy 3.8's English tokenizer (blank "en" pipeline): whitespace split, special
				// cases, prefixes, suffixes and infixes, then the special cases the affix rules
				// broke up ("a/b." -> a / b.), exactly as spacy/tokenizer.pyx applies them. Not
				// ported: URL matching ("example.com/x"), rare in practice phrases.
				std::vector<SToken> SpacyTokenize(const TText& text);

				// Part-of-speech tags that can be read off a token without a tagger: whitespace
				// "_SP", punctuation (".", ",", ":", "``", "''", "-LRB-", "-RRB-", "NFP", "HYPH",
				// "POS"), currency "$", "#", numbers "CD" and "I" "PRP". Everything else gets "".
				// misaki uses the tags for punctuation, numbers and a few words; a real tagger
				// would also pick heteronym readings ("read" present/past), which are left to
				// the dictionary's default. Make_golden.py applies the same rules.
				void ShapeTags(std::vector<SToken>& tokens);
			}
		}
	}
}
