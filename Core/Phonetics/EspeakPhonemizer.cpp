#include "EspeakPhonemizer.h"
#include "IpaText.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			namespace
			{
				// UTF-8 code point at 'pos' (advances it), invalid bytes one by one.
				char32_t Next(const std::string& text, size_t& pos)
				{
					const unsigned char c = static_cast<unsigned char>(text[pos]);
					size_t count = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
					if (pos + count > text.size())
						count = 1;
					char32_t value = count == 1 ? c : count == 2 ? (c & 0x1F) : count == 3 ? (c & 0x0F) : (c & 0x07);
					for (size_t i = 1; i < count; ++i)
						value = (value << 6) | (static_cast<unsigned char>(text[pos + i]) & 0x3F);
					pos += count;
					return value;
				}

				// The phonemizer package's default punctuation marks.
				bool IsPunctuationMark(char32_t c)
				{
					switch (c)
					{
					case U';': case U':': case U',': case U'.': case U'!': case U'?':
					case 0x00A1: case 0x00BF:   // ¡ ¿
					case 0x2014: case 0x2026:   // — …
					case U'"': case 0x00AB: case 0x00BB: case 0x201C: case 0x201D:   // " « » “ ”
					case U'(': case U')': case U'{': case U'}': case U'[': case U']':
						return true;
					default:
						return false;
					}
				}

				// Stress marks the calibration drops: ˈ ˌ ' -
				bool IsStressMark(char32_t c)
				{
					return c == 0x02C8 || c == 0x02CC || c == U'\'' || c == U'-';
				}

				// re.sub(r'(\s*[marks]+\s*)+', ' ', text).strip(): a run of marks, with the
				// whitespace before, between and after them, becomes one space.
				std::string RemovePunctuation(const std::string& text)
				{
					auto skipSpaces = [&text](size_t pos)
					{
						while (pos < text.size())
						{
							size_t next = pos;
							if (!IsUnicodeSpace(Next(text, next)))
								break;
							pos = next;
						}
						return pos;
					};
					auto skipMarks = [&text](size_t pos)
					{
						while (pos < text.size())
						{
							size_t next = pos;
							if (!IsPunctuationMark(Next(text, next)))
								break;
							pos = next;
						}
						return pos;
					};

					std::string out;
					size_t pos = 0;
					while (pos < text.size())
					{
						const size_t afterSpaces = skipSpaces(pos);
						const size_t afterMarks = skipMarks(afterSpaces);
						if (afterMarks == afterSpaces)
						{
							// no mark starts here: copy one code point
							const size_t start = pos;
							Next(text, pos);
							out.append(text, start, pos - start);
							continue;
						}
						size_t end = afterMarks;
						for (;;)
						{
							const size_t spaces = skipSpaces(end);
							const size_t marks = skipMarks(spaces);
							if (marks == spaces)
							{
								end = spaces;   // the last group's trailing whitespace
								break;
							}
							end = marks;
						}
						out += ' ';
						pos = end;
					}
					return StripWhitespace(out);
				}

				// Python str.replace(old, new): left to right, non-overlapping.
				std::string ReplaceAll(const std::string& text, const std::string& from, const std::string& to)
				{
					std::string out;
					size_t pos = 0;
					while (true)
					{
						const size_t found = text.find(from, pos);
						if (found == std::string::npos)
						{
							out.append(text, pos, std::string::npos);
							return out;
						}
						out.append(text, pos, found - pos);
						out += to;
						pos = found + from.size();
					}
				}

				// The espeak backend's line post-processing (strip = true, with_stress = false,
				// phone separator ' ', word separator '').
				std::string PostprocessLine(const std::string& raw)
				{
					std::string line = StripWhitespace(raw);
					line = ReplaceAll(line, "\n", " ");
					line = ReplaceAll(line, "  ", " ");

					std::string collapsed;   // '_+' -> '_'
					for (char c : line)
					{
						if (c == '_' && !collapsed.empty() && collapsed.back() == '_')
							continue;
						collapsed += c;
					}
					line = ReplaceAll(collapsed, "_ ", " ");
					if (line.empty())
						return std::string();

					std::string out;
					size_t start = 0;
					while (start <= line.size())
					{
						size_t end = line.find(' ', start);
						if (end == std::string::npos)
							end = line.size();
						const std::string word = StripWhitespace(line.substr(start, end - start));

						std::string cleaned;   // stress marks removed, '_' -> ' '
						size_t pos = 0;
						while (pos < word.size())
						{
							const size_t from = pos;
							const char32_t c = Next(word, pos);
							if (IsStressMark(c))
								continue;
							if (c == U'_')
								cleaned += ' ';
							else
								cleaned.append(word, from, pos - from);
						}
						out += cleaned;   // word separator '' - words of one token are concatenated
						start = end + 1;
					}
					return out;
				}
			}

			CEspeakPhonemizer::CEspeakPhonemizer(CEspeakLibraryPtr library, const std::string& voice)
				: m_library(std::move(library))
				, m_voice(voice)
			{
				if (!m_library)
					throw CommonLib::CExcBase("EspeakPhonemizer: no espeak-ng library");
				m_library->CheckVoice(m_voice);
			}

			std::string CEspeakPhonemizer::PhonemizeToken(const std::string& token)
			{
				const std::string text = RemovePunctuation(token);
				if (text.empty())
					return std::string();
				return PostprocessLine(m_library->TextToPhonemes(m_voice, text, '_'));
			}

			TWordPhonemes CEspeakPhonemizer::Phonemize(const std::string& text)
			{
				TWordPhonemes words;
				for (const std::string& token : SplitOnWhitespace(text))
				{
					SWordPhonemes word;
					word.word = token;
					word.ipa = PhonemizeToken(token);
					word.phones = NormalizePhones(TokenizeIpa(word.ipa));
					words.push_back(std::move(word));
				}
				return words;
			}

			namespace
			{
				class CEspeakPhonemizerFactory final : public IPhonemizerFactory
				{
				public:
					explicit CEspeakPhonemizerFactory(const SEspeakConfig& config)
					{
						const std::filesystem::path exeDir = std::filesystem::u8path(GetExecutableDirectory());
#ifdef _WIN32
						const char* const libraryName = "espeak-ng.dll";
#elif defined(__APPLE__)
						const char* const libraryName = "libespeak-ng.dylib";
#else
						const char* const libraryName = "libespeak-ng.so";
#endif
						const std::string libraryPath = config.libraryPath.empty() ? (exeDir / libraryName).u8string() : config.libraryPath;
						const std::string dataDir = config.dataDir.empty() ? exeDir.u8string() : config.dataDir;
						m_library = CEspeakLibrary::Get(libraryPath, dataDir);
					}

					IPhonemizerPtr CreatePhonemizer(const std::string& espeakVoice) override
					{
						return std::make_shared<CEspeakPhonemizer>(m_library, espeakVoice);
					}

				private:
					CEspeakLibraryPtr m_library;
				};
			}

			IPhonemizerFactoryPtr CreateEspeakPhonemizerFactory(const SEspeakConfig& config)
			{
				return std::make_shared<CEspeakPhonemizerFactory>(config);
			}

			std::string GetExecutableDirectory()
			{
#ifdef _WIN32
				std::wstring path(MAX_PATH, L'\0');
				for (;;)
				{
					const DWORD length = ::GetModuleFileNameW(nullptr, &path[0], DWORD(path.size()));
					if (length == 0)
						return std::string();
					if (length < path.size())
					{
						path.resize(length);
						break;
					}
					path.resize(path.size() * 2);
				}
				return std::filesystem::path(path).parent_path().u8string();
#else
				std::error_code ec;
				const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
				return ec ? std::string(".") : self.parent_path().u8string();
#endif
			}
		}
	}
}
