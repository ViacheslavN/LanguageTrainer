#include "SpacyTokenizer.h"
#include "EnglishTables.h"

#include <algorithm>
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
					bool IsAsciiDigit(char32_t c) { return c >= U'0' && c <= U'9'; }

					bool IsSpecial(const TText& s)
					{
						return spacy::SpecialCases().count(s) != 0;
					}

					// spaCy prefix_search: the first alternative of the prefix regex that matches.
					size_t FindPrefix(const TText& s)
					{
						if (s.empty())
							return 0;
						const char32_t c = s[0];
						if (c == U'+')
							return (s.size() < 2 || !IsAsciiDigit(s[1])) ? 1 : 0;   // \+(?![0-9])
						if (c == U'.')
						{
							size_t run = 0;
							while (run < s.size() && s[run] == U'.')
								++run;
							return run >= 2 ? run : 0;   // \.\.+
						}
						if (spacy::IsPrefixChar(c))
							return 1;
						static const TText multi[] = { U"US$", U"C$", U"A$" };
						for (const TText& m : multi)
						{
							if (StartsWith(s, m))
								return m.size();
						}
						return 0;
					}

					// Does s[p:] match one of the suffix alternatives (lookbehinds see s[:p])?
					bool SuffixAt(const TText& s, size_t p)
					{
						const TText tail = s.substr(p);
						const size_t n = tail.size();
						const char32_t before = p > 0 ? s[p - 1] : 0;
						if (n == 1)
						{
							const char32_t c = tail[0];
							if (spacy::IsSuffixChar(c))
								return true;
							if (c == U'+' && p > 0 && IsAsciiDigit(before))
								return true;
							if (c == U'.')
							{
								if (p >= 2 && s[p - 2] == U'°' && TText(U"FfCcKk").find(before) != TText::npos)
									return true;
								if (p > 0 && spacy::IsBeforeSuffixDot(before))
									return true;
								if (p >= 2 && spacy::IsAlphaUpper(s[p - 2]) && spacy::IsAlphaUpper(before))
									return true;
							}
						}
						if (n >= 2 && tail.find_first_not_of(U'.') == TText::npos)
							return true;   // \.\.+
						if (tail == U"……" || tail == U"'s" || tail == U"'S" || tail == U"’s" || tail == U"’S")
							return true;
						if (p > 0 && IsAsciiDigit(before))
						{
							for (const TText& currency : spacy::Currencies())
							{
								if (tail == currency)
									return true;
							}
							for (const TText& unit : spacy::Units())
							{
								if (tail == unit)
									return true;
							}
						}
						return false;
					}

					// spaCy suffix_search: the leftmost (so longest) suffix match.
					size_t FindSuffix(const TText& s)
					{
						for (size_t p = 0; p < s.size(); ++p)
						{
							if (SuffixAt(s, p))
								return s.size() - p;
						}
						return 0;
					}

					struct SMatch
					{
						size_t start;
						size_t end;
					};

					// spaCy infix_finditer: alternatives tried in regex order at each position.
					std::vector<SMatch> FindInfixes(const TText& s)
					{
						std::vector<SMatch> matches;
						const size_t n = s.size();
						size_t i = 0;
						while (i < n)
						{
							const char32_t c = s[i];
							const char32_t before = i > 0 ? s[i - 1] : 0;
							const char32_t after = i + 1 < n ? s[i + 1] : 0;
							size_t length = 0;
							if (c == U'.' && after == U'.')
							{
								size_t j = i;
								while (j < n && s[j] == U'.')
									++j;
								length = j - i;   // \.\.+
							}
							else if (c == U'…' || spacy::IsIcon(c))
								length = 1;
							else if (i > 0 && IsAsciiDigit(before) && TText(U"+-*^").find(c) != TText::npos
								&& i + 1 < n && (IsAsciiDigit(after) || after == U'-'))
								length = 1;
							else if (c == U'.' && i > 0 && (spacy::IsAlphaLower(before) || spacy::IsQuote(before))
								&& i + 1 < n && (spacy::IsAlphaUpper(after) || spacy::IsQuote(after)))
								length = 1;
							else if (c == U',' && i > 0 && spacy::IsAlpha(before) && i + 1 < n && spacy::IsAlpha(after))
								length = 1;
							else if (i > 0 && (spacy::IsAlpha(before) || IsAsciiDigit(before)))
							{
								for (const TText& hyphen : spacy::Hyphens())
								{
									if (s.compare(i, hyphen.size(), hyphen) == 0 && i + hyphen.size() < n && spacy::IsAlpha(s[i + hyphen.size()]))
									{
										length = hyphen.size();
										break;
									}
								}
								if (length == 0 && TText(U":<>=/").find(c) != TText::npos && i + 1 < n && spacy::IsAlpha(after))
									length = 1;
							}
							if (length > 0)
							{
								matches.push_back({ i, i + length });
								i += length;
							}
							else
								++i;
						}
						return matches;
					}

					void Push(std::vector<SToken>& tokens, const TText& text)
					{
						SToken token;
						token.text = text;
						tokens.push_back(token);
					}

					bool TrySpecial(const TText& s, std::vector<SToken>& tokens)
					{
						const auto found = spacy::SpecialCases().find(s);
						if (found == spacy::SpecialCases().end())
							return false;
						for (const TText& part : found->second)
							Push(tokens, part);
						return true;
					}

					// Tokenizer._tokenize: _split_affixes + _attach_tokens
					void TokenizeSpan(TText string, std::vector<SToken>& tokens, bool withSpecials)
					{
						std::vector<TText> prefixes, suffixes;
						size_t lastSize = 0;
						while (!string.empty() && string.size() != lastSize)
						{
							if (withSpecials && IsSpecial(string))
								break;
							lastSize = string.size();
							const size_t preLength = FindPrefix(string);
							TText prefix, minusPre;
							if (preLength != 0)
							{
								prefix = string.substr(0, preLength);
								minusPre = string.substr(preLength);
								if (!minusPre.empty() && withSpecials && IsSpecial(minusPre))
								{
									string = minusPre;
									prefixes.push_back(prefix);
									break;
								}
							}
							const size_t sufLength = FindSuffix(string.substr(preLength));
							TText suffix, minusSuf;
							if (sufLength != 0)
							{
								suffix = string.substr(string.size() - sufLength);
								minusSuf = string.substr(0, string.size() - sufLength);
								if (!minusSuf.empty() && withSpecials && IsSpecial(minusSuf))
								{
									string = minusSuf;
									suffixes.push_back(suffix);
									break;
								}
							}
							if (preLength != 0 && sufLength != 0 && preLength + sufLength <= string.size())
							{
								string = string.substr(preLength, string.size() - preLength - sufLength);
								prefixes.push_back(prefix);
								suffixes.push_back(suffix);
							}
							else if (preLength != 0)
							{
								string = minusPre;
								prefixes.push_back(prefix);
							}
							else if (sufLength != 0)
							{
								string = minusSuf;
								suffixes.push_back(suffix);
							}
						}

						for (const TText& prefix : prefixes)
							Push(tokens, prefix);
						if (!string.empty() && !(withSpecials && TrySpecial(string, tokens)))
						{
							const std::vector<SMatch> matches = FindInfixes(string);
							if (matches.empty())
								Push(tokens, string);
							else
							{
								size_t start = 0;
								for (const SMatch& match : matches)
								{
									if (match.start == 0)
										continue;   // an infix at the very start is not a split point
									if (match.start != start)
										Push(tokens, string.substr(start, match.start - start));
									Push(tokens, string.substr(match.start, match.end - match.start));
									start = match.end;
								}
								if (start < string.size())
									Push(tokens, string.substr(start));
							}
						}
						for (auto it = suffixes.rbegin(); it != suffixes.rend(); ++it)
							Push(tokens, *it);
					}

					void TokenizeChunk(const TText& span, std::vector<SToken>& tokens, bool withSpecials)
					{
						if (!(withSpecials && TrySpecial(span, tokens)))
							TokenizeSpan(span, tokens, withSpecials);
					}

					std::vector<SToken> TokenizeAffixes(const TText& string, bool withSpecials);

					// Tokenizer._special_matcher: the special cases that affix splitting would break
					// up (they hold a prefix, suffix or infix, or a space), as the token sequence
					// they are split into, keyed by its first token.
					struct SSpecialPattern
					{
						std::vector<TText> tokens;
					};

					const std::unordered_map<TText, std::vector<SSpecialPattern>>& SpecialPatterns()
					{
						static const std::unordered_map<TText, std::vector<SSpecialPattern>> patterns = []()
						{
							std::unordered_map<TText, std::vector<SSpecialPattern>> out;
							for (const auto& entry : spacy::SpecialCases())
							{
								const TText& key = entry.first;
								if (!(FindPrefix(key) != 0 || !FindInfixes(key).empty() || FindSuffix(key) != 0 || Contains(key, U' ')))
									continue;
								SSpecialPattern pattern;
								for (const SToken& token : TokenizeAffixes(key, false))
									pattern.tokens.push_back(token.text);
								if (!pattern.tokens.empty())
									out[pattern.tokens.front()].push_back(pattern);
							}
							return out;
						}();
						return patterns;
					}

					// Tokenizer._apply_special_cases: find every match, keep the longest ones that do
					// not overlap (_filter_special_spans), replace those whose text is a special case
					void ApplySpecialCases(std::vector<SToken>& tokens)
					{
						struct SSpan { size_t start, end; };
						std::vector<SSpan> matches;
						const auto& patterns = SpecialPatterns();
						for (size_t i = 0; i < tokens.size(); ++i)
						{
							const auto found = patterns.find(tokens[i].text);
							if (found == patterns.end())
								continue;
							for (const SSpecialPattern& pattern : found->second)
							{
								if (i + pattern.tokens.size() > tokens.size())
									continue;
								bool same = true;
								for (size_t k = 0; k < pattern.tokens.size() && same; ++k)
									same = tokens[i + k].text == pattern.tokens[k];
								if (same)
									matches.push_back({ i, i + pattern.tokens.size() });
							}
						}
						if (matches.empty())
							return;
						// len_start_cmp: by length, equal lengths by descending start; taken from the end
						std::sort(matches.begin(), matches.end(), [](const SSpan& a, const SSpan& b)
						{
							const size_t la = a.end - a.start, lb = b.end - b.start;
							if (la == lb)
								return b.start < a.start;
							return la < lb;
						});
						std::vector<SSpan> filtered;
						std::set<size_t> seen;
						for (size_t m = matches.size(); m-- > 0;)
						{
							const SSpan& span = matches[m];
							if (seen.count(span.start) == 0 && seen.count(span.end - 1) == 0)
								filtered.push_back(span);
							for (size_t k = span.start; k < span.end; ++k)
								seen.insert(k);
						}
						std::sort(filtered.begin(), filtered.end(), [](const SSpan& a, const SSpan& b) { return a.start < b.start; });

						std::vector<SToken> out;
						size_t i = 0, f = 0;
						while (i < tokens.size())
						{
							if (f < filtered.size() && filtered[f].start == i)
							{
								const SSpan span = filtered[f++];
								TText text;
								for (size_t k = span.start; k < span.end; ++k)
									text += tokens[k].text + (k + 1 < span.end && tokens[k].whitespace ? U" " : U"");
								const auto special = spacy::SpecialCases().find(text);
								if (special == spacy::SpecialCases().end())
								{
									for (size_t k = span.start; k < span.end; ++k)
										out.push_back(tokens[k]);
								}
								else
								{
									for (const TText& part : special->second)
									{
										SToken token;
										token.text = part;
										out.push_back(token);
									}
									out.back().whitespace = tokens[span.end - 1].whitespace;
								}
								i = span.end;
							}
							else
								out.push_back(tokens[i++]);
						}
						tokens.swap(out);
					}

					// Tokenizer._tokenize_affixes
					std::vector<SToken> TokenizeAffixes(const TText& string, bool withSpecials)
					{
						std::vector<SToken> tokens;
						if (string.empty())
							return tokens;
						size_t start = 0, i = 0;
						bool inSpace = IsSpace(string[0]);
						for (char32_t c : string)
						{
							if (IsSpace(c) != inSpace)
							{
								if (start < i)
									TokenizeChunk(string.substr(start, i - start), tokens, withSpecials);
								if (c == U' ')
								{
									if (!tokens.empty())
										tokens.back().whitespace = true;
									start = i + 1;
								}
								else
									start = i;
								inSpace = !inSpace;
							}
							++i;
						}
						if (start < i)
						{
							TokenizeChunk(string.substr(start), tokens, withSpecials);
							tokens.back().whitespace = string.back() == U' ' && !inSpace;
						}
						return tokens;
					}

					bool AllOf(const TText& s, const TText& chars)
					{
						return !s.empty() && s.find_first_not_of(chars) == TText::npos;
					}
				}

				// Tokenizer.__call__: _tokenize_affixes, then _apply_special_cases
				std::vector<SToken> SpacyTokenize(const TText& string)
				{
					std::vector<SToken> tokens = TokenizeAffixes(string, true);
					ApplySpecialCases(tokens);
					return tokens;
				}

				void ShapeTags(std::vector<SToken>& tokens)
				{
					for (size_t i = 0; i < tokens.size(); ++i)
					{
						SToken& token = tokens[i];
						const TText& t = token.text;
						const bool spaceBefore = i == 0 || tokens[i - 1].whitespace;
						if (IsSpace(t))
							token.tag = "_SP";
						else if (t == U"$" || t == U"£" || t == U"€")
							token.tag = "$";
						else if (t == U"#")
							token.tag = "#";
						else if (t == U"(" || t == U"[" || t == U"{")
							token.tag = "-LRB-";
						else if (t == U")" || t == U"]" || t == U"}")
							token.tag = "-RRB-";
						else if (t == U"“" || t == U"‘" || t == U"``")
							token.tag = "``";
						else if (t == U"”" || t == U"''")
							token.tag = "''";
						else if (t == U"\"" || t == U"'" || t == U"’" || t == U"`")
						{
							// "dogs'" (attached to a word): possessive; else an opening or closing quote
							if (!spaceBefore && (t == U"'" || t == U"’") && IsAlpha(tokens[i - 1].text))
								token.tag = "POS";
							else if (spaceBefore && !token.whitespace && i + 1 < tokens.size())
								token.tag = "``";
							else
								token.tag = "''";
						}
						else if (t == U"-" && !spaceBefore && !token.whitespace)
							token.tag = "HYPH";   // well-known
						else if (AllOf(t, U"-–—") || (t.size() >= 2 && AllOf(t, U".")) || AllOf(t, U"…") || t == U":" || t == U";")
							token.tag = ":";   // dashes, "...", "…", ":", ";"
						else if (t == U",")
							token.tag = ",";
						else if (AllOf(t, U".!?"))
							token.tag = ".";
						else if (t == U"I")
							token.tag = "PRP";
						else
						{
							bool digit = false, number = true;
							for (char32_t c : t)
							{
								digit = digit || IsDigit(c);
								number = number && (IsDigit(c) || c == U',' || c == U'.' || c == U':');
							}
							if (digit && number)
								token.tag = "CD";
							else
							{
								// symbols with no letters or digits: "*", "~", icons (misaki reads & % + @ / itself)
								bool symbol = true;
								for (char32_t c : t)
									symbol = symbol && !IsAlpha(c) && !IsDigit(c) && TText(U"&%+@/'‘’_").find(c) == TText::npos;
								token.tag = symbol ? "NFP" : "";
							}
						}
					}
				}
			}
		}
	}
}
