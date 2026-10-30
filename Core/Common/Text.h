#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace common
		{
			// Small UTF-8 helpers with Python str semantics, for the code ported from the
			// reference that splits and strips user text (any language).

			// Python's str.isspace().
			inline bool IsPythonSpace(char32_t c)
			{
				return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 || c == 0x1680
					|| (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
			}

			// One code point at 'pos' (advanced past it). Invalid bytes decode as U+FFFD, one byte each.
			inline char32_t NextCodePoint(const std::string& text, size_t& pos)
			{
				const unsigned char lead = static_cast<unsigned char>(text[pos]);
				size_t length = 0;
				char32_t c = 0;
				if (lead < 0x80)
				{
					++pos;
					return lead;
				}
				if ((lead & 0xE0) == 0xC0) { length = 2; c = lead & 0x1F; }
				else if ((lead & 0xF0) == 0xE0) { length = 3; c = lead & 0x0F; }
				else if ((lead & 0xF8) == 0xF0) { length = 4; c = lead & 0x07; }
				else
				{
					++pos;
					return 0xFFFD;
				}
				if (pos + length > text.size())
				{
					++pos;
					return 0xFFFD;
				}
				for (size_t i = 1; i < length; ++i)
				{
					const unsigned char next = static_cast<unsigned char>(text[pos + i]);
					if ((next & 0xC0) != 0x80)
					{
						++pos;
						return 0xFFFD;
					}
					c = (c << 6) | (next & 0x3F);
				}
				pos += length;
				return c;
			}

			// Python's str.strip(): leading and trailing whitespace removed.
			inline std::string StripText(const std::string& text)
			{
				size_t begin = 0;
				size_t end = 0;      // one past the last non-space code point
				bool found = false;
				size_t pos = 0;
				while (pos < text.size())
				{
					const size_t start = pos;
					const char32_t c = NextCodePoint(text, pos);
					if (!IsPythonSpace(c))
					{
						if (!found)
							begin = start;
						found = true;
						end = pos;
					}
				}
				return found ? text.substr(begin, end - begin) : std::string();
			}

			// The reference's split_sentences: re.split(r"(?<=[.!?])\s+|\n+", text), every part
			// stripped, empty parts dropped. Splits after sentence punctuation followed by
			// whitespace, and at line breaks (headings, list items).
			inline std::vector<std::string> SplitSentences(const std::string& text)
			{
				std::vector<std::string> sentences;
				size_t partStart = 0;
				size_t pos = 0;
				char32_t previous = 0;
				auto flush = [&](size_t partEnd)
				{
					const std::string part = StripText(text.substr(partStart, partEnd - partStart));
					if (!part.empty())
						sentences.push_back(part);
				};
				while (pos < text.size())
				{
					const size_t start = pos;
					const char32_t c = NextCodePoint(text, pos);
					const bool afterPunctuation = previous == U'.' || previous == U'!' || previous == U'?';
					if (afterPunctuation && IsPythonSpace(c))
					{
						// (?<=[.!?])\s+ : the whole whitespace run
						size_t end = pos;
						char32_t last = c;
						while (end < text.size())
						{
							size_t next = end;
							const char32_t d = NextCodePoint(text, next);
							if (!IsPythonSpace(d))
								break;
							last = d;
							end = next;
						}
						flush(start);
						partStart = end;
						pos = end;
						previous = last;
						continue;
					}
					if (c == U'\n')
					{
						// \n+ : the run of line feeds only
						size_t end = pos;
						while (end < text.size() && text[end] == '\n')
							++end;
						flush(start);
						partStart = end;
						pos = end;
						previous = U'\n';
						continue;
					}
					previous = c;
				}
				flush(text.size());
				return sentences;
			}
		}
	}
}
