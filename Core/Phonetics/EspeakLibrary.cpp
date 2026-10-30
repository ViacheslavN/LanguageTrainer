#include "EspeakLibrary.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <filesystem>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			namespace
			{
				// speak_lib.h constants (espeak-ng 1.52)
				const int AudioOutputSynchronous = 0x02;
				const int InitializeDontExit = 0x8000;   // report errors instead of calling exit()
				const int CharsUtf8 = 1;
				const int PhonemesIpa = 0x02;

				std::mutex& InstanceMutex()
				{
					static std::mutex mutex;
					return mutex;
				}

				std::weak_ptr<CEspeakLibrary>& Instance()
				{
					static std::weak_ptr<CEspeakLibrary> instance;
					return instance;
				}

#ifdef _WIN32
				std::wstring Widen(const std::string& text)
				{
					if (text.empty())
						return std::wstring();
					const int length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
					std::wstring result(size_t(length), L'\0');
					::MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), &result[0], length);
					return result;
				}

				// espeak-ng opens its data with narrow (ANSI) file functions. The 8.3 short name
				// of the folder is plain ASCII, so a path with any characters works.
				std::string NarrowPathForEspeak(const std::string& utf8)
				{
					const std::wstring wide = Widen(utf8);
					std::wstring path = wide;
					const DWORD size = ::GetShortPathNameW(wide.c_str(), nullptr, 0);
					if (size > 0)
					{
						std::wstring shortPath(size, L'\0');
						const DWORD got = ::GetShortPathNameW(wide.c_str(), &shortPath[0], size);
						if (got > 0 && got < size)
						{
							shortPath.resize(got);
							path = shortPath;
						}
					}
					const int length = ::WideCharToMultiByte(CP_ACP, 0, path.c_str(), int(path.size()), nullptr, 0, nullptr, nullptr);
					std::string result(size_t(length), '\0');
					::WideCharToMultiByte(CP_ACP, 0, path.c_str(), int(path.size()), &result[0], length, nullptr, nullptr);
					return result;
				}
#endif

				void* Symbol(void* module, const char* name)
				{
#ifdef _WIN32
					return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(module), name));
#else
					return ::dlsym(module, name);
