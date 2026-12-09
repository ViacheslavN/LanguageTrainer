#pragma once

#include "Core/Common/Language.h"

#include <cstdint>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace retelling
		{
			// How much of one sentence of the text the retelling has.
			enum class ECoverage
			{
				Covered,    // most of its key words were said
				Partly,
				Missed
			};

			struct SSentenceCoverage
			{
				std::string text;                       // the sentence of the source text
				ECoverage coverage = ECoverage::Missed;
				double share = 0.0;                     // 0..1 of its key words that were said
				std::vector<std::string> saidWords;     // its key words found in the retelling, as written in the text
				std::vector<std::string> missedWords;   // and those not found
			};

			// A retelling against its text. The measure is content coverage: the key words of
			// the text (everything but the language's function words) that the retelling has,
			// in any form of the word (celebrate / celebrated / celebration). It is explainable
			// and needs no model, but it does not understand a paraphrase in other words.
			struct SRetellingResult
			{
				double score = 0.0;                     // 0..100: the share of the text's key words that were said
				std::vector<SSentenceCoverage> sentences;
				uint32_t covered = 0;                   // sentences by coverage
				uint32_t partly = 0;
				uint32_t missed = 0;
				uint32_t keyWords = 0;                  // in the text
				uint32_t keyWordsSaid = 0;

				uint32_t wordsSpoken = 0;               // all words of the retelling
				double wordsPerMinute = 0.0;            // 0: the duration is unknown
				double ownWordsShare = 0.0;             // 0..1 of the retelling's key words that are not from the text
				double order = -1.0;                    // 0..1: 1 when the sentences came in the text's order; -1: too few to say
			};

			// 'speechSeconds' is the length of the recording (0: unknown). The language gives the
			// function words (its stopwords, or a built-in list for English and Czech) and the
			// way word forms are matched.
			SRetellingResult EvaluateRetelling(const std::string& sourceText, const std::string& retelling,
				double speechSeconds, const common::SLanguageProfile& language);

			// The words of a text, lower-cased, without punctuation ("Don't stop!" -> don't, stop).
			std::vector<std::string> SplitWords(const std::string& text);

			// The form two word forms are compared in: endings removed for English, numbers as
			// digits ("seventeenth", "17th" -> "17").
			std::string NormalizeWord(const std::string& word, const std::string& languageCode);

			// Whether two normalized words are forms of one word.
			bool SameWord(const std::string& a, const std::string& b, const std::string& languageCode);
		}
	}
}
