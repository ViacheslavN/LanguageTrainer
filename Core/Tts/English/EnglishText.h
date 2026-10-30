#pragma once

#include <cstdint>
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
				// Python str semantics on code points, for the misaki port (EnglishTextTables.inc,
				// generated from Python's unicodedata). Strings are std::u32string, as Python's
				// str is a sequence of code points.
				typedef std::u32string TText;

				TText FromUtf8(const std::string& utf8);
				std::string ToUtf8(const TText& text);
				std::string ToUtf8(char32_t c);

				bool IsAlpha(char32_t c);     // str.isalpha (= regex \p{L})
				bool IsDigit(char32_t c);     // str.isdigit
				bool IsSpace(char32_t c);     // str.isspace
				bool IsDecimal(char32_t c);   // str.isdecimal (= regex \d)
				int DecimalValue(char32_t c); // int(c) for a decimal digit, 0 for anything else
				bool IsUpperLetter(char32_t c);   // regex \p{Lu}
				bool IsLowerLetter(char32_t c);   // regex \p{Ll}

				bool IsAlpha(const TText& s);   // non-empty and every character alphabetic
				bool IsDigit(const TText& s);
				bool IsSpace(const TText& s);

				TText Lower(const TText& s);        // str.lower (no final-sigma rule)
				TText Upper(const TText& s);        // str.upper
				TText Capitalize(const TText& s);   // str.capitalize: first title-cased, rest lower

				TText Nfkc(const TText& s);         // unicodedata.normalize('NFKC', s)

				TText Strip(const TText& s);                        // str.strip()
				TText Strip(const TText& s, const TText& chars);    // str.strip(chars)
				TText LStrip(const TText& s);
				std::vector<TText> Split(const TText& s);           // str.split()
				std::vector<TText> Split(const TText& s, const TText& separator);   // str.split(sep)
				TText Replace(const TText& s, const TText& from, const TText& to);
				TText Join(const std::vector<TText>& parts, const TText& separator);
				bool StartsWith(const TText& s, const TText& prefix);
				bool EndsWith(const TText& s, const TText& suffix);
				bool Contains(const TText& s, char32_t c);
				bool Contains(const TText& s, const TText& part);
				size_t Count(const TText& s, char32_t c);
			}
		}
	}
}
