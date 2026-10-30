// Port of misaki 0.7.4 misaki/en.py, part 2: MToken.merge_tokens, the sub-token regex and
// class G2P (preprocess, tokenize, fold_left, retokenize, token_context, resolve_tokens,
// __call__). Apache-2.0, Copyright 2025 hexgrad.

#include "MisakiG2P.h"
#include "SpacyTokenizer.h"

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
					const TText DIPHTHONGS = U"AIOQWYʤʧ";
					const TText SUBTOKEN_JUNKS = U"',-._‘’/";
					const TText PUNCTS = U";:,.!?—…\"“”";
					const TText NON_QUOTE_PUNCTS = U";:,.!?—…";
					const std::set<std::string> PUNCT_TAGS = { ".", ",", "-LRB-", "-RRB-", "``", "\"\"", "''", ":", "$", "#", "NFP" };
					const TText CONSONANTS = U"bdfhjklmnpstvwzðŋɡɹɾʃʒʤʧθ";
					const TText VOWELS = U"AIOQWYaiuæɑɒɔəɛɜɪʊʌᵻ";
					const char32_t PRIMARY_STRESS = U'ˈ';
					const TText APOSTROPHES = U"'‘’";

					bool In(const TText& set, char32_t c) { return set.find(c) != TText::npos; }

					bool AllIn(const TText& s, const TText& set)
					{
						return std::all_of(s.begin(), s.end(), [&](char32_t c) { return In(set, c); });
					}

					const TText* PunctTagPhonemes(const std::string& tag)
					{
						static const TText lrb = U"(", rrb = U")", open = U"“", close = U"”";
						if (tag == "-LRB-")
							return &lrb;
						if (tag == "-RRB-")
							return &rrb;
						if (tag == "``")
							return &open;
						if (tag == "\"\"" || tag == "''")
							return &close;
						return nullptr;
					}

					bool IsTo(const SMToken& t)
					{
						return t.text == U"to" || t.text == U"To" || (t.text == U"TO" && (t.tag == "TO" || t.tag == "IN"));
					}

					size_t StressWeight(const SMToken& t)
					{
						if (!t.phonemes)
							return 0;
						size_t weight = 0;
						for (char32_t c : *t.phonemes)
							weight += In(DIPHTHONGS, c) ? 2 : 1;
						return weight;
					}

					// --- the sub-token regex, alternative by alternative ----------------------------

					bool IsL(char32_t c) { return IsAlpha(c); }

					// (?:^-)?(?:\d?[,.]?\d)+ at i: the end, or i when it does not match
					size_t MatchNumber(const TText& s, size_t i)
					{
						auto group = [&](size_t start) -> size_t
						{
							size_t pos = start;
							while (true)
							{
								// one iteration \d?[,.]?\d, greedy options first
								size_t next = TText::npos;
								const bool d0 = pos < s.size() && IsDecimal(s[pos]);
								const struct { bool digit; bool sep; } options[4] = { { true, true }, { true, false }, { false, true }, { false, false } };
								for (const auto& option : options)
								{
									size_t p = pos;
									if (option.digit)
									{
										if (!d0)
											continue;
										++p;
									}
									if (option.sep)
									{
										if (!(p < s.size() && (s[p] == U',' || s[p] == U'.')))
											continue;
										++p;
									}
									if (p < s.size() && IsDecimal(s[p]))
									{
										next = p + 1;
										break;
									}
								}
								if (next == TText::npos)
									return pos;
								pos = next;
							}
						};
						if (i == 0 && !s.empty() && s[0] == U'-')
						{
							const size_t end = group(1);
							if (end > 1)
								return end;
						}
						return group(i);
					}

					size_t MatchSubtoken(const TText& s, size_t i)
					{
						const size_t n = s.size();
						// ^['‘’]+
						if (i == 0 && In(APOSTROPHES, s[0]))
						{
							size_t j = 0;
							while (j < n && In(APOSTROPHES, s[j]))
								++j;
							return j;
						}
						// \p{Lu}(?=\p{Lu}\p{Ll})
						if (IsUpperLetter(s[i]) && i + 2 < n && IsUpperLetter(s[i + 1]) && IsLowerLetter(s[i + 2]))
							return i + 1;
						// (?:^-)?(?:\d?[,.]?\d)+
						{
							const size_t end = MatchNumber(s, i);
							if (end > i)
								return end;
						}
						// [-_]+
						if (s[i] == U'-' || s[i] == U'_')
						{
							size_t j = i;
							while (j < n && (s[j] == U'-' || s[j] == U'_'))
								++j;
							return j;
						}
						// ['‘’]{2,}
						if (In(APOSTROPHES, s[i]) && i + 1 < n && In(APOSTROPHES, s[i + 1]))
						{
							size_t j = i;
							while (j < n && In(APOSTROPHES, s[j]))
								++j;
							return j;
						}
						// \p{L}*?(?:['‘’]\p{L})*?\p{Ll}(?=\p{Lu}): lazy, so the first (k, m) that fits
						for (size_t k = 0; i + k <= n; ++k)
						{
							if (k > 0 && !IsL(s[i + k - 1]))
								break;
							for (size_t m = 0;; ++m)
							{
								const size_t p = i + k + 2 * m;
								if (m > 0 && !(p - 2 < n && In(APOSTROPHES, s[p - 2]) && p - 1 < n && IsL(s[p - 1])))
									break;
								if (p + 1 < n && IsLowerLetter(s[p]) && IsUpperLetter(s[p + 1]))
									return p + 1;
							}
						}
						// \p{L}+(?:['‘’]\p{L})*
						if (IsL(s[i]))
						{
							size_t j = i;
							while (j < n && IsL(s[j]))
								++j;
							while (j + 1 < n && In(APOSTROPHES, s[j]) && IsL(s[j + 1]))
								j += 2;
							return j;
						}
						// [^-_\p{L}'‘’\d]
						if (!(s[i] == U'-' || s[i] == U'_' || IsL(s[i]) || In(APOSTROPHES, s[i]) || IsDecimal(s[i])))
							return i + 1;
						// ['‘’]+$
						if (In(APOSTROPHES, s[i]))
						{
							size_t j = i;
							while (j < n && In(APOSTROPHES, s[j]))
								++j;
							if (j == n)
								return j;
						}
						return i;
					}

					// G2P.preprocess: "[text](feature)" links
					struct SPreprocessed
					{
						TText text;
						std::vector<TText> tokens;
						std::vector<std::pair<size_t, SMToken>> features;   // token index -> feature carried in an SMToken
					};

					struct SFeature
					{
						enum EKind { None, Stress, Phonemes, NumFlags } kind = None;
						double stress = 0.0;
						TText value;
					};

					SFeature ParseFeature(const TText& f)
					{
						SFeature feature;
						const size_t digitsFrom = (!f.empty() && (f[0] == U'-' || f[0] == U'+')) ? 1 : 0;
						const TText digits = f.substr((std::min)(digitsFrom, f.size()));
						if (IsDigit(digits))
						{
							int value = 0;
							for (char32_t c : digits)
								value = value * 10 + DecimalValue(c);
							feature.kind = SFeature::Stress;
							feature.stress = f[0] == U'-' ? -value : value;
						}
						else if (f == U"0.5" || f == U"+0.5")
						{
							feature.kind = SFeature::Stress;
							feature.stress = 0.5;
						}
						else if (f == U"-0.5")
						{
							feature.kind = SFeature::Stress;
							feature.stress = -0.5;
						}
						else if (f.size() > 1 && f[0] == U'/' && f.back() == U'/')
						{
							feature.kind = SFeature::Phonemes;
							TText inner = f.substr(1);
							while (!inner.empty() && inner.back() == U'/')
								inner.pop_back();
							feature.value = inner;   // f[0] + f[1:].rstrip('/'), then lstrip('/') when applied
						}
						else if (f.size() > 1 && f[0] == U'#' && f.back() == U'#')
						{
							feature.kind = SFeature::NumFlags;
							TText inner = f.substr(1);
							while (!inner.empty() && inner.back() == U'#')
								inner.pop_back();
							feature.value = inner;
						}
						return feature;
					}

					struct SMatchLink
					{
						size_t start, end;
						TText text, feature;
					};

					// LINK_REGEX = \[([^\]]+)\]\(([^\)]*)\)
					std::vector<SMatchLink> FindLinks(const TText& s)
					{
						std::vector<SMatchLink> links;
						size_t i = 0;
						while (i < s.size())
						{
							if (s[i] == U'[')
							{
								size_t j = i + 1;
								while (j < s.size() && s[j] != U']')
									++j;
								if (j > i + 1 && j + 1 < s.size() && s[j] == U']' && s[j + 1] == U'(')
								{
									size_t k = j + 2;
									while (k < s.size() && s[k] != U')')
										++k;
									if (k < s.size())
									{
										links.push_back({ i, k + 1, s.substr(i + 1, j - i - 1), s.substr(j + 2, k - j - 2) });
										i = k + 1;
										continue;
									}
								}
							}
							++i;
						}
						return links;
					}
				}

				std::vector<TText> Subtokenize(const TText& word)
				{
					std::vector<TText> out;
					size_t i = 0;
					while (i < word.size())
					{
						const size_t end = MatchSubtoken(word, i);
						if (end > i)
						{
							out.push_back(word.substr(i, end - i));
							i = end;
						}
						else
							++i;   // no alternative matches here: findall skips the character
					}
					return out;
				}

				SMToken MergeTokens(const std::vector<SMToken>& tokens, const std::optional<TText>& unk)
				{
					SMToken merged;
					std::set<double> stresses;
					std::optional<TText> currency;
					std::set<char32_t> flags;
					bool ratingNone = false;
					int minRating = 0;
					bool haveRating = false;
					for (const SMToken& t : tokens)
					{
						if (t.stress)
							stresses.insert(*t.stress);
						if (t.currency && (!currency || *t.currency > *currency))
							currency = t.currency;
						for (char32_t c : t.numFlags)
							flags.insert(c);
						if (!t.rating)
							ratingNone = true;
						else if (!haveRating || *t.rating < minRating)
						{
							minRating = *t.rating;
							haveRating = true;
						}
					}
					if (unk)
					{
						TText phonemes;
						for (const SMToken& t : tokens)
						{
							if (t.prespace && !phonemes.empty() && !IsSpace(phonemes.back()) && t.phonemes && !t.phonemes->empty())
								phonemes += U' ';
							phonemes += t.phonemes ? *t.phonemes : *unk;
						}
						merged.phonemes = phonemes;
					}
					for (size_t i = 0; i + 1 < tokens.size(); ++i)
						merged.text += tokens[i].text + tokens[i].whitespace;
					merged.text += tokens.back().text;
					// tag of the token with the most upper-case weight (the first on ties)
					size_t best = 0, bestWeight = 0;
					for (size_t i = 0; i < tokens.size(); ++i)
					{
						size_t weight = 0;
						for (char32_t c : tokens[i].text)
							weight += TText(1, c) == Lower(TText(1, c)) ? 1 : 2;
						if (i == 0 || weight > bestWeight)
						{
							best = i;
							bestWeight = weight;
						}
					}
					merged.tag = tokens[best].tag;
					merged.whitespace = tokens.back().whitespace;
					merged.isHead = tokens.front().isHead;
					if (stresses.size() == 1)
						merged.stress = *stresses.begin();
					merged.currency = currency;
					for (char32_t c : flags)
						merged.numFlags += c;
					merged.prespace = tokens.front().prespace;
					if (!ratingNone && haveRating)
						merged.rating = minRating;
					return merged;
				}

				CMisakiG2P::CMisakiG2P(std::shared_ptr<const CMisakiLexicon> lexicon, bool british, TFallback fallback, const TText& unk)
					: m_lexicon(std::move(lexicon))
					, m_british(british)
					, m_fallback(std::move(fallback))
					, m_unk(unk)
				{
				}

				namespace
				{
					// G2P.tokenize with the features of preprocess
					std::vector<SMToken> Tokenize(const TText& text, const std::vector<TText>& words, const std::vector<std::pair<size_t, SFeature>>& features)
					{
						std::vector<SToken> spacyTokens = SpacyTokenize(text);
						ShapeTags(spacyTokens);
						std::vector<SMToken> tokens;
						for (const SToken& t : spacyTokens)
						{
							SMToken m;
							m.text = t.text;
							m.tag = t.tag;
							m.whitespace = t.whitespace ? U" " : U"";
							tokens.push_back(m);
						}
						if (features.empty())
							return tokens;

						// spacy Alignment.from_strings: which preprocess word each spaCy token lies in
						// (both cover the same characters once whitespace is removed)
						std::vector<size_t> charWord;
						for (size_t w = 0; w < words.size(); ++w)
						{
							for (char32_t c : words[w])
							{
								if (!IsSpace(c))
									charWord.push_back(w);
							}
						}
						size_t charIndex = 0;
						std::vector<std::vector<size_t>> wordTokens(words.size());
						for (size_t j = 0; j < tokens.size(); ++j)
						{
							std::set<size_t> owners;
							for (char32_t c : tokens[j].text)
							{
								if (IsSpace(c))
									continue;
								if (charIndex < charWord.size())
									owners.insert(charWord[charIndex]);
								++charIndex;
							}
							for (size_t owner : owners)
								wordTokens[owner].push_back(j);
						}
						for (const auto& entry : features)
						{
							const SFeature& f = entry.second;
							if (entry.first >= wordTokens.size())
								continue;
							const std::vector<size_t>& js = wordTokens[entry.first];
							for (size_t i = 0; i < js.size(); ++i)
							{
								SMToken& t = tokens[js[i]];
								if (f.kind == SFeature::Stress)
									t.stress = f.stress;
								else if (f.kind == SFeature::Phonemes)
								{
									t.isHead = i == 0;
									TText ps = f.value;
									while (!ps.empty() && ps[0] == U'/')
										ps.erase(0, 1);
									t.phonemes = i == 0 ? ps : TText();
									t.rating = 5;
								}
								else if (f.kind == SFeature::NumFlags)
								{
									TText flags = f.value;
									while (!flags.empty() && flags[0] == U'#')
										flags.erase(0, 1);
									t.numFlags = flags;
								}
							}
						}
						return tokens;
					}

					struct SWord
					{
						bool isList = false;
						std::vector<SMToken> tokens;
					};

					// G2P.retokenize
					std::vector<SWord> Retokenize(const std::vector<SMToken>& tokens)
					{
						std::vector<SWord> words;
						std::optional<TText> currency;
						for (size_t i = 0; i < tokens.size(); ++i)
						{
							const SMToken& token = tokens[i];
							std::vector<SMToken> ts;
							if (!token.alias && !token.phonemes)
							{
								for (const TText& part : Subtokenize(token.text))
								{
									SMToken t = token;
									t.text = part;
									t.whitespace.clear();
									ts.push_back(t);
								}
							}
							else
								ts.push_back(token);
							if (ts.empty())
								continue;   // (an empty spaCy token never happens)
							ts.back().whitespace = token.whitespace;
							for (size_t j = 0; j < ts.size(); ++j)
							{
								SMToken& t = ts[j];
								if (t.alias || t.phonemes)
								{
								}
								else if (t.tag == "$" && (t.text == U"$" || t.text == U"£" || t.text == U"€"))
								{
									currency = t.text;
									t.phonemes = TText();
									t.rating = 4;
								}
								else if (t.tag == ":" && (t.text == U"-" || t.text == U"–"))
								{
									t.phonemes = TText(U"—");
									t.rating = 3;
								}
								else if (PUNCT_TAGS.count(t.tag) != 0)
								{
									const TText* fixed = PunctTagPhonemes(t.tag);
									if (fixed != nullptr)
										t.phonemes = *fixed;
									else
									{
										TText kept;
										for (char32_t c : t.text)
										{
											if (In(PUNCTS, c))
												kept += c;
										}
										t.phonemes = kept;
									}
									t.rating = 4;
								}
								else if (currency)
								{
									if (t.tag != "CD")
										currency.reset();
									else if (j + 1 == ts.size() && (i + 1 == tokens.size() || tokens[i + 1].tag != "CD"))
										t.currency = currency;
								}
								else if (0 < j && j + 1 < ts.size() && t.text == U"2"
									&& IsAlpha(TText(1, ts[j - 1].text.back()) + TText(1, ts[j + 1].text.front())))
									t.alias = TText(U"to");

								if (t.alias || t.phonemes)
								{
									SWord word;
									word.tokens.push_back(t);
									words.push_back(word);
								}
								else if (!words.empty() && words.back().isList && words.back().tokens.back().whitespace.empty())
								{
									t.isHead = false;
									words.back().tokens.push_back(t);
								}
								else
								{
									SWord word;
									word.isList = t.whitespace.empty();
									word.tokens.push_back(t);
									words.push_back(word);
								}
							}
						}
						for (SWord& word : words)
						{
							if (word.isList && word.tokens.size() == 1)
								word.isList = false;
						}
						return words;
					}

					STokenContext TokenContext(const STokenContext& ctx, const std::optional<TText>& ps, const SMToken& token)
					{
						STokenContext next;
						next.futureVowel = ctx.futureVowel;
						if (ps)
						{
							for (char32_t c : *ps)
							{
								if (In(VOWELS, c) || In(CONSONANTS, c) || In(NON_QUOTE_PUNCTS, c))
								{
									if (In(NON_QUOTE_PUNCTS, c))
										next.futureVowel.reset();
									else
										next.futureVowel = In(VOWELS, c);
									break;
								}
							}
						}
						next.futureTo = IsTo(token);
						return next;
					}

					// G2P.resolve_tokens: tokens of one word (no spaces) that got phonemes separately
					void ResolveTokens(std::vector<SMToken>& tokens)
					{
						TText text;
						for (size_t i = 0; i + 1 < tokens.size(); ++i)
							text += tokens[i].text + tokens[i].whitespace;
						text += tokens.back().text;
						bool prespace = Contains(text, U' ') || Contains(text, U'/');
						if (!prespace)
						{
							std::set<int> kinds;
							for (char32_t c : text)
							{
								if (In(SUBTOKEN_JUNKS, c))
									continue;
								kinds.insert(IsAlpha(c) ? 0 : (IsDigit(c) ? 1 : 2));
							}
							prespace = kinds.size() > 1;
						}
						for (size_t i = 0; i < tokens.size(); ++i)
						{
							SMToken& t = tokens[i];
							if (!t.phonemes)
							{
								if (i == tokens.size() - 1 && t.text.size() == 1 && In(NON_QUOTE_PUNCTS, t.text[0]))
								{
									t.phonemes = t.text;
									t.rating = 3;
								}
								else if (AllIn(t.text, SUBTOKEN_JUNKS))
								{
									t.phonemes = TText();
									t.rating = 3;
								}
							}
							else if (i > 0)
								t.prespace = prespace;
						}
						if (prespace)
							return;
						struct SIndex
						{
							bool primary;
							size_t weight;
							size_t index;
							bool operator<(const SIndex& o) const
							{
								return std::tie(primary, weight, index) < std::tie(o.primary, o.weight, o.index);
							}
						};
						std::vector<SIndex> indices;
						for (size_t i = 0; i < tokens.size(); ++i)
						{
							if (tokens[i].phonemes && !tokens[i].phonemes->empty())
								indices.push_back({ Contains(*tokens[i].phonemes, PRIMARY_STRESS), StressWeight(tokens[i]), i });
						}
						if (indices.size() == 2 && tokens[indices[0].index].text.size() == 1)
						{
							SMToken& t = tokens[indices[1].index];
							t.phonemes = ApplyStress(*t.phonemes, -0.5);
							return;
						}
						size_t primaries = 0;
						for (const SIndex& index : indices)
							primaries += index.primary ? 1 : 0;
						if (indices.size() < 2 || primaries <= (indices.size() + 1) / 2)
							return;
						std::sort(indices.begin(), indices.end());
						indices.resize(indices.size() / 2);
						for (const SIndex& index : indices)
						{
							SMToken& t = tokens[index.index];
							t.phonemes = ApplyStress(*t.phonemes, -0.5);
						}
					}

					bool AllJunk(const TText& s) { return AllIn(s, SUBTOKEN_JUNKS); }
				}

				std::pair<TText, std::vector<SMToken>> CMisakiG2P::operator()(const TText& input) const
				{
					// preprocess
					TText text;
					std::vector<TText> words;
					std::vector<std::pair<size_t, SFeature>> features;
					{
						const TText source = LStrip(input);
						size_t last = 0;
						for (const SMatchLink& link : FindLinks(source))
						{
							const TText before = source.substr(last, link.start - last);
							text += before;
							for (const TText& w : Split(before))
								words.push_back(w);
							const SFeature f = ParseFeature(link.feature);
							if (f.kind != SFeature::None)
								features.emplace_back(words.size(), f);
							text += link.text;
							words.push_back(link.text);
							last = link.end;
						}
						if (last < source.size())
						{
							text += source.substr(last);
							for (const TText& w : Split(source.substr(last)))
								words.push_back(w);
						}
					}

					std::vector<SMToken> tokens = Tokenize(text, words, features);

					// fold_left
					{
						std::vector<SMToken> folded;
						for (const SMToken& t : tokens)
						{
							if (!folded.empty() && !t.isHead)
							{
								const SMToken previous = folded.back();
								folded.back() = MergeTokens({ previous, t }, m_unk);
							}
							else
								folded.push_back(t);
						}
						tokens.swap(folded);
					}

					std::vector<SWord> retokenized = Retokenize(tokens);

					STokenContext ctx;
					for (size_t index = retokenized.size(); index-- > 0;)
					{
						SWord& word = retokenized[index];
						if (!word.isList)
						{
							SMToken& w = word.tokens[0];
							if (!w.phonemes)
							{
								const TPhonemes ps = (*m_lexicon)(w, ctx);
								w.phonemes = ps.first;
								w.rating = ps.second;
							}
							if (!w.phonemes && m_fallback)
							{
								const TPhonemes ps = m_fallback(w);
								w.phonemes = ps.first;
								w.rating = ps.second;
							}
							ctx = TokenContext(ctx, w.phonemes, w);
							continue;
						}

						std::vector<SMToken>& w = word.tokens;
						size_t left = 0, right = w.size();
						bool shouldFallback = false;
						while (left < right)
						{
							bool assigned = false;
							for (size_t k = left; k < right; ++k)
								assigned = assigned || w[k].alias || w[k].phonemes;
							TPhonemes ps{ std::nullopt, std::nullopt };
							SMToken merged;
							if (!assigned)
							{
								merged = MergeTokens(std::vector<SMToken>(w.begin() + std::ptrdiff_t(left), w.begin() + std::ptrdiff_t(right)), std::nullopt);
								ps = (*m_lexicon)(merged, ctx);
							}
							if (ps.first)
							{
								w[left].phonemes = ps.first;
								w[left].rating = ps.second;
								for (size_t k = left + 1; k < right; ++k)
								{
									w[k].phonemes = TText();
									w[k].rating = ps.second;
								}
								ctx = TokenContext(ctx, ps.first, merged);
								right = left;
								left = 0;
							}
							else if (left + 1 < right)
								++left;
							else
							{
								--right;
								SMToken& t = w[right];
								if (!t.phonemes)
								{
									if (AllJunk(t.text))
									{
										t.phonemes = TText();
										t.rating = 3;
									}
									else if (m_fallback)
									{
										shouldFallback = true;
										break;
									}
								}
								left = 0;
							}
						}
						if (shouldFallback)
						{
							const SMToken merged = MergeTokens(w, std::nullopt);
							const TPhonemes ps = m_fallback(merged);
							w[0].phonemes = ps.first;
							w[0].rating = ps.second;
							for (size_t k = 1; k < w.size(); ++k)
							{
								w[k].phonemes = TText();
								w[k].rating = ps.second;
							}
						}
						else
							ResolveTokens(w);
					}

					std::vector<SMToken> result;
					for (const SWord& word : retokenized)
						result.push_back(word.isList ? MergeTokens(word.tokens, m_unk) : word.tokens[0]);
					TText phonemes;
					for (const SMToken& t : result)
						phonemes += (t.phonemes ? *t.phonemes : TText()) + t.whitespace;
					return { phonemes, result };
				}
			}
		}
	}
}
