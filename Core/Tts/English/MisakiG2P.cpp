// Port of misaki 0.7.4 misaki/en.py (Apache-2.0, Copyright 2025 hexgrad). Function names
// and order follow the Python file so the two can be read side by side.

#include "MisakiG2P.h"
#include "NumberWords.h"
#include "SpacyTokenizer.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>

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
					const TText DIPHTHONGS = U"AIOQWYʤʧ";
					const TText SUBTOKEN_JUNKS = U"',-._‘’/";
					const TText PUNCTS = U";:,.!?—…\"“”";
					const TText NON_QUOTE_PUNCTS = U";:,.!?—…";
					const std::set<std::string> PUNCT_TAGS = { ".", ",", "-LRB-", "-RRB-", "``", "\"\"", "''", ":", "$", "#", "NFP" };
					const TText CONSONANTS = U"bdfhjklmnpstvwzðŋɡɹɾʃʒʤʧθ";
					const TText US_TAUS = U"AIOWYiuæɑəɛɪɹʊʌ";
					const TText VOWELS = U"AIOQWYaiuæɑɒɔəɛɜɪʊʌᵻ";
					const char32_t PRIMARY_STRESS = U'ˈ';
					const char32_t SECONDARY_STRESS = U'ˌ';
					const TText STRESSES = U"ˌˈ";
					const std::vector<TText> ORDINALS = { U"st", U"nd", U"rd", U"th" };

					bool IsLexiconOrd(char32_t c)   // LEXICON_ORDS: ' - A-Z a-z
					{
						return c == 39 || c == 45 || (c >= 65 && c <= 90) || (c >= 97 && c <= 122);
					}

					bool AllLexiconOrds(const TText& s)
					{
						return std::all_of(s.begin(), s.end(), IsLexiconOrd);
					}

					bool In(const TText& set, char32_t c) { return set.find(c) != TText::npos; }

					bool HasVowel(const TText& s)
					{
						return std::any_of(s.begin(), s.end(), [](char32_t c) { return In(VOWELS, c); });
					}

					bool HasStress(const TText& s)
					{
						return std::any_of(s.begin(), s.end(), [](char32_t c) { return In(STRESSES, c); });
					}

					const std::vector<std::pair<TText, std::pair<TText, TText>>>& Currencies()
					{
						static const std::vector<std::pair<TText, std::pair<TText, TText>>> currencies = {
							{ U"$", { U"dollar", U"cent" } }, { U"£", { U"pound", U"pence" } }, { U"€", { U"euro", U"cent" } } };
						return currencies;
					}

					const std::pair<TText, TText>* FindCurrency(const TText& symbol)
					{
						for (const auto& entry : Currencies())
						{
							if (entry.first == symbol)
								return &entry.second;
						}
						return nullptr;
					}

					const TText* FindSymbol(const TText& word)   // SYMBOLS
					{
						static const std::vector<std::pair<TText, TText>> symbols = {
							{ U"%", U"percent" }, { U"&", U"and" }, { U"+", U"plus" }, { U"@", U"at" } };
						for (const auto& entry : symbols)
						{
							if (entry.first == word)
								return &entry.second;
						}
						return nullptr;
					}

					const TText* FindAddSymbol(const TText& word)   // ADD_SYMBOLS
					{
						static const std::vector<std::pair<TText, TText>> symbols = { { U".", U"dot" }, { U"/", U"slash" } };
						for (const auto& entry : symbols)
						{
							if (entry.first == word)
								return &entry.second;
						}
						return nullptr;
					}

					bool IsUpperText(const TText& s) { return s == Upper(s); }

					std::optional<std::string> ParentTag(const std::optional<std::string>& tag)
					{
						if (!tag)
							return tag;
						const std::string& t = *tag;
						if (t.rfind("VB", 0) == 0)
							return std::string("VERB");
						if (t.rfind("NN", 0) == 0)
							return std::string("NOUN");
						if (t.rfind("ADV", 0) == 0 || t.rfind("RB", 0) == 0)
							return std::string("ADV");
						if (t.rfind("ADJ", 0) == 0 || t.rfind("JJ", 0) == 0)
							return std::string("ADJ");
						return tag;
					}

					std::unordered_map<TText, CMisakiLexicon::SValue> LoadDictionary(const std::filesystem::path& path)
					{
						std::ifstream stream(path, std::ios::binary);
						if (!stream)
							throw CommonLib::CExcBase("Kokoro G2P: cannot open the dictionary '{0}'", path.u8string());
						nlohmann::json json;
						try
						{
							json = nlohmann::json::parse(stream);
						}
						catch (const std::exception& exc)
						{
							throw CommonLib::CExcBase("Kokoro G2P: '{0}' is not valid JSON: {1}", path.u8string(), std::string(exc.what()));
						}
						// Lexicon.grow_dictionary: also the capitalized / lower-case form of each key
						std::unordered_map<TText, CMisakiLexicon::SValue> entries, grown;
						entries.reserve(json.size());
						for (auto item = json.begin(); item != json.end(); ++item)
						{
							CMisakiLexicon::SValue value;
							if (item->is_string())
								value.text = FromUtf8(item->get<std::string>());
							else if (item->is_object())
							{
								value.isMap = true;
								for (auto tag = item->begin(); tag != item->end(); ++tag)
								{
									if (tag->is_null())
										value.tags[tag.key()] = std::nullopt;
									else
										value.tags[tag.key()] = FromUtf8(tag->get<std::string>());
								}
							}
							const TText key = FromUtf8(item.key());
							if (key.size() >= 2)
							{
								if (key == Lower(key))
								{
									if (key != Capitalize(key))
										grown[Capitalize(key)] = value;
								}
								else if (key == Capitalize(Lower(key)))
									grown[Lower(key)] = value;
							}
							entries[key] = std::move(value);
						}
						for (auto& entry : grown)
							entries.emplace(entry.first, std::move(entry.second));   // the file's own keys win
						return entries;
					}

					TText Restress(const TText& ps)
					{
						// each stress mark moves to just before the next vowel; ties sort by character
						std::vector<std::pair<double, char32_t>> ips;
						for (size_t i = 0; i < ps.size(); ++i)
							ips.emplace_back(double(i), ps[i]);
						for (size_t i = 0; i < ps.size(); ++i)
						{
							if (!In(STRESSES, ps[i]))
								continue;
							size_t j = i;
							while (j < ps.size() && !In(VOWELS, ps[j]))
								++j;
							ips[i].first = double(j) - 0.5;
						}
						std::sort(ips.begin(), ips.end());
						TText out;
						for (const auto& p : ips)
							out += p.second;
						return out;
					}

					TText ReplaceChar(const TText& s, char32_t from, const TText& to)
					{
						TText out;
						for (char32_t c : s)
						{
							if (c == from)
								out += to;
							else
								out += c;
						}
						return out;
					}

					TText RemoveChar(const TText& s, char32_t c) { return ReplaceChar(s, c, TText()); }
				}

				TText ApplyStress(const TText& ps, std::optional<double> stress)
				{
					if (!stress)
						return ps;
					const double s = *stress;
					const bool hasPrimary = Contains(ps, PRIMARY_STRESS);
					if (s < -1)
						return RemoveChar(RemoveChar(ps, PRIMARY_STRESS), SECONDARY_STRESS);
					if (s == -1 || ((s == 0 || s == -0.5) && hasPrimary))
						return ReplaceChar(RemoveChar(ps, SECONDARY_STRESS), PRIMARY_STRESS, TText(1, SECONDARY_STRESS));
					if ((s == 0 || s == 0.5 || s == 1) && !HasStress(ps))
					{
						if (!HasVowel(ps))
							return ps;
						return Restress(TText(1, SECONDARY_STRESS) + ps);
					}
					if (s >= 1 && !hasPrimary && Contains(ps, SECONDARY_STRESS))
						return ReplaceChar(ps, SECONDARY_STRESS, TText(1, PRIMARY_STRESS));
					if (s > 1 && !HasStress(ps))
					{
						if (!HasVowel(ps))
							return ps;
						return Restress(TText(1, PRIMARY_STRESS) + ps);
					}
					return ps;
				}

				// ------------------------------------------------------------------ Lexicon

				CMisakiLexicon::CMisakiLexicon(const std::string& dataDir, bool british)
					: m_british(british)
				{
					const std::filesystem::path dir = std::filesystem::u8path(dataDir);
					const std::string prefix = british ? "gb" : "us";
					m_golds = LoadDictionary(dir / (prefix + "_gold.json"));
					m_silvers = LoadDictionary(dir / (prefix + "_silver.json"));
				}

				const CMisakiLexicon::SValue* CMisakiLexicon::Gold(const TText& word) const
				{
					const auto found = m_golds.find(word);
					return found != m_golds.end() ? &found->second : nullptr;
				}

				const CMisakiLexicon::SValue* CMisakiLexicon::Silver(const TText& word) const
				{
					const auto found = m_silvers.find(word);
					return found != m_silvers.end() ? &found->second : nullptr;
				}

				TPhonemes CMisakiLexicon::GetNNP(const TText& word) const
				{
					TText joined;
					for (char32_t c : word)
					{
						if (!IsAlpha(c))
							continue;
						const SValue* value = Gold(Upper(TText(1, c)));
						if (value == nullptr || value->isMap || !value->text)
							return { std::nullopt, std::nullopt };
						joined += *value->text;
					}
					TText ps = ApplyStress(joined, 0.0);
					const size_t last = ps.rfind(SECONDARY_STRESS);
					if (last != TText::npos)
						ps[last] = PRIMARY_STRESS;
					return { ps, 3 };
				}

				TPhonemes CMisakiLexicon::GetSpecialCase(const TText& word, const std::string& tag, std::optional<double> stress, const STokenContext* ctx) const
				{
					if (tag == "ADD" && FindAddSymbol(word) != nullptr)
						return Lookup(*FindAddSymbol(word), std::nullopt, -0.5, ctx);
					if (FindSymbol(word) != nullptr)
						return Lookup(*FindSymbol(word), std::nullopt, std::nullopt, ctx);
					{
						const TText stripped = Strip(word, U".");
						const TText noDots = Replace(word, U".", U"");
						if (Contains(stripped, U'.') && IsAlpha(noDots))
						{
							size_t longest = 0;
							for (const TText& part : Split(word, U"."))
								longest = (std::max)(longest, part.size());
							if (longest < 3)
								return GetNNP(word);
						}
					}
					if (word == U"a" || (word == U"A" && tag == "DT"))
						return { TText(U"ɐ"), 4 };
					if (word == U"am" || word == U"Am" || word == U"AM")
					{
						if (tag.rfind("NN", 0) == 0)
							return GetNNP(word);
						if (!ctx->futureVowel.has_value() || word != U"am" || (stress && *stress > 0))
							return { Gold(U"am")->text, 4 };
						return { TText(U"ɐm"), 4 };
					}
					if (word == U"an" || word == U"An" || word == U"AN")
					{
						if (word == U"AN" && tag.rfind("NN", 0) == 0)
							return GetNNP(word);
						return { TText(U"ɐn"), 4 };
					}
					if (word == U"I" && tag == "PRP")
						return { TText(1, SECONDARY_STRESS) + U"I", 4 };
					if ((word == U"by" || word == U"By" || word == U"BY") && ParentTag(tag) == std::string("ADV"))
						return { TText(U"bˈI"), 4 };
					if (word == U"to" || word == U"To" || (word == U"TO" && (tag == "TO" || tag == "IN")))
					{
						if (!ctx->futureVowel.has_value())
							return { Gold(U"to")->text, 4 };
						return { TText(*ctx->futureVowel ? U"tʊ" : U"tə"), 4 };
					}
					if (word == U"the" || word == U"The" || (word == U"THE" && tag == "DT"))
						return { TText(ctx->futureVowel == true ? U"ði" : U"ðə"), 4 };
					if (tag == "IN")
					{
						const TText lower = Lower(word);
						if (lower == U"vs" || lower == U"vs.")
							return Lookup(U"versus", std::nullopt, std::nullopt, ctx);
					}
					if (word == U"used" || word == U"Used" || word == U"USED")
					{
						const SValue* used = Gold(U"used");
						if ((tag == "VBD" || tag == "JJ") && ctx->futureTo)
							return { used->tags.at("VBD"), 4 };
						return { used->tags.at("DEFAULT"), 4 };
					}
					return { std::nullopt, std::nullopt };
				}

				bool CMisakiLexicon::IsKnown(const TText& word) const
				{
					if (Gold(word) != nullptr || FindSymbol(word) != nullptr || Silver(word) != nullptr)
						return true;
					if (!IsAlpha(word) || !AllLexiconOrds(word))
						return false;
					if (word.size() == 1)
						return true;
					if (IsUpperText(word) && Gold(Lower(word)) != nullptr)
						return true;
					const TText rest = word.substr(1);
					return rest == Upper(rest);
				}

				TPhonemes CMisakiLexicon::Lookup(TText word, std::optional<std::string> tag, std::optional<double> stress, const STokenContext* ctx) const
				{
					bool isNNP = false;
					if (IsUpperText(word) && Gold(word) == nullptr)
					{
						word = Lower(word);
						isNNP = tag == std::string("NNP");
					}
					const SValue* value = Gold(word);
					int rating = 4;
					if (value == nullptr && !isNNP)
					{
						value = Silver(word);
						rating = 3;
					}
					std::optional<TText> ps;
					if (value != nullptr)
					{
						if (value->isMap)
						{
							if (ctx != nullptr && !ctx->futureVowel.has_value() && value->tags.count("None") != 0)
								tag = std::string("None");
							else if (!tag || value->tags.count(*tag) == 0)
								tag = ParentTag(tag);
							const auto found = tag ? value->tags.find(*tag) : value->tags.end();
							ps = found != value->tags.end() ? found->second : value->tags.at("DEFAULT");
						}
						else
							ps = value->text;
					}
					std::optional<int> outRating = rating;
					if (!ps || (isNNP && !Contains(*ps, PRIMARY_STRESS)))
					{
						const TPhonemes nnp = GetNNP(word);   // replaces ps and the rating, found or not
						if (nnp.first)
							return nnp;
						ps = nnp.first;
						outRating = nnp.second;
					}
					if (!ps)
						return { std::nullopt, outRating };   // apply_stress(None, None) in the reference
					return { ApplyStress(*ps, stress), outRating };
				}

				std::optional<TText> CMisakiLexicon::S(const std::optional<TText>& stem) const
				{
					if (!stem || stem->empty())
						return std::nullopt;
					const char32_t last = stem->back();
					if (In(U"ptkfθ", last))
						return *stem + U"s";
					if (In(U"szʃʒʧʤ", last))
						return *stem + (m_british ? U"ɪ" : U"ᵻ") + U"z";
					return *stem + U"z";
				}

				TPhonemes CMisakiLexicon::StemS(const TText& word, const std::optional<std::string>&, std::optional<double> stress, const STokenContext* ctx) const
				{
					TText stem;
					if (word.size() > 2 && EndsWith(word, U"s") && !EndsWith(word, U"ss") && IsKnown(word.substr(0, word.size() - 1)))
						stem = word.substr(0, word.size() - 1);
					else if ((EndsWith(word, U"'s") || (word.size() > 4 && EndsWith(word, U"es"))) && IsKnown(word.substr(0, word.size() - 2)))
						stem = word.substr(0, word.size() - 2);
					else if (word.size() > 4 && EndsWith(word, U"ies") && IsKnown(word.substr(0, word.size() - 3) + U"y"))
						stem = word.substr(0, word.size() - 3) + U"y";
					else
						return { std::nullopt, std::nullopt };
					const TPhonemes looked = Lookup(stem, std::nullopt, stress, ctx);
					return { S(looked.first), looked.second };
				}

				std::optional<TText> CMisakiLexicon::Ed(const std::optional<TText>& stem) const
				{
					if (!stem || stem->empty())
						return std::nullopt;
					const TText& s = *stem;
					const char32_t last = s.back();
					if (In(U"pkfθʃsʧ", last))
						return s + U"t";
					if (last == U'd')
						return s + (m_british ? U"ɪ" : U"ᵻ") + U"d";
					if (last != U't')
						return s + U"d";
					if (m_british || s.size() < 2)
						return s + U"ɪd";
					if (In(US_TAUS, s[s.size() - 2]))
						return s.substr(0, s.size() - 1) + U"ɾᵻd";
					return s + U"ᵻd";
				}

				TPhonemes CMisakiLexicon::StemEd(const TText& word, const std::optional<std::string>&, std::optional<double> stress, const STokenContext* ctx) const
				{
					TText stem;
					if (EndsWith(word, U"d") && !EndsWith(word, U"dd") && IsKnown(word.substr(0, word.size() - 1)))
						stem = word.substr(0, word.size() - 1);
					else if (EndsWith(word, U"ed") && !EndsWith(word, U"eed") && IsKnown(word.substr(0, word.size() - 2)))
						stem = word.substr(0, word.size() - 2);
					else
						return { std::nullopt, std::nullopt };
					const TPhonemes looked = Lookup(stem, std::nullopt, stress, ctx);
					return { Ed(looked.first), looked.second };
				}

				std::optional<TText> CMisakiLexicon::Ing(const std::optional<TText>& stem) const
				{
					if (!stem || stem->empty())
						return std::nullopt;
					const TText& s = *stem;
					if (m_british)
					{
						if (In(U"əː", s.back()))
							return std::nullopt;
					}
					else if (s.size() > 1 && s.back() == U't' && In(US_TAUS, s[s.size() - 2]))
						return s.substr(0, s.size() - 1) + U"ɾɪŋ";
					return s + U"ɪŋ";
				}

				TPhonemes CMisakiLexicon::StemIng(const TText& word, const std::optional<std::string>&, std::optional<double> stress, const STokenContext* ctx) const
				{
					TText stem;
					if (EndsWith(word, U"ing") && IsKnown(word.substr(0, word.size() - 3)))
						stem = word.substr(0, word.size() - 3);
					else if (EndsWith(word, U"ing") && IsKnown(word.substr(0, word.size() - 3) + U"e"))
						stem = word.substr(0, word.size() - 3) + U"e";
					else
					{
						// re.search(r'([bcdgklmnprstvxz])\1ing$|cking$', word)
						bool doubled = false;
						if (word.size() >= 5 && EndsWith(word, U"ing"))
						{
							const char32_t a = word[word.size() - 5], b = word[word.size() - 4];
							doubled = a == b && In(U"bcdgklmnprstvxz", a);
						}
						if (EndsWith(word, U"cking"))
							doubled = true;
						if (doubled && IsKnown(word.substr(0, word.size() - 4)))
							stem = word.substr(0, word.size() - 4);
						else
							return { std::nullopt, std::nullopt };
					}
					const TPhonemes looked = Lookup(stem, std::nullopt, stress, ctx);
					return { Ing(looked.first), looked.second };
				}

				TPhonemes CMisakiLexicon::GetWord(const TText& word, const std::string& tag, std::optional<double> stress, const STokenContext* ctx) const
				{
					TPhonemes special = GetSpecialCase(word, tag, stress, ctx);
					if (special.first)
						return special;
					if (IsKnown(word))
						return Lookup(word, tag, stress, ctx);
					if (EndsWith(word, U"s'") && IsKnown(word.substr(0, word.size() - 2) + U"'s"))
						return Lookup(word.substr(0, word.size() - 2) + U"'s", tag, stress, ctx);
					if (EndsWith(word, U"'") && IsKnown(word.substr(0, word.size() - 1)))
						return Lookup(word.substr(0, word.size() - 1), tag, stress, ctx);
					TPhonemes s = StemS(word, tag, stress, ctx);
					if (s.first)
						return s;
					TPhonemes ed = StemEd(word, tag, stress, ctx);
					if (ed.first)
						return ed;
					TPhonemes ing = StemIng(word, tag, stress ? stress : 0.5, ctx);
					if (ing.first)
						return ing;
					return { std::nullopt, std::nullopt };
				}

				namespace
				{
					bool IsCurrencyAmount(const TText& word)   // Lexicon.is_currency
					{
						if (!Contains(word, U'.'))
							return true;
						if (Count(word, U'.') > 1)
							return false;
						return Split(word, U".")[1].size() < 3;   // (set(cents) == {0} never holds)
					}

					bool IsNumber(TText word, bool isHead)   // Lexicon.is_number
					{
						if (std::none_of(word.begin(), word.end(), [](char32_t c) { return IsDigit(c); }))
							return false;
						static const std::vector<TText> suffixes = { U"ing", U"'d", U"ed", U"'s", U"st", U"nd", U"rd", U"th", U"s" };
						for (const TText& s : suffixes)
						{
							if (EndsWith(word, s))
							{
								word = word.substr(0, word.size() - s.size());
								break;
							}
						}
						for (size_t i = 0; i < word.size(); ++i)
						{
							const char32_t c = word[i];
							if (!(IsDigit(c) || c == U',' || c == U'.' || (isHead && i == 0 && c == U'-')))
								return false;
						}
						return true;
					}

					// int() of a digit string: Unicode decimal digits by value (other characters
					// never reach here: the tokens are digit strings)
					std::string Ascii(const TText& s)
					{
						std::string out;
						for (char32_t c : s)
							out += char('0' + DecimalValue(c));
						return out;
					}

					std::vector<TText> SplitWords(const std::string& text)   // re.split(r'[^a-z]+', text)
					{
						std::vector<TText> out;
						TText current;
						size_t i = 0;
						while (i < text.size())
						{
							if (text[i] >= 'a' && text[i] <= 'z')
								current += char32_t(text[i++]);
							else
							{
								out.push_back(current);
								current.clear();
								while (i < text.size() && !(text[i] >= 'a' && text[i] <= 'z'))
									++i;
							}
						}
						out.push_back(current);
						return out;
					}
				}

				TPhonemes CMisakiLexicon::GetNumber(TText word, const std::optional<TText>& currency, bool isHead, const TText& numFlags) const
				{
					// suffix = re.search(r"[a-z']+$", word)
					size_t suffixStart = word.size();
					while (suffixStart > 0 && ((word[suffixStart - 1] >= U'a' && word[suffixStart - 1] <= U'z') || word[suffixStart - 1] == U'\''))
						--suffixStart;
					std::optional<TText> suffix;
					if (suffixStart < word.size())
					{
						suffix = word.substr(suffixStart);
						word = word.substr(0, suffixStart);
					}
					std::vector<TPhonemes> result;
					if (StartsWith(word, U"-"))
					{
						result.push_back(Lookup(U"minus", std::nullopt, std::nullopt, nullptr));
						word = word.substr(1);
					}

					auto extendNum = [&](const std::string& numberText, bool first, bool escape)
					{
						const std::vector<TText> splits = SplitWords(escape ? numberText : CardinalWords(numberText));
						for (size_t i = 0; i < splits.size(); ++i)
						{
							const TText& w = splits[i];
							if (w != U"and" || Contains(numFlags, U'&'))
							{
								if (first && i == 0 && splits.size() > 1 && w == U"one" && Contains(numFlags, U'a'))
									result.push_back({ TText(U"ə"), 4 });
								else
									result.push_back(Lookup(w, std::nullopt, w == U"point" ? std::optional<double>(-2) : std::nullopt, nullptr));
							}
							else if (w == U"and" && Contains(numFlags, U'n') && !result.empty() && result.back().first)
								result.back().first = *result.back().first + U"ən";
						}
					};

					if (!isHead && !Contains(word, U'.'))
					{
						const TText num = Replace(word, U",", U"");
						if (num.empty())
							return { std::nullopt, std::nullopt };
						if (num[0] == U'0' || num.size() > 3)
						{
							for (char32_t n : num)
								extendNum(Ascii(TText(1, n)), false, false);
						}
						else if (num.size() == 3 && !EndsWith(num, U"00"))
						{
							extendNum(Ascii(num.substr(0, 1)), true, false);
							if (num[1] == U'0')
							{
								result.push_back(Lookup(U"O", std::nullopt, -2, nullptr));
								extendNum(Ascii(num.substr(2, 1)), false, false);
							}
							else
								extendNum(Ascii(num.substr(1)), false, false);
						}
						else
							extendNum(Ascii(num), true, false);
					}
					else if (Count(word, U'.') > 1 || !isHead)
					{
						bool first = true;
						for (const TText& num : Split(Replace(word, U",", U""), U"."))
						{
							if (num.empty())
							{
							}
							else if (num[0] == U'0' || (num.size() != 2 && std::any_of(num.begin() + 1, num.end(), [](char32_t n) { return n != U'0'; })))
							{
								for (char32_t n : num)
									extendNum(Ascii(TText(1, n)), false, false);
							}
							else
								extendNum(Ascii(num), first, false);
							first = false;
						}
					}
					else if (currency && FindCurrency(*currency) != nullptr && IsCurrencyAmount(word))
					{
						const std::pair<TText, TText>& units = *FindCurrency(*currency);
						const std::vector<TText> parts = Split(Replace(word, U",", U""), U".");
						std::vector<std::pair<std::string, TText>> pairs;   // (number, unit), zip stops at the shorter
						const TText unitList[2] = { units.first, units.second };
						for (size_t i = 0; i < parts.size() && i < 2; ++i)
							pairs.emplace_back(parts[i].empty() ? std::string("0") : Ascii(parts[i]), unitList[i]);
						auto isZero = [](const std::string& n) { return n.find_first_not_of('0') == std::string::npos; };
						if (pairs.size() > 1)
						{
							if (isZero(pairs[1].first))
								pairs.resize(1);
							else if (isZero(pairs[0].first))
								pairs.erase(pairs.begin());
						}
						for (size_t i = 0; i < pairs.size(); ++i)
						{
							if (i > 0)
								result.push_back(Lookup(U"and", std::nullopt, std::nullopt, nullptr));
							extendNum(pairs[i].first, i == 0, false);
							const std::string trimmed = pairs[i].first.find_first_not_of('0') == std::string::npos ? "0"
								: pairs[i].first.substr(pairs[i].first.find_first_not_of('0'));
							if (trimmed != "1" && pairs[i].second != U"pence")
								result.push_back(StemS(pairs[i].second + U"s", std::nullopt, std::nullopt, nullptr));
							else
								result.push_back(Lookup(pairs[i].second, std::nullopt, std::nullopt, nullptr));
						}
					}
					else
					{
						const bool ordinal = suffix && std::find(ORDINALS.begin(), ORDINALS.end(), *suffix) != ORDINALS.end();
						std::string words;
						if (IsDigit(word))
						{
							const std::string digits = Ascii(word);
							words = ordinal ? OrdinalWords(digits) : (result.empty() && word.size() == 4 ? YearWords(digits) : CardinalWords(digits));
						}
						else if (!Contains(word, U'.'))
						{
							const std::string digits = Ascii(Replace(word, U",", U""));
							if (digits.empty())
								return { std::nullopt, std::nullopt };
							words = ordinal ? OrdinalWords(digits) : CardinalWords(digits);
						}
						else
						{
							const TText plain = Replace(word, U",", U"");
							if (plain[0] == U'.')
							{
								words = "point";
								for (size_t i = 1; i < plain.size(); ++i)
									words += " " + CardinalWords(Ascii(plain.substr(i, 1)));
							}
							else
								words = DecimalWords(Ascii(Split(plain, U".")[0]) + "." + Ascii(plain.substr(plain.find(U'.') + 1)));
						}
						extendNum(words, true, true);
					}
					if (result.empty())
						return { std::nullopt, std::nullopt };
					TText joined;
					int rating = 5;
					for (size_t i = 0; i < result.size(); ++i)
					{
						if (!result[i].first || !result[i].second)
							return { std::nullopt, std::nullopt };   // the reference fails on an unknown number word
						joined += (i == 0 ? U"" : U" ") + *result[i].first;
						rating = (std::min)(rating, *result[i].second);
					}
					if (suffix == TText(U"s") || suffix == TText(U"'s"))
						return { S(joined), rating };
					if (suffix == TText(U"ed") || suffix == TText(U"'d"))
						return { Ed(joined), rating };
					if (suffix == TText(U"ing"))
						return { Ing(joined), rating };
					return { joined, rating };
				}

				std::optional<TText> CMisakiLexicon::AppendCurrency(const std::optional<TText>& ps, const std::optional<TText>& currency) const
				{
					if (!currency || currency->empty())
						return ps;
					const std::pair<TText, TText>* units = FindCurrency(*currency);
					const std::optional<TText> name = units != nullptr ? StemS(units->first + U"s", std::nullopt, std::nullopt, nullptr).first : std::nullopt;
					return name ? std::optional<TText>(*ps + U" " + *name) : ps;
				}

				TPhonemes CMisakiLexicon::operator()(const SMToken& t, const STokenContext& ctx) const
				{
					TText word = t.alias ? *t.alias : t.text;
					word = ReplaceChar(ReplaceChar(word, U'‘', U"'"), U'’', U"'");
					word = Nfkc(word);
					std::optional<double> stress;
					if (word != Lower(word))
						stress = word == Upper(word) ? 2.0 : 0.5;
					TPhonemes ps = GetWord(word, t.tag, stress, &ctx);
					if (ps.first)
						return { ApplyStress(*AppendCurrency(ps.first, t.currency), t.stress), ps.second };
					if (IsNumber(word, t.isHead))
					{
						ps = GetNumber(word, t.currency, t.isHead, t.numFlags);
						if (ps.first)
							ps.first = ApplyStress(*ps.first, t.stress);
						return ps;
					}
					if (!AllLexiconOrds(word))
						return { std::nullopt, std::nullopt };
					if (word != Lower(word))
					{
						const TText rest = word.substr(1);
						if (word == Upper(word) || rest == Lower(rest))
						{
							ps = GetWord(Lower(word), t.tag, stress, &ctx);
							if (ps.first)
								return { ApplyStress(*AppendCurrency(ps.first, t.currency), t.stress), ps.second };
						}
					}
					return { std::nullopt, std::nullopt };
				}
			}
		}
	}
}
