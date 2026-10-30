#include "KokoroText.h"
#include "EspeakFallback.h"

#include "Core/Phonetics/EspeakLibrary.h"

#include <filesystem>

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
					const size_t MaxPhonemes = 510;

					TText TokensToPhonemes(const std::vector<SMToken>& tokens, size_t count)
					{
						TText ps;
						for (size_t i = 0; i < count; ++i)
							ps += (tokens[i].phonemes ? *tokens[i].phonemes : TText()) + (tokens[i].whitespace.empty() ? U"" : U" ");
						return Strip(ps);
					}

					TText TokensToText(const std::vector<SMToken>& tokens, size_t count)
					{
						TText text;
						for (size_t i = 0; i < count; ++i)
							text += tokens[i].text + tokens[i].whitespace;
						return Strip(text);
					}

					// KPipeline.waterfall_last: where to cut a chunk that would run past 510
					size_t WaterfallLast(const std::vector<SMToken>& tokens, size_t nextCount)
					{
						static const TText waterfall[] = { U"!.?…", U":;", U",—" };
						static const TText bumps[] = { U")", U"”" };
						for (const TText& marks : waterfall)
						{
							size_t z = tokens.size();
							for (size_t i = tokens.size(); i-- > 0;)
							{
								const std::optional<TText>& ps = tokens[i].phonemes;
								if (ps && ps->size() == 1 && marks.find((*ps)[0]) != TText::npos)
								{
									z = i;
									break;
								}
							}
							if (z == tokens.size())
								continue;
							++z;
							if (z < tokens.size() && tokens[z].phonemes && (*tokens[z].phonemes == bumps[0] || *tokens[z].phonemes == bumps[1]))
								++z;
							if (int64_t(nextCount) - int64_t(TokensToPhonemes(tokens, z).size()) <= int64_t(MaxPhonemes))
								return z;
						}
						return tokens.size();
					}

					void Emit(const std::vector<SMToken>& tokens, size_t count, std::vector<SKokoroChunk>& chunks)
					{
						TText ps = TokensToPhonemes(tokens, count);
						if (ps.empty())
							return;
						if (ps.size() > MaxPhonemes)
							ps.resize(MaxPhonemes);   // the reference truncates too
						SKokoroChunk chunk;
						chunk.graphemes = ToUtf8(TokensToText(tokens, count));
						chunk.phonemes = ToUtf8(ps);
						chunk.phonemeCount = ps.size();
						chunks.push_back(chunk);
					}
				}

				std::string DefaultMisakiDataDir()
				{
					return (std::filesystem::u8path(phonetics::GetExecutableDirectory()) / "misaki-data").u8string();
				}

				CKokoroEnglishFrontEnd::CKokoroEnglishFrontEnd(bool british, const std::string& misakiDataDir, const phonetics::SEspeakConfig& espeak)
					: m_british(british)
				{
					auto lexicon = std::make_shared<CMisakiLexicon>(misakiDataDir.empty() ? DefaultMisakiDataDir() : misakiDataDir, british);
					const std::string exeDir = phonetics::GetExecutableDirectory();
#ifdef _WIN32
					const std::string library = espeak.libraryPath.empty() ? (std::filesystem::u8path(exeDir) / "espeak-ng.dll").u8string() : espeak.libraryPath;
#else
					const std::string library = espeak.libraryPath.empty() ? (std::filesystem::u8path(exeDir) / "libespeak-ng.so").u8string() : espeak.libraryPath;
#endif
					const std::string data = espeak.dataDir.empty() ? exeDir : espeak.dataDir;
					auto fallback = std::make_shared<CEspeakFallback>(phonetics::CEspeakLibrary::Get(library, data), british);
					m_g2p.reset(new CMisakiG2P(lexicon, british, [fallback](const SMToken& token) { return (*fallback)(token); }, TText()));
				}

				std::string CKokoroEnglishFrontEnd::G2P(const std::string& utf8Line) const
				{
					return ToUtf8((*m_g2p)(FromUtf8(utf8Line)).first);
				}

				std::vector<SKokoroChunk> CKokoroEnglishFrontEnd::Phonemize(const std::string& utf8Text) const
				{
					std::vector<SKokoroChunk> chunks;
					// TTSManager.synthesize: " ".join(text.split()) - so no newlines are left for
					// KPipeline's r'\n+' split
					const TText text = Join(Split(FromUtf8(utf8Text)), U" ");
					if (text.empty())
						return chunks;

					std::vector<SMToken> tokens = (*m_g2p)(text).second;

					// KPipeline.en_tokenize
					std::vector<SMToken> tks;
					size_t pcount = 0;
					for (SMToken& t : tokens)
					{
						t.phonemes = t.phonemes ? Replace(*t.phonemes, U"ɾ", U"T") : TText();
						TText nextPs = *t.phonemes + (t.whitespace.empty() ? U"" : U" ");
						TText trimmed = nextPs;
						while (!trimmed.empty() && IsSpace(trimmed.back()))
							trimmed.pop_back();
						const size_t nextPcount = pcount + trimmed.size();
						if (nextPcount > MaxPhonemes)
						{
							const size_t z = WaterfallLast(tks, nextPcount);
							Emit(tks, z, chunks);
							tks.erase(tks.begin(), tks.begin() + std::ptrdiff_t(z));
							pcount = TokensToPhonemes(tks, tks.size()).size();
							if (tks.empty())
								nextPs = LStrip(nextPs);
						}
						tks.push_back(t);
						pcount += nextPs.size();
					}
					if (!tks.empty())
						Emit(tks, tks.size(), chunks);
					return chunks;
				}
			}
		}
	}
}
