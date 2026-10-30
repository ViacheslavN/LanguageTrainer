// misaki/espeak.py EspeakFallback (Apache-2.0, hexgrad) on top of the phonemizer package's
// espeak backend behaviour (GPL-3.0 phonemizer is not linked: its documented processing
// steps are reproduced on our espeak-ng wrapper).

#include "EspeakFallback.h"

#include <algorithm>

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
					const TText MARKS = U";:,.!?¡¿—…\"«»“”(){}[]";   // phonemizer default marks

					bool IsMark(char32_t c) { return MARKS.find(c) != TText::npos; }

					struct SMark
					{
						TText mark;
						char position;   // 'B'egin, 'E'nd, 'I'nside, 'A'll
					};

					// Punctuation._preserve_line for one line: chunks between the marks
					std::vector<TText> Preserve(const TText& line, std::vector<SMark>& marks)
					{
						// _marks_re = (\s*[marks]+\s*)+ : maximal runs of spaces and marks that hold a mark
						struct SSpan { size_t start, end; };
						std::vector<SSpan> matches;
						size_t i = 0;
						while (i < line.size())
						{
							if (IsSpace(line[i]) || IsMark(line[i]))
							{
								size_t j = i;
								bool hasMark = false;
								while (j < line.size() && (IsSpace(line[j]) || IsMark(line[j])))
								{
									hasMark = hasMark || IsMark(line[j]);
									++j;
								}
								if (hasMark)
								{
									// the run starts at the first character from which a mark follows
									// after spaces only - i.e. at i itself
									matches.push_back({ i, j });
									i = j;
									continue;
								}
								i = j;
								continue;
							}
							++i;
						}
						if (matches.empty())
							return { line };
						if (matches.size() == 1 && matches[0].start == 0 && matches[0].end == line.size())
						{
							marks.push_back({ line, 'A' });
							return {};
						}
						std::vector<SMark> lineMarks;
						for (size_t m = 0; m < matches.size(); ++m)
						{
							const TText text = line.substr(matches[m].start, matches[m].end - matches[m].start);
							char position = 'I';
							if (m == 0 && StartsWith(line, text))
								position = 'B';
							else if (m == matches.size() - 1 && EndsWith(line, text))
								position = 'E';
							lineMarks.push_back({ text, position });
						}
						std::vector<TText> preserved;
						TText rest = line;
						for (const SMark& mark : lineMarks)
						{
							const size_t at = rest.find(mark.mark);
							preserved.push_back(rest.substr(0, at));
							rest = at == TText::npos ? TText() : rest.substr(at + mark.mark.size());
						}
						preserved.push_back(rest);
						marks.insert(marks.end(), lineMarks.begin(), lineMarks.end());
						return preserved;
					}

					// Punctuation.restore for one line, word separator " ", strip False
					std::optional<TText> Restore(std::vector<TText> text, std::vector<SMark> marks)
					{
						const TText sep = U" ";
						std::vector<TText> out;
						while (!text.empty() || !marks.empty())
						{
							if (marks.empty())
							{
								for (TText line : text)
								{
									if (!EndsWith(line, sep))
										line += sep;
									out.push_back(line);
								}
								text.clear();
							}
							else if (text.empty())
							{
								TText joined;
								for (const SMark& m : marks)
									joined += m.mark;
								out.push_back(joined);   // spaces -> sep (" ") leaves it as it is
								marks.clear();
							}
							else
							{
								// every mark belongs to line 0 here (one input line)
								const SMark mark = marks.front();
								marks.erase(marks.begin());
								if (EndsWith(text[0], sep))
									text[0] = text[0].substr(0, text[0].size() - sep.size());
								if (mark.position == 'B')
									text[0] = mark.mark + text[0];
								else if (mark.position == 'E')
								{
									out.push_back(text[0] + mark.mark + (EndsWith(mark.mark, sep) ? TText() : sep));
									text.erase(text.begin());
								}
								else if (mark.position == 'A')
									out.push_back(mark.mark + (EndsWith(mark.mark, sep) ? TText() : sep));
								else if (text.size() == 1)
									text[0] = text[0] + mark.mark;
								else
								{
									const TText first = text[0];
									text.erase(text.begin());
									text[0] = first + mark.mark + text[0];
								}
							}
						}
						if (out.empty())
							return std::nullopt;
						return out[0];
					}

					TText CollapseRuns(const TText& s, char32_t c)
					{
						TText out;
						for (char32_t x : s)
						{
							if (x == c && !out.empty() && out.back() == c)
								continue;
							out += x;
						}
						return out;
					}

					const std::vector<std::pair<TText, TText>>& E2M()
					{
						// misaki EspeakFallback.E2M, sorted by key length (longest first, stable)
						static const std::vector<std::pair<TText, TText>> table = []()
						{
							std::vector<std::pair<TText, TText>> items = {
								{ U"ʔˌn̩", U"tn" }, { U"ʔn̩", U"tn" }, { U"ʔn", U"tn" }, { U"ʔ", U"t" },
								{ U"a^ɪ", U"I" }, { U"a^ʊ", U"W" },
								{ U"d^ʒ", U"ʤ" },
								{ U"e^ɪ", U"A" }, { U"e", U"A" },
								{ U"t^ʃ", U"ʧ" },
								{ U"ɔ^ɪ", U"Y" },
								{ U"ə^l", U"ᵊl" },
								{ U"ʲo", U"jo" }, { U"ʲə", U"jə" }, { U"ʲ", U"" },
								{ U"ɚ", U"əɹ" },
								{ U"r", U"ɹ" },
								{ U"x", U"k" }, { U"ç", U"k" },
								{ U"ɐ", U"ə" },
								{ U"ɬ", U"l" },
								{ U"̃", U"" },
							};
							std::stable_sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
							return items;
						}();
						return table;
					}
				}

				CEspeakFallback::CEspeakFallback(phonetics::CEspeakLibraryPtr espeak, bool british)
					: m_espeak(std::move(espeak))
					, m_british(british)
					, m_voice(british ? "en" : "en-us")   // espeak-ng's en-gb voice is the file "en" (gmw/en)
				{
				}

				std::optional<TText> CEspeakFallback::Phonemize(const TText& text) const
				{
					std::vector<SMark> marks;
					std::vector<TText> chunks;
					for (const TText& chunk : Preserve(text, marks))
					{
						if (!chunk.empty())
							chunks.push_back(chunk);
					}
					std::vector<TText> phonemized;
					for (const TText& chunk : chunks)
					{
						// EspeakBackend._postprocess_line
						TText line = Strip(FromUtf8(m_espeak->TextToPhonemesTied(m_voice, ToUtf8(chunk))));
						line = Replace(Replace(line, U"\n", U" "), U"  ", U" ");
						line = CollapseRuns(line, U'_');
						line = Replace(line, U"_ ", U" ");
						TText out;
						if (!line.empty())
						{
							for (const TText& word : Split(line, U" "))
								out += Replace(Strip(word), U"͡", U"^") + U" ";
						}
						phonemized.push_back(out);
					}
					return Restore(phonemized, marks);
				}

				TPhonemes CEspeakFallback::operator()(const SMToken& token) const
				{
					const std::optional<TText> phonemized = Phonemize(token.text);
					if (!phonemized)
						return { std::nullopt, std::nullopt };
					TText ps = Strip(*phonemized);
					for (const auto& rule : E2M())
						ps = Replace(ps, rule.first, rule.second);
					// re.sub(r'(\S)̩', r'ᵊ\1', ps).replace(chr(809), '')
					TText syllabic;
					for (size_t i = 0; i < ps.size(); ++i)
					{
						if (i + 1 < ps.size() && ps[i + 1] == U'̩' && !IsSpace(ps[i]))
						{
							syllabic += U'ᵊ';
							syllabic += ps[i];
							++i;
						}
						else
							syllabic += ps[i];
					}
					ps = Replace(syllabic, U"̩", U"");
					if (m_british)
					{
						ps = Replace(ps, U"e^ə", U"ɛː");
						ps = Replace(ps, U"iə", U"ɪə");
						ps = Replace(ps, U"ə^ʊ", U"Q");
					}
					else
					{
						ps = Replace(ps, U"o^ʊ", U"O");
						ps = Replace(ps, U"ɜːɹ", U"ɜɹ");
						ps = Replace(ps, U"ɜː", U"ɜɹ");
						ps = Replace(ps, U"ɪə", U"iə");
						ps = Replace(ps, U"ː", U"");
					}
					ps = Replace(ps, U"o", U"ɔ");   // for espeak < 1.52
					return { Replace(ps, U"^", U""), 2 };
				}
			}
		}
	}
}
