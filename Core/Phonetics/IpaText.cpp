#include "IpaText.h"

#include <algorithm>
#include <map>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			namespace
			{
				// Decodes one code point at 'pos' (advances it). Invalid bytes come back as
				// themselves, one at a time, so nothing is lost.
				char32_t NextCodePoint(const std::string& text, size_t& pos, size_t& length)
				{
					const unsigned char c = static_cast<unsigned char>(text[pos]);
					size_t count = 1;
					char32_t value = c;
					if (c >= 0xF0 && c <= 0xF7)
					{
						count = 4;
						value = c & 0x07;
					}
					else if (c >= 0xE0)
					{
						count = 3;
						value = c & 0x0F;
					}
					else if (c >= 0xC0)
					{
						count = 2;
						value = c & 0x1F;
					}
					if (count > 1)
					{
						if (pos + count > text.size())
							count = 1, value = c;
						else
						{
							for (size_t i = 1; i < count; ++i)
							{
								const unsigned char next = static_cast<unsigned char>(text[pos + i]);
								if ((next & 0xC0) != 0x80)
								{
									count = 1;
									value = c;
									break;
								}
								value = (value << 6) | (next & 0x3F);
							}
						}
					}
					length = count;
					pos += count;
					return value;
				}

				// The suprasegmentals the calibration strips: length ː ˑ, aspiration ʰ,
				// glottal ˀ, stress ˈ ˌ, syllabic ̩ ̍, non-syllabic ̯, ties ͡ ͜.
				bool IsStrippedMark(char32_t c)
				{
					switch (c)
					{
					case 0x02D0: case 0x02D1: case 0x02B0: case 0x02C0: case 0x02C8: case 0x02CC:
					case 0x0329: case 0x030D: case 0x032F: case 0x0361: case 0x035C:
						return true;
					default:
						return false;
					}
				}

				const std::map<std::string, std::string>& FoldTable()
				{
					static const std::map<std::string, std::string> table = {
						{ u8"ɹ", "r" }, { u8"ɾ", "r" }, { u8"ɻ", "r" },   // ɹ ɾ ɻ
						{ u8"æ", "a" }, { u8"ɐ", "a" },                        // æ ɐ
						{ u8"ᵻ", u8"ɪ" }, { u8"ɨ", u8"ɪ" },          // ᵻ ɨ -> ɪ
						{ u8"ɚ", u8"ə" }, { u8"ɝ", u8"ə" },          // ɚ ɝ -> ə
						{ u8"oʊ", "o" }, { u8"əʊ", "o" },                 // oʊ əʊ -> o
					};
					return table;
				}
			}

			bool IsUnicodeSpace(char32_t c)
			{
				// What Python's str.isspace() accepts.
				return (c >= 0x09 && c <= 0x0D) || (c >= 0x1C && c <= 0x20) || c == 0x85 || c == 0xA0 || c == 0x1680
					|| (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
			}

			std::vector<std::string> SplitOnWhitespace(const std::string& text)
			{
				std::vector<std::string> parts;
				std::string current;
				size_t pos = 0;
				while (pos < text.size())
				{
					const size_t start = pos;
					size_t length = 0;
					const char32_t c = NextCodePoint(text, pos, length);
					if (IsUnicodeSpace(c))
					{
						if (!current.empty())
							parts.push_back(current);
						current.clear();
					}
					else
						current.append(text, start, length);
				}
				if (!current.empty())
					parts.push_back(current);
				return parts;
			}

			std::string StripWhitespace(const std::string& text)
			{
				size_t first = std::string::npos;
				size_t last = 0;
				size_t pos = 0;
				while (pos < text.size())
				{
					const size_t start = pos;
					size_t length = 0;
					if (!IsUnicodeSpace(NextCodePoint(text, pos, length)))
					{
						if (first == std::string::npos)
							first = start;
						last = pos;
					}
				}
				return first == std::string::npos ? std::string() : text.substr(first, last - first);
			}

			std::vector<std::string> TokenizeIpa(const std::string& ipa)
			{
				const std::string text = StripWhitespace(ipa);
				if (text.find(' ') != std::string::npos || text.find('\n') != std::string::npos)
					return SplitOnWhitespace(text);

				std::vector<std::string> tokens;   // no space: one token per code point
				size_t pos = 0;
				while (pos < text.size())
				{
					const size_t start = pos;
					size_t length = 0;
					if (!IsUnicodeSpace(NextCodePoint(text, pos, length)))
						tokens.push_back(text.substr(start, length));
				}
				return tokens;
			}

			std::vector<std::string> NormalizePhones(const std::vector<std::string>& tokens)
			{
				std::vector<std::string> result;
				result.reserve(tokens.size());
				for (const std::string& token : tokens)
				{
					std::string cleaned;
					size_t pos = 0;
					while (pos < token.size())
					{
						const size_t start = pos;
						size_t length = 0;
						if (!IsStrippedMark(NextCodePoint(token, pos, length)))
							cleaned.append(token, start, length);
					}
					auto fold = FoldTable().find(cleaned);
					if (fold != FoldTable().end())
						cleaned = fold->second;
					if (!cleaned.empty())
						result.push_back(cleaned);
				}
				return result;
			}

			std::vector<std::string> NormalizeRecognized(const std::vector<std::string>& tokens)
			{
				std::string joined;
				for (const std::string& token : tokens)
				{
					if (!joined.empty())
						joined += ' ';
					joined += token;
				}
				return NormalizePhones(TokenizeIpa(joined));
			}
		}
	}
}
