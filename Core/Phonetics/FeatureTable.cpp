#include "FeatureTable.h"

#include <algorithm>
#include <mutex>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			namespace
			{
				struct SPanphonSegment
				{
					const char* segment;    // UTF-8, NFD
					const char* features;   // 24 x '+' '-' '0'
				};

				struct SNfdDecomposition
				{
					uint32_t codePoint;
					uint32_t parts[4];      // 0-terminated when shorter
				};

				struct SCombiningClass
				{
					uint32_t codePoint;
					uint32_t value;
				};

#include "PanphonTables.inc"

				const char* const Names[CFeatureTable::FeatureCount] = {
					"syl", "son", "cons", "cont", "delrel", "lat", "nas", "strid", "voi", "sg", "cg", "ant",
					"cor", "distr", "lab", "hi", "lo", "back", "round", "velaric", "tense", "long", "hitone", "hireg"
				};

				std::vector<char32_t> Decode(const std::string& text)
				{
					std::vector<char32_t> out;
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
						out.push_back(value);
						pos += count;
					}
					return out;
				}

				void Encode(char32_t c, std::string& out)
				{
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
				}

				std::string Encode(const char32_t* begin, const char32_t* end)
				{
					std::string out;
					for (const char32_t* c = begin; c != end; ++c)
						Encode(*c, out);
					return out;
				}

				uint32_t CombiningClass(char32_t c)
				{
					const SCombiningClass* begin = NfdCombiningClasses;
					const SCombiningClass* end = begin + sizeof(NfdCombiningClasses) / sizeof(NfdCombiningClasses[0]);
					const SCombiningClass* found = std::lower_bound(begin, end, uint32_t(c),
						[](const SCombiningClass& entry, uint32_t value) { return entry.codePoint < value; });
					return found != end && found->codePoint == c ? found->value : 0;
				}

				// Full canonical decomposition, then canonical ordering of combining marks.
				std::vector<char32_t> NfdCodePoints(const std::vector<char32_t>& input)
				{
					const SNfdDecomposition* begin = NfdDecompositions;
					const SNfdDecomposition* end = begin + sizeof(NfdDecompositions) / sizeof(NfdDecompositions[0]);
					std::vector<char32_t> out;
					out.reserve(input.size());
					for (char32_t c : input)
					{
						const SNfdDecomposition* found = std::lower_bound(begin, end, uint32_t(c),
							[](const SNfdDecomposition& entry, uint32_t value) { return entry.codePoint < value; });
						if (found != end && found->codePoint == c)
						{
							for (uint32_t part : found->parts)
							{
								if (part != 0)
									out.push_back(char32_t(part));
							}
						}
						else
							out.push_back(c);
					}

					// Within each run of non-starters, a stable sort by combining class.
					size_t i = 0;
					while (i < out.size())
					{
						if (CombiningClass(out[i]) == 0)
						{
							++i;
							continue;
						}
						size_t j = i;
						while (j < out.size() && CombiningClass(out[j]) != 0)
							++j;
						std::stable_sort(out.begin() + std::ptrdiff_t(i), out.begin() + std::ptrdiff_t(j),
							[](char32_t a, char32_t b) { return CombiningClass(a) < CombiningClass(b); });
						i = j;
					}
					return out;
				}

				// panphon's standardize_tones: superscript digits -> tone letters
				char32_t StandardTone(char32_t c)
				{
					switch (c)
					{
					case 0x00B9: return 0x02E9;   // ¹ -> ˩
					case 0x00B2: return 0x02E8;   // ² -> ˨
					case 0x00B3: return 0x02E7;   // ³ -> ˧
					case 0x2074: return 0x02E6;   // ⁴ -> ˦
					case 0x2075: return 0x02E5;   // ⁵ -> ˥
					default: return c;
					}
				}
			}

			CFeatureTable::CFeatureTable()
			{
				const size_t count = sizeof(PanphonSegments) / sizeof(PanphonSegments[0]);
				m_segments.reserve(count);
				for (size_t i = 0; i < count; ++i)
				{
					TFeatures features{};
					for (size_t f = 0; f < FeatureCount; ++f)
					{
						const char value = PanphonSegments[i].features[f];
						features[f] = int8_t(value == '+' ? 1 : value == '-' ? -1 : 0);
					}
					m_segments[PanphonSegments[i].segment] = features;   // later rows win, as in a Python dict
				}
			}

			std::shared_ptr<const CFeatureTable> CFeatureTable::Get()
			{
				static std::once_flag once;
				static std::shared_ptr<const CFeatureTable> table;
				std::call_once(once, []() { table.reset(new CFeatureTable()); });
				return table;
			}

			const char* const* CFeatureTable::FeatureNames()
			{
				return Names;
			}

			std::string CFeatureTable::Nfd(const std::string& utf8)
			{
				const std::vector<char32_t> cps = NfdCodePoints(Decode(utf8));
				return Encode(cps.data(), cps.data() + cps.size());
			}

			std::vector<std::string> CFeatureTable::Segments(const std::string& phone) const
			{
				std::vector<char32_t> input = Decode(phone);
				for (char32_t& c : input)
					c = StandardTone(c);
				const std::vector<char32_t> cps = NfdCodePoints(input);

				std::vector<std::string> segments;
				size_t pos = 0;
				while (pos < cps.size())
				{
					size_t found = 0;
					const size_t longest = (std::min)(size_t(PanphonLongestSegment), cps.size() - pos);
					for (size_t length = longest; length > 0 && found == 0; --length)
					{
						if (m_segments.count(Encode(cps.data() + pos, cps.data() + pos + length)) != 0)
							found = length;
					}
					if (found > 0)
					{
						segments.push_back(Encode(cps.data() + pos, cps.data() + pos + found));
						pos += found;
					}
					else
						++pos;   // not the start of any segment: skipped
				}
				return segments;
			}

			bool CFeatureTable::Lookup(const std::string& phone, TFeatures& features) const
			{
				const std::vector<std::string> segments = Segments(phone);
				if (segments.empty())
					return false;
				features = m_segments.at(segments.front());
				return true;
			}

			double CFeatureTable::Distance(const std::string& a, const std::string& b) const
			{
				if (a == b)
					return 0.0;
				TFeatures fa{}, fb{};
				if (!Lookup(a, fa) || !Lookup(b, fb))
					return 1.0;
				size_t differing = 0;
				for (size_t f = 0; f < FeatureCount; ++f)
					differing += fa[f] != fb[f] ? 1 : 0;
				return double(differing) / double(FeatureCount);
			}
		}
	}
}
