#include "NumberWords.h"

#include <vector>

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
					const char* const Ones[20] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
						"ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen" };
					const char* const Tens[10] = { "", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety" };

					// Short-scale names of 10^(3k), k >= 2: million, billion, ... decillion, undecillion,
					// ... centillion (the Latin prefixes num2words uses).
					const std::vector<std::string>& ScaleNames()
					{
						static const std::vector<std::string> names = []()
						{
							const char* const low[] = { "m", "b", "tr", "quadr", "quint", "sext", "sept", "oct", "non" };
							const char* const units[] = { "", "un", "duo", "tre", "quattuor", "quin", "sex", "sept", "octo", "novem" };
							const char* const tens[] = { "dec", "vigint", "trigint", "quadragint", "quinquagint", "sexagint",
								"septuagint", "octogint", "nonagint" };
							std::vector<std::string> out;   // index 0 = 10^6
							for (const char* prefix : low)
								out.push_back(std::string(prefix) + "illion");
							for (const char* ten : tens)
							{
								for (const char* unit : units)
									out.push_back(std::string(unit) + ten + "illion");
							}
							out.push_back("centillion");
							return out;
						}();
						return names;
					}

					std::string Below1000(unsigned value)
					{
						if (value < 20)
							return Ones[value];
						if (value < 100)
							return std::string(Tens[value / 10]) + (value % 10 ? std::string("-") + Ones[value % 10] : std::string());
						const unsigned rest = value % 100;
						return std::string(Ones[value / 100]) + " hundred" + (rest ? " and " + Below1000(rest) : std::string());
					}

					std::string StripZeros(const std::string& digits)
					{
						const size_t first = digits.find_first_not_of('0');
						return first == std::string::npos ? std::string("0") : digits.substr(first);
					}

					// value = sum over groups (3 digits, most significant first)
					std::string Cardinal(const std::vector<unsigned>& groups)
					{
						// the leading part: everything above the highest named scale is read as a
						// number of that scale ("one thousand centillion" style is not needed here)
						const size_t count = groups.size();
						std::string text;
						size_t i = 0;
						while (i < count && groups[i] == 0)
							++i;
						if (i == count)
							return "zero";
						// the highest non-zero group and its scale
						const size_t scale = count - 1 - i;   // 0 = units, 1 = thousands, 2 = millions ...
						std::string head = Below1000(groups[i]);
						if (scale == 1)
							head += " thousand";
						else if (scale >= 2)
							head += " " + ScaleNames()[scale - 2];
						// the rest: ", " before a part of 100 or more, " and " before less than 100
						std::vector<unsigned> rest(groups.begin() + std::ptrdiff_t(i) + 1, groups.end());
						bool restZero = true, restBelow100 = true;
						for (size_t k = 0; k < rest.size(); ++k)
						{
							if (rest[k] != 0)
							{
								restZero = false;
								if (k + 1 < rest.size() || rest[k] >= 100)
									restBelow100 = false;
							}
						}
						if (restZero || scale == 0)
							return head;
						return head + (restBelow100 ? " and " : ", ") + Cardinal(rest);
					}

					std::vector<unsigned> Groups(const std::string& digits)
					{
						const std::string d = StripZeros(digits);
						std::vector<unsigned> groups;
						size_t first = d.size() % 3 == 0 ? 3 : d.size() % 3;
						groups.push_back(unsigned(std::stoul(d.substr(0, first))));
						for (size_t pos = first; pos < d.size(); pos += 3)
							groups.push_back(unsigned(std::stoul(d.substr(pos, 3))));
						return groups;
					}
				}

				std::string CardinalWords(const std::string& digits)
				{
					const std::vector<unsigned> groups = Groups(digits);
					if (groups.size() > ScaleNames().size() + 1)
					{
						// beyond centillion (num2words raises): read the digits
						std::string out;
						for (char digit : StripZeros(digits))
							out += (out.empty() ? "" : " ") + std::string(Ones[digit - '0']);
						return out;
					}
					return Cardinal(groups);
				}

				std::string OrdinalWords(const std::string& digits)
				{
					std::string words = CardinalWords(digits);
					const size_t lastSpace = words.rfind(' ');
					const size_t lastHyphen = words.rfind('-');
					size_t start = lastSpace == std::string::npos ? 0 : lastSpace + 1;
					if (lastHyphen != std::string::npos && lastHyphen + 1 > start)
						start = lastHyphen + 1;
					const std::string last = words.substr(start);
					static const char* const irregular[][2] = { { "one", "first" }, { "two", "second" }, { "three", "third" },
						{ "four", "fourth" }, { "five", "fifth" }, { "six", "sixth" }, { "seven", "seventh" }, { "eight", "eighth" },
						{ "nine", "ninth" }, { "ten", "tenth" }, { "eleven", "eleventh" }, { "twelve", "twelfth" } };
					std::string ordinal;
					for (const auto& pair : irregular)
					{
						if (last == pair[0])
							ordinal = pair[1];
					}
					if (ordinal.empty())
						ordinal = (last.back() == 'y' ? last.substr(0, last.size() - 1) + "ie" : last) + "th";
					return words.substr(0, start) + ordinal;
				}

				std::string YearWords(const std::string& digits)
				{
					const std::string d = StripZeros(digits);
					if (d.size() > 4)
						return CardinalWords(d);
					const unsigned value = unsigned(std::stoul(d));
					const unsigned high = value / 100, low = value % 100;
					if (high == 0 || (high % 10 == 0 && low < 10) || high >= 100)
						return CardinalWords(d);
					const std::string highText = Below1000(high);
					if (low == 0)
						return highText + " hundred";
					if (low < 10)
						return highText + " oh-" + Ones[low];
					return highText + " " + Below1000(low);
				}

				std::string DecimalWords(const std::string& text)
				{
					const size_t dot = text.find('.');
					const std::string integer = dot == std::string::npos ? text : text.substr(0, dot);
					std::string fraction = dot == std::string::npos ? std::string() : text.substr(dot + 1);
					while (!fraction.empty() && fraction.back() == '0')
						fraction.pop_back();   // float('3.50') == 3.5
					const std::string whole = CardinalWords(integer.empty() ? std::string("0") : integer);
					if (fraction.empty())
						return whole;
					std::string out = whole + " point";
					for (char digit : fraction)
						out += std::string(" ") + Ones[digit - '0'];
					return out;
				}
			}
		}
	}
}
