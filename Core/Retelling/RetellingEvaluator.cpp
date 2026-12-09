#include "RetellingEvaluator.h"

#include "Core/Common/Text.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace LanguageTrainer
{
	namespace core
	{
		namespace retelling
		{
			namespace
			{
				void AppendUtf8(std::string& text, char32_t c)
				{
					if (c < 0x80)
						text += char(c);
					else if (c < 0x800)
					{
						text += char(0xC0 | (c >> 6));
						text += char(0x80 | (c & 0x3F));
					}
					else if (c < 0x10000)
					{
						text += char(0xE0 | (c >> 12));
						text += char(0x80 | ((c >> 6) & 0x3F));
						text += char(0x80 | (c & 0x3F));
					}
					else
					{
						text += char(0xF0 | (c >> 18));
						text += char(0x80 | ((c >> 12) & 0x3F));
						text += char(0x80 | ((c >> 6) & 0x3F));
						text += char(0x80 | (c & 0x3F));
					}
				}

				// Lower case for ASCII, Latin-1 and Latin Extended-A (Czech, Polish, ...), Greek and Cyrillic.
				char32_t ToLower(char32_t c)
				{
					if (c >= 'A' && c <= 'Z')
						return c + 0x20;
					if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
						return c + 0x20;
					if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177))
						return (c & 1) == 0 ? c + 1 : c;
					if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
						return (c & 1) == 1 ? c + 1 : c;
					if (c >= 0x391 && c <= 0x3A9)
						return c + 0x20;
					if (c >= 0x410 && c <= 0x42F)
						return c + 0x20;
					if (c >= 0x400 && c <= 0x40F)
						return c + 0x50;
					return c;
				}

				bool IsApostrophe(char32_t c)
				{
					return c == '\'' || c == 0x2019;
				}

				// A character words are made of: letters of any script and digits.
				bool IsWordCharacter(char32_t c)
				{
					if (c < 0x80)
						return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
					if (c < 0xC0)
						return c == 0xAA || c == 0xB5 || c == 0xBA;   // the rest of U+0080..U+00BF is signs
					if (c == 0xD7 || c == 0xF7)
						return false;                                 // multiplication, division
					if (c >= 0x2000 && c <= 0x206F)
						return false;                                 // general punctuation
					if (c >= 0x3000 && c <= 0x303F)
						return false;                                 // CJK punctuation
					return c != 0xFFFD;
				}

				bool IsDigits(const std::string& word)
				{
					return !word.empty() && std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; });
				}

				bool EndsWith(const std::string& word, const char* ending)
				{
					const size_t length = std::char_traits<char>::length(ending);
					return word.size() >= length && word.compare(word.size() - length, length, ending) == 0;
				}

				bool IsVowel(char c)
				{
					return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
				}

				// "runn" -> "run", "stopp" -> "stop"; "tell", "pass", "buzz" stay.
				void Undouble(std::string& word)
				{
					const size_t size = word.size();
					if (size >= 4 && word[size - 1] == word[size - 2] && !IsVowel(word[size - 1])
						&& word[size - 1] != 'l' && word[size - 1] != 's' && word[size - 1] != 'z')
						word.pop_back();
				}

				const std::map<std::string, std::string>& EnglishNumbers()
				{
					static const std::map<std::string, std::string> numbers = {
						{ "zero", "0" }, { "one", "1" }, { "two", "2" }, { "three", "3" }, { "four", "4" }, { "five", "5" },
						{ "six", "6" }, { "seven", "7" }, { "eight", "8" }, { "nine", "9" }, { "ten", "10" },
						{ "eleven", "11" }, { "twelve", "12" }, { "thirteen", "13" }, { "fourteen", "14" }, { "fifteen", "15" },
						{ "sixteen", "16" }, { "seventeen", "17" }, { "eighteen", "18" }, { "nineteen", "19" }, { "twenty", "20" },
						{ "thirty", "30" }, { "forty", "40" }, { "fifty", "50" }, { "sixty", "60" }, { "seventy", "70" },
						{ "eighty", "80" }, { "ninety", "90" }, { "hundred", "100" }, { "thousand", "1000" },
						{ "first", "1" }, { "second", "2" }, { "third", "3" }, { "fourth", "4" }, { "fifth", "5" },
						{ "sixth", "6" }, { "seventh", "7" }, { "eighth", "8" }, { "ninth", "9" }, { "tenth", "10" },
						{ "eleventh", "11" }, { "twelfth", "12" }, { "thirteenth", "13" }, { "fourteenth", "14" }, { "fifteenth", "15" },
						{ "sixteenth", "16" }, { "seventeenth", "17" }, { "eighteenth", "18" }, { "nineteenth", "19" },
						{ "twentieth", "20" }, { "thirtieth", "30" },
					};
					return numbers;
				}

				// The endings of English word forms, enough to bring the forms of one word together
				// (not a full stemmer: went / go stay apart).
				std::string StemEnglish(std::string word)
				{
					if (EndsWith(word, "'s"))
						word.resize(word.size() - 2);
					else if (EndsWith(word, "s'"))
						word.resize(word.size() - 1);
					word.erase(std::remove(word.begin(), word.end(), '\''), word.end());   // don't -> dont

					// 17th, 1st
					size_t digits = 0;
					while (digits < word.size() && word[digits] >= '0' && word[digits] <= '9')
						++digits;
					if (digits > 0)
					{
						const std::string rest = word.substr(digits);
						if (rest == "st" || rest == "nd" || rest == "rd" || rest == "th")
							return word.substr(0, digits);
						return word;
					}
					const auto number = EnglishNumbers().find(word);
					if (number != EnglishNumbers().end())
						return number->second;

					// plural and third person
					if (word.size() > 4 && EndsWith(word, "ies"))
						word.replace(word.size() - 3, 3, "y");
					else if (word.size() > 4 && (EndsWith(word, "sses") || EndsWith(word, "xes") || EndsWith(word, "zes")
						|| EndsWith(word, "ches") || EndsWith(word, "shes")))
						word.resize(word.size() - 2);
					else if (word.size() > 3 && EndsWith(word, "s") && !EndsWith(word, "ss") && !EndsWith(word, "us") && !EndsWith(word, "is"))
						word.pop_back();

					if (word.size() > 5 && EndsWith(word, "ing"))
					{
						word.resize(word.size() - 3);
						Undouble(word);
					}
					else if (word.size() > 4 && EndsWith(word, "ied"))
						word.replace(word.size() - 3, 3, "y");
					else if (word.size() > 4 && EndsWith(word, "ed"))
					{
						word.resize(word.size() - 2);
						Undouble(word);
					}
					else if (word.size() > 5 && EndsWith(word, "ly"))
						word.resize(word.size() - 2);
					if (word.size() > 3 && word.back() == 'e')
						word.pop_back();   // celebrate / celebrat(ed), live / liv(ing)
					return word;
				}

				// Code points, for the prefix rule (bytes would count a Czech letter twice).
				std::u32string Decode(const std::string& word)
				{
					std::u32string points;
					size_t pos = 0;
					while (pos < word.size())
						points += common::NextCodePoint(word, pos);
					return points;
				}

				const std::set<std::string>& BuiltinStopwords(const std::string& languageCode)
				{
					static const std::set<std::string> english = {
						"a", "an", "the", "and", "or", "but", "nor", "so", "yet", "if", "then", "than", "that", "this", "these", "those",
						"i", "me", "my", "mine", "we", "us", "our", "ours", "you", "your", "yours", "he", "him", "his", "she", "her", "hers",
						"it", "its", "they", "them", "their", "theirs", "who", "whom", "whose", "which", "what", "where", "when", "why", "how",
						"am", "is", "are", "was", "were", "be", "been", "being", "have", "has", "had", "having", "do", "does", "did", "doing",
						"will", "would", "shall", "should", "can", "could", "may", "might", "must",
						"not", "no", "don't", "doesn't", "didn't", "isn't", "aren't", "wasn't", "weren't", "it's", "i'm", "that's", "there's",
						"of", "in", "on", "at", "to", "for", "from", "by", "with", "about", "as", "into", "onto", "over", "under", "up", "down",
						"out", "off", "through", "between", "after", "before", "during", "while", "because", "until", "also", "too", "very",
						"just", "there", "here", "some", "any", "all", "both", "each", "other", "such", "only", "own", "same", "more", "most",
						"s", "t", "um", "uh", "er", "well", "like", "okay", "ok",
					};
					static const std::set<std::string> czech = {
						"a", "i", "o", "u", "v", "ve", "z", "ze", "s", "se", "k", "ke", "na", "do", "od", "po", "pro", "p\xC5\x99i", "za", "nad", "pod",
						"je", "jsou", "byl", "byla", "bylo", "byli", "b\xC3\xBDt", "jsem", "jsi", "jsme", "jste", "bude", "budou",
						"\xC5\xBE" "e", "ale", "nebo", "ani", "tak", "jako", "kdy\xC5\xBE", "proto\xC5\xBE" "e", "aby", "kter\xC3\xBD", "kter\xC3\xA1", "kter\xC3\xA9",
						"ten", "ta", "to", "ty", "ti", "tento", "tato", "toto", "on", "ona", "ono", "oni", "j\xC3\xA1", "my", "vy",
						"si", "by", "ne", "u\xC5\xBE", "jen", "tak\xC3\xA9", "tam", "tady", "co", "kde", "kdy", "jak", "m\xC3\xA1", "m\xC3\xADt",
					};
					static const std::set<std::string> none;
					return languageCode == "en" ? english : languageCode == "cs" ? czech : none;
				}

				// One word of a text: as written (lower-cased) and as compared.
				struct SWord
				{
					std::string written;
					std::string normal;
					bool key = false;       // not a function word
				};

				struct SAnalyzer
				{
					std::string languageCode;
					std::set<std::string> stopwords;

					explicit SAnalyzer(const common::SLanguageProfile& language)
						: languageCode(language.languageCode)
					{
						for (const std::string& word : language.stopwords)
						{
							for (const std::string& part : SplitWords(word))
								stopwords.insert(part);
						}
						if (stopwords.empty())
							stopwords = BuiltinStopwords(languageCode);
					}

					std::vector<SWord> Analyze(const std::string& text) const
					{
						std::vector<SWord> words;
						for (const std::string& written : SplitWords(text))
						{
							SWord word;
							word.written = written;
							word.normal = NormalizeWord(written, languageCode);
							word.key = stopwords.count(written) == 0 && !word.normal.empty();
							words.push_back(word);
						}
						return words;
					}
				};
			}

			std::vector<std::string> SplitWords(const std::string& text)
			{
				std::vector<std::string> words;
				std::string word;
				bool pendingApostrophe = false;   // an apostrophe is kept only between two word characters
				size_t pos = 0;
				while (pos <= text.size())
				{
					const char32_t c = pos < text.size() ? common::NextCodePoint(text, pos) : (++pos, U' ');
					if (IsWordCharacter(c))
					{
						if (pendingApostrophe)
							word += '\'';
						pendingApostrophe = false;
						AppendUtf8(word, ToLower(c));
					}
					else if (IsApostrophe(c) && !word.empty() && !pendingApostrophe)
						pendingApostrophe = true;
					else
					{
						if (!word.empty())
							words.push_back(word);
						word.clear();
						pendingApostrophe = false;
					}
				}
				return words;
			}

			std::string NormalizeWord(const std::string& word, const std::string& languageCode)
			{
				if (languageCode == "en")
					return StemEnglish(word);
				return word;
			}

			bool SameWord(const std::string& a, const std::string& b, const std::string& languageCode)
			{
				if (a == b)
					return true;
				if (a.empty() || b.empty() || IsDigits(a) || IsDigits(b))
					return false;
				// forms of one word share most of their letters from the start. English words
				// come here with their endings removed: the rule is stricter for them.
				const std::u32string first = Decode(a);
				const std::u32string second = Decode(b);
				const size_t shorter = (std::min)(first.size(), second.size());
				size_t common = 0;
				while (common < shorter && first[common] == second[common])
					++common;
				const bool english = languageCode == "en";
				const size_t least = english ? 5 : 4;
				const double share = english ? 0.75 : 0.7;
				return common >= least && double(common) >= share * double(shorter)
					&& double(common) >= 0.5 * double((std::max)(first.size(), second.size()));
			}

			SRetellingResult EvaluateRetelling(const std::string& sourceText, const std::string& retelling,
				double speechSeconds, const common::SLanguageProfile& language)
			{
				const SAnalyzer analyzer(language);
				const std::vector<SWord> said = analyzer.Analyze(retelling);

				SRetellingResult result;
				result.wordsSpoken = uint32_t(said.size());
				if (speechSeconds > 0.0)
					result.wordsPerMinute = double(said.size()) * 60.0 / speechSeconds;

				// where each normalized word of the retelling first occurs
				std::map<std::string, size_t> saidAt;
				for (size_t i = 0; i < said.size(); ++i)
					saidAt.emplace(said[i].normal, i);
				// the position in the retelling of a word of the text; npos: not said
				std::map<std::string, size_t> found;
				auto find = [&](const std::string& normal)
				{
					const auto known = found.find(normal);
					if (known != found.end())
						return known->second;
					size_t at = std::string::npos;
					const auto exact = saidAt.find(normal);
					if (exact != saidAt.end())
						at = exact->second;
					else
					{
						for (const auto& item : saidAt)
						{
							if (item.second < at && SameWord(normal, item.first, analyzer.languageCode))
								at = item.second;
						}
					}
					found[normal] = at;
					return at;
				};

				std::vector<SWord> allSourceWords;
				std::vector<double> positions;   // of the sentences that were said, in the text's order
				for (const std::string& text : common::SplitSentences(sourceText))
				{
					std::vector<SWord> words = analyzer.Analyze(text);
					if (words.empty())
						continue;
					allSourceWords.insert(allSourceWords.end(), words.begin(), words.end());
					// a sentence of function words only ("Yes, it is.") is judged by all its words
					const bool anyKey = std::any_of(words.begin(), words.end(), [](const SWord& word) { return word.key; });

					SSentenceCoverage sentence;
					sentence.text = text;
					std::set<std::string> seen;   // a word repeated in the sentence counts once
					size_t total = 0;
					double positionSum = 0.0;
					for (const SWord& word : words)
					{
						if ((anyKey && !word.key) || !seen.insert(word.normal).second)
							continue;
						++total;
						const size_t at = find(word.normal);
						if (at != std::string::npos)
						{
							sentence.saidWords.push_back(word.written);
							positionSum += double(at);
						}
						else
							sentence.missedWords.push_back(word.written);
					}
					sentence.share = total > 0 ? double(sentence.saidWords.size()) / double(total) : 0.0;
					sentence.coverage = sentence.share >= 0.6 ? ECoverage::Covered : sentence.share >= 0.3 ? ECoverage::Partly : ECoverage::Missed;
					if (sentence.coverage == ECoverage::Covered)
						++result.covered;
					else if (sentence.coverage == ECoverage::Partly)
						++result.partly;
					else
						++result.missed;
					if (sentence.coverage != ECoverage::Missed)
						positions.push_back(positionSum / double(sentence.saidWords.size()));
					result.keyWords += uint32_t(total);
					result.keyWordsSaid += uint32_t(sentence.saidWords.size());
					result.sentences.push_back(sentence);
				}
				if (result.keyWords > 0)
					result.score = 100.0 * double(result.keyWordsSaid) / double(result.keyWords);

				// the order: neighbouring sentences that came in the text's order
				if (positions.size() >= 2)
				{
					size_t inOrder = 0;
					for (size_t i = 0; i + 1 < positions.size(); ++i)
						inOrder += positions[i] <= positions[i + 1] ? 1 : 0;
					result.order = double(inOrder) / double(positions.size() - 1);
				}

				// the retelling's key words that the text does not have
				size_t keySaid = 0;
				size_t own = 0;
				std::map<std::string, bool> fromText;
				for (const SWord& word : said)
				{
					if (!word.key)
						continue;
					++keySaid;
					auto known = fromText.find(word.normal);
					if (known == fromText.end())
					{
						const bool inText = std::any_of(allSourceWords.begin(), allSourceWords.end(),
							[&](const SWord& source) { return SameWord(word.normal, source.normal, analyzer.languageCode); });
						known = fromText.emplace(word.normal, inText).first;
					}
					own += known->second ? 0 : 1;
				}
				if (keySaid > 0)
					result.ownWordsShare = double(own) / double(keySaid);
				return result;
			}
		}
	}
}