#endif
				}
			}

			CEspeakLibraryPtr CEspeakLibrary::Get(const std::string& libraryPath, const std::string& dataDir)
			{
				std::lock_guard<std::mutex> lock(InstanceMutex());
				CEspeakLibraryPtr existing = Instance().lock();
				if (existing)
				{
					std::error_code ec;
					const bool sameLibrary = std::filesystem::equivalent(std::filesystem::u8path(existing->m_libraryPath), std::filesystem::u8path(libraryPath), ec);
					const bool sameData = std::filesystem::equivalent(std::filesystem::u8path(existing->m_dataDir), std::filesystem::u8path(dataDir), ec);
					if (!sameLibrary || !sameData)
						throw CommonLib::CExcBase("espeak-ng is already loaded from '{0}' (data '{1}'); one process can use one copy",
							existing->m_libraryPath, existing->m_dataDir);
					return existing;
				}

				CEspeakLibraryPtr library(new CEspeakLibrary());
				library->Load(libraryPath, dataDir);
				Instance() = library;
				return library;
			}

			void CEspeakLibrary::Load(const std::string& libraryPath, const std::string& dataDir)
			{
				m_libraryPath = libraryPath;
				m_dataDir = dataDir;

				std::error_code ec;
				if (!std::filesystem::is_regular_file(std::filesystem::u8path(libraryPath), ec))
					throw CommonLib::CExcBase("espeak-ng: library '{0}' does not exist", libraryPath);
				if (!std::filesystem::is_directory(std::filesystem::u8path(dataDir) / "espeak-ng-data", ec))
					throw CommonLib::CExcBase("espeak-ng: '{0}' has no espeak-ng-data folder", dataDir);

#ifdef _WIN32
				m_module = ::LoadLibraryExW(Widen(libraryPath).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
				if (m_module == nullptr)
					throw CommonLib::CExcBase("espeak-ng: cannot load '{0}' (error {1})", libraryPath, uint32_t(::GetLastError()));
#else
				m_module = ::dlopen(libraryPath.c_str(), RTLD_NOW | RTLD_LOCAL);
				if (m_module == nullptr)
				{
					const char* error = ::dlerror();
					throw CommonLib::CExcBase("espeak-ng: cannot load '{0}': {1}", libraryPath, std::string(error ? error : "unknown error"));
				}
#endif
				m_initialize = reinterpret_cast<TInitialize>(Symbol(m_module, "espeak_Initialize"));
				m_setVoiceByName = reinterpret_cast<TSetVoiceByName>(Symbol(m_module, "espeak_SetVoiceByName"));
				m_setVoiceByProperties = reinterpret_cast<TSetVoiceByProperties>(Symbol(m_module, "espeak_SetVoiceByProperties"));
				m_textToPhonemes = reinterpret_cast<TTextToPhonemes>(Symbol(m_module, "espeak_TextToPhonemes"));
				m_info = reinterpret_cast<TInfo>(Symbol(m_module, "espeak_Info"));
				m_terminate = reinterpret_cast<TTerminate>(Symbol(m_module, "espeak_Terminate"));
				if (!m_initialize || !m_setVoiceByName || !m_textToPhonemes || !m_info)
					throw CommonLib::CExcBase("espeak-ng: '{0}' lacks the espeak_* functions (not an espeak-ng library?)", libraryPath);

#ifdef _WIN32
				const std::string path = NarrowPathForEspeak(dataDir);
#else
				const std::string path = dataDir;
#endif
				// As the phonemizer package does: synchronous output, default buffer.
				if (m_initialize(AudioOutputSynchronous, 0, path.c_str(), InitializeDontExit) <= 0)
					throw CommonLib::CExcBase("espeak-ng: cannot initialize with the data in '{0}'", dataDir);

				const char* version = m_info(nullptr);
				m_version = version != nullptr ? version : "";
				// espeak_Info gives "1.52.0" or "1.52.0  2024-..." in some builds: keep the number.
				const size_t space = m_version.find(' ');
				if (space != std::string::npos)
					m_version.resize(space);
			}

			CEspeakLibrary::~CEspeakLibrary()
			{
				if (m_module == nullptr)
					return;
				if (m_terminate)
					m_terminate();
#ifdef _WIN32
				::FreeLibrary(static_cast<HMODULE>(m_module));
#else
				::dlclose(m_module);
#endif
			}

			void CEspeakLibrary::SelectVoice(const std::string& voice)
			{
				if (voice == m_currentVoice)
					return;
				// A voice file name ("en-us"), else a language: espeak-ng 1.52 names the British
				// voice "en" but lists it for language "en-gb" (as phonemizer selects it).
				bool selected = m_setVoiceByName(voice.c_str()) == 0;
				if (!selected && m_setVoiceByProperties != nullptr)
				{
					SEspeakVoice properties = {};
					properties.languages = voice.c_str();
					selected = m_setVoiceByProperties(&properties) == 0;
				}
				if (!selected)
					throw CommonLib::CExcBase("espeak-ng has no voice '{0}'", voice);
				m_currentVoice = voice;
			}

			void CEspeakLibrary::CheckVoice(const std::string& voice)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				SelectVoice(voice);
			}

			std::string CEspeakLibrary::TextToPhonemes(const std::string& voice, const std::string& utf8Text, char separator)
			{
				return Convert(voice, utf8Text, (int(static_cast<unsigned char>(separator)) << 8) | PhonemesIpa);
			}

			std::string CEspeakLibrary::TextToPhonemesTied(const std::string& voice, const std::string& utf8Text)
			{
				const int PhonemesTie = 0x80;     // espeakPHONEMES_TIE
				const int TieCharacter = 0x0361;  // COMBINING DOUBLE INVERTED BREVE
				return Convert(voice, utf8Text, PhonemesIpa | PhonemesTie | (TieCharacter << 8));
			}

			std::string CEspeakLibrary::Convert(const std::string& voice, const std::string& utf8Text, int phonemeMode)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				SelectVoice(voice);

				std::string result;
				if (utf8Text.empty())
					return result;
				const std::string text = utf8Text;   // espeak reads it in place, clause by clause
				const void* pointer = text.c_str();
				while (pointer != nullptr)
				{
					const void* before = pointer;
					const char* phonemes = m_textToPhonemes(&pointer, CharsUtf8, phonemeMode);
					if (pointer == before)
						break;   // espeak made no progress (never expected; avoids looping)
					if (phonemes != nullptr && *phonemes != '\0')
					{
						if (!result.empty())
							result += ' ';
						result += phonemes;
					}
				}
				return result;
			}
		}
	}
}
