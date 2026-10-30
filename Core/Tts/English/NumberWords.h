#pragma once

#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			namespace english
			{
				// English number names as misaki gets them from num2words 0.5 (British-style "and":
				// "one hundred and one", "one thousand, two hundred and thirty-four"). Written from
				// the rules, not from num2words' code; NumberWordsTest compares the two exhaustively.
				// Arguments are ASCII digit strings without sign or separators ("1234"), any length
				// up to 10^306 ("centillion"); leading zeros are ignored.
				std::string CardinalWords(const std::string& digits);
				std::string OrdinalWords(const std::string& digits);    // "first", "twenty-second"
				std::string YearWords(const std::string& digits);       // "nineteen oh-five", "twenty ten"

				// num2words(float(text)) for "3.14" / "12.50" / "7.": the integer part, "point",
				// then each decimal digit ("three point one four"); integral values read as cardinals.
				std::string DecimalWords(const std::string& text);
			}
		}
	}
}
