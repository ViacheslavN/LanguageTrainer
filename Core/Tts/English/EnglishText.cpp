#include "EnglishTables.h"

#include <algorithm>
#include <mutex>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace english
			{
				namespace
				{
					struct SCodeRange { uint32_t first; uint32_t last; };
					struct SCaseMapping { uint32_t cp; uint32_t to[3]; };
					struct SDecomposition { uint32_t cp; uint32_t offset; uint32_t length; };
					struct SCombining { uint32_t cp; uint32_t ccc; };
					struct SComposition { uint32_t first; uint32_t second; uint32_t composite; };

#include "EnglishTextTables.inc"

					template <size_t N>
					bool InRanges(const SCodeRange (&ranges)[N], char32_t c)
					{
						const SCodeRange* end = ranges + N;
						const SCodeRange* found = std::upper_bound(ranges, end, uint32_t(c),
							[](uint32_t value, const SCodeRange& range) { return value < range.first; });
						return found != ranges && uint32_t(c) <= (found - 1)->last;
					}

					template <size_t N>
					const SCaseMapping* FindMapping(const SCaseMapping (&table)[N], char32_t c)
					{
						const SCaseMapping* end = table + N;
						const SCaseMapping* found = std::lower_bound(table, end, uint32_t(c),
							[](const SCaseMapping& entry, uint32_t value) { return entry.cp < value; });
						return found != end && found->cp == c ? found : nullptr;
					}

					template <size_t N>
					void AppendMapped(const SCaseMapping (&table)[N], char32_t c, TText& out)
					{
						const SCaseMapping* mapping = FindMapping(table, c);
						if (mapping == nullptr)
						{
							out += c;
							return;
						}
						for (uint32_t part : mapping->to)
						{
							if (part != 0)
								out += char32_t(part);
						}
					}

					uint32_t CombiningClass(char32_t c)
					{
						const SCombining* end = CombiningClasses + sizeof(CombiningClasses) / sizeof(CombiningClasses[0]);
						const SCombining* found = std::lower_bound(CombiningClasses, end, uint32_t(c),
							[](const SCombining& entry, uint32_t value) { return entry.cp < value; });
						return found != end && found->cp == c ? found->ccc : 0;
					}

					// Hangul syllables (algorithmic in Unicode)
					const char32_t SBase = 0xAC00, LBase = 0x1100, VBase = 0x1161, TBase = 0x11A7;
					const uint32_t LCount = 19, VCount = 21, TCount = 28, NCount = VCount * TCount, SCount = LCount * NCount;

					void Decompose(char32_t c, TText& out)
					{
						if (c >= SBase && c < SBase + SCount)
						{
							const uint32_t index = uint32_t(c - SBase);
							out += char32_t(LBase + index / NCount);
							out += char32_t(VBase + (index % NCount) / TCount);
							if (index % TCount != 0)
								out += char32_t(TBase + index % TCount);
							return;
						}
						const SDecomposition* end = NfkdIndex + sizeof(NfkdIndex) / sizeof(NfkdIndex[0]);
						const SDecomposition* found = std::lower_bound(NfkdIndex, end, uint32_t(c),
							[](const SDecomposition& entry, uint32_t value) { return entry.cp < value; });
						if (found == end || found->cp != c)
						{
							out += c;
							return;
						}
						for (uint32_t i = 0; i < found->length; ++i)
							out += char32_t(NfkdData[found->offset + i]);
					}

					char32_t Compose(char32_t first, char32_t second)
					{
						// Hangul LV and LVT
						if (first >= LBase && first < LBase + LCount && second >= VBase && second < VBase + VCount)
							return char32_t(SBase + ((first - LBase) * VCount + (second - VBase)) * TCount);
						if (first >= SBase && first < SBase + SCount && (first - SBase) % TCount == 0
							&& second > TBase && second < TBase + TCount)
							return char32_t(first + (second - TBase));
						const SComposition* end = Compositions + sizeof(Compositions) / sizeof(Compositions[0]);
						const SComposition* found = std::lower_bound(Compositions, end, std::make_pair(uint32_t(first), uint32_t(second)),
							[](const SComposition& entry, const std::pair<uint32_t, uint32_t>& value)
							{ return entry.first < value.first || (entry.first == value.first && entry.second < value.second); });
						return found != end && found->first == first && found->second == second ? char32_t(found->composite) : 0;
					}
				}

				TText FromUtf8(const std::string& text)
				{
					TText out;
					out.reserve(text.size());
					size_t pos = 0;
					while (pos < text.size())
					{
						const unsigned char c = static_cast<unsigned char>(text[pos]);
						size_t count = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
						if (pos + count > text.size())
							count = 1;
						char32_t value = count == 1 ? c : count == 2 ? (c & 0x1F) : count == 3 ? (c & 0x0F) : (c & 0x07);
						for (size_t i = 1; i < count; ++i)
							value = (value << 6) | (static_cast<unsigned char>(text[pos + i]) & 0x3F);
						out += value;
						pos += count;
					}
					return out;
				}

				std::string ToUtf8(char32_t c)
				{
					std::string out;
					if (c < 0x80)
						out += char(c);
					else if (c < 0x800)
					{
						out += char(0xC0 | (c >> 6));
						out += char(0x80 | (c & 0x3F));
					}
					else if (c < 0x10000)
					{
						out += char(0xE0 | (c >> 12));
						out += char(0x80 | ((c >> 6) & 0x3F));
						out += char(0x80 | (c & 0x3F));
					}
					else
					{
						out += char(0xF0 | (c >> 18));
						out += char(0x80 | ((c >> 12) & 0x3F));
						out += char(0x80 | ((c >> 6) & 0x3F));
						out += char(0x80 | (c & 0x3F));
					}
					return out;
				}

				std::string ToUtf8(const TText& text)
				{
					std::string out;
					out.reserve(text.size());
					for (char32_t c : text)
						out += ToUtf8(c);
					return out;
				}

				bool IsAlpha(char32_t c) { return InRanges(PyAlpha, c); }
				bool IsDigit(char32_t c) { return InRanges(PyDigit, c); }
				bool IsSpace(char32_t c) { return InRanges(PySpace, c); }
				bool IsDecimal(char32_t c) { return InRanges(PyDecimal, c); }

				int DecimalValue(char32_t c)
				{
					// decimal digits come in runs of ten starting at zero
					const SCodeRange* end = PyDecimal + sizeof(PyDecimal) / sizeof(PyDecimal[0]);
					const SCodeRange* found = std::upper_bound(PyDecimal, end, uint32_t(c),
						[](uint32_t value, const SCodeRange& range) { return value < range.first; });
					if (found == PyDecimal || uint32_t(c) > (found - 1)->last)
						return 0;
					return int((uint32_t(c) - (found - 1)->first) % 10);
				}
				bool IsUpperLetter(char32_t c) { return InRanges(UnicodeLu, c); }
				bool IsLowerLetter(char32_t c) { return InRanges(UnicodeLl, c); }

				bool IsAlpha(const TText& s)
				{
					return !s.empty() && std::all_of(s.begin(), s.end(), [](char32_t c) { return IsAlpha(c); });
				}

				bool IsDigit(const TText& s)
				{
					return !s.empty() && std::all_of(s.begin(), s.end(), [](char32_t c) { return IsDigit(c); });
				}

				bool IsSpace(const TText& s)
				{
					return !s.empty() && std::all_of(s.begin(), s.end(), [](char32_t c) { return IsSpace(c); });
				}

				TText Lower(const TText& s)
				{
					TText out;
					out.reserve(s.size());
					for (char32_t c : s)
					{
						if (c < 0x80)
							out += (c >= 'A' && c <= 'Z') ? char32_t(c + 32) : c;
						else
							AppendMapped(PyLower, c, out);
					}
					return out;
				}

				TText Upper(const TText& s)
				{
					TText out;
					out.reserve(s.size());
					for (char32_t c : s)
					{
						if (c < 0x80)
							out += (c >= 'a' && c <= 'z') ? char32_t(c - 32) : c;
						else
							AppendMapped(PyUpper, c, out);
					}
					return out;
				}

				TText Capitalize(const TText& s)
				{
					if (s.empty())
						return s;
					TText out;
					AppendMapped(PyTitle, s[0], out);
					out += Lower(s.substr(1));
					return out;
				}

				TText Nfkc(const TText& s)
				{
					bool ascii = true;
					for (char32_t c : s)
						ascii = ascii && c < 0x80;
					if (ascii)
						return s;

					// decompose (compatibility), then canonical ordering
					TText d;
					for (char32_t c : s)
						Decompose(c, d);
					for (size_t i = 0; i < d.size();)
					{
						if (CombiningClass(d[i]) == 0)
						{
							++i;
							continue;
						}
						size_t j = i;
						while (j < d.size() && CombiningClass(d[j]) != 0)
							++j;
						std::stable_sort(d.begin() + std::ptrdiff_t(i), d.begin() + std::ptrdiff_t(j),
							[](char32_t a, char32_t b) { return CombiningClass(a) < CombiningClass(b); });
						i = j;
					}

					// canonical composition: c joins the last starter unless something between
					// them blocks it (a starter, or a mark of the same or a higher class)
					TText out;
					size_t starter = TText::npos;   // index in out of the last starter
					for (char32_t c : d)
					{
						const uint32_t ccc = CombiningClass(c);
						if (starter != TText::npos)
						{
							const bool adjacent = out.size() == starter + 1;
							const uint32_t between = adjacent ? 0 : CombiningClass(out.back());
							if (adjacent || (between != 0 && between < ccc))
							{
								const char32_t composed = Compose(out[starter], c);
								if (composed != 0)
								{
									out[starter] = composed;
									continue;
								}
							}
						}
						if (ccc == 0)
							starter = out.size();
						out += c;
					}
					return out;
				}

				TText Strip(const TText& s)
				{
					size_t a = 0, b = s.size();
					while (a < b && IsSpace(s[a]))
						++a;
					while (b > a && IsSpace(s[b - 1]))
						--b;
					return s.substr(a, b - a);
				}

				TText Strip(const TText& s, const TText& chars)
				{
					size_t a = 0, b = s.size();
					while (a < b && chars.find(s[a]) != TText::npos)
						++a;
					while (b > a && chars.find(s[b - 1]) != TText::npos)
						--b;
					return s.substr(a, b - a);
				}

				TText LStrip(const TText& s)
				{
					size_t a = 0;
					while (a < s.size() && IsSpace(s[a]))
						++a;
					return s.substr(a);
				}

				std::vector<TText> Split(const TText& s)
				{
					std::vector<TText> parts;
					size_t i = 0;
					while (i < s.size())
					{
						while (i < s.size() && IsSpace(s[i]))
							++i;
						const size_t start = i;
						while (i < s.size() && !IsSpace(s[i]))
							++i;
						if (i > start)
							parts.push_back(s.substr(start, i - start));
					}
					return parts;
				}

				std::vector<TText> Split(const TText& s, const TText& separator)
				{
					std::vector<TText> parts;
					size_t start = 0;
					while (true)
					{
						const size_t found = s.find(separator, start);
						if (found == TText::npos)
						{
							parts.push_back(s.substr(start));
							return parts;
						}
						parts.push_back(s.substr(start, found - start));
						start = found + separator.size();
					}
				}

				TText Replace(const TText& s, const TText& from, const TText& to)
				{
					if (from.empty())
						return s;
					TText out;
					size_t start = 0;
					while (true)
					{
						const size_t found = s.find(from, start);
						if (found == TText::npos)
						{
							out += s.substr(start);
							return out;
						}
						out += s.substr(start, found - start);
						out += to;
						start = found + from.size();
					}
				}

				TText Join(const std::vector<TText>& parts, const TText& separator)
				{
					TText out;
					for (size_t i = 0; i < parts.size(); ++i)
					{
						if (i > 0)
							out += separator;
						out += parts[i];
					}
					return out;
				}

				bool StartsWith(const TText& s, const TText& prefix)
				{
					return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
				}

				bool EndsWith(const TText& s, const TText& suffix)
				{
					return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
				}

				bool Contains(const TText& s, char32_t c) { return s.find(c) != TText::npos; }
				bool Contains(const TText& s, const TText& part) { return s.find(part) != TText::npos; }
				size_t Count(const TText& s, char32_t c) { return size_t(std::count(s.begin(), s.end(), c)); }

				namespace spacy
				{
					bool IsAlpha(char32_t c) { return InRanges(SpacyAlpha, c); }
					bool IsAlphaLower(char32_t c) { return InRanges(SpacyAlphaLower, c); }
					bool IsAlphaUpper(char32_t c) { return InRanges(SpacyAlphaUpper, c); }
					bool IsIcon(char32_t c) { return InRanges(SpacyIcons, c); }
					bool IsQuote(char32_t c) { return InRanges(SpacyQuotes, c); }
					bool IsPrefixChar(char32_t c) { return InRanges(SpacyPrefixChars, c); }
					bool IsSuffixChar(char32_t c) { return InRanges(SpacySuffixChars, c); }
					bool IsBeforeSuffixDot(char32_t c) { return InRanges(SpacySuffixDotAfter, c); }

					namespace
					{
						template <size_t N>
						std::vector<TText> LongestFirst(const char* const (&items)[N])
						{
							std::vector<TText> out;
							for (const char* item : items)
								out.push_back(FromUtf8(item));
							std::stable_sort(out.begin(), out.end(), [](const TText& a, const TText& b) { return a.size() > b.size(); });
							return out;
						}
					}

					const std::vector<TText>& Units()
					{
						static const std::vector<TText> units = LongestFirst(SpacyUnits);
						return units;
					}

					const std::vector<TText>& Currencies()
					{
						static const std::vector<TText> currencies = LongestFirst(SpacyCurrencies);
						return currencies;
					}

					const std::vector<TText>& Hyphens()
					{
						static const std::vector<TText> hyphens = []()
						{
							std::vector<TText> out;
							for (const char* item : SpacyHyphens)
								out.push_back(FromUtf8(item));
							return out;
						}();
						return hyphens;
					}

					const std::unordered_map<TText, std::vector<TText>>& SpecialCases()
					{
						static const std::unordered_map<TText, std::vector<TText>> cases = []()
						{
							std::unordered_map<TText, std::vector<TText>> out;
							for (const auto& entry : SpacySpecialCases)
								out[FromUtf8(entry[0])] = Split(FromUtf8(entry[1]), TText(1, U'\x1F'));
							return out;
						}();
						return cases;
					}
				}
			}
		}
	}
}
