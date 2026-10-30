#pragma once

#include <memory>
#include <mutex>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace phonetics
		{
			// espeak-ng loaded at run time (LoadLibrary / dlopen) through its C API. Only the
			// five functions used are declared here, so the build needs no espeak-ng header.
			//
			// espeak-ng keeps global state (one data path, one current voice per process), so
			// there is one instance per process: Get() loads it on the first call and later
			// calls must name the same files. Every call is serialized by an internal mutex.
			class CEspeakLibrary
			{
			public:
				// libraryPath: espeak-ng.dll / libespeak-ng.so; dataDir: the folder that CONTAINS
				// espeak-ng-data. UTF-8. Throws CommonLib::CExcBase when loading fails.
				static std::shared_ptr<CEspeakLibrary> Get(const std::string& libraryPath, const std::string& dataDir);

				~CEspeakLibrary();
				CEspeakLibrary(const CEspeakLibrary&) = delete;
				CEspeakLibrary& operator=(const CEspeakLibrary&) = delete;

				const std::string& GetVersion() const { return m_version; }     // "1.52.0"
				const std::string& GetLibraryPath() const { return m_libraryPath; }

				// Throws when espeak-ng has no such voice ("en-us", "es", "de").
				void CheckVoice(const std::string& voice);

				// espeak_TextToPhonemes over the whole text: IPA with 'separator' between the
				// phones of a word and a space between words; the results of espeak's clauses
				// are joined with a space (as the phonemizer package does).
				std::string TextToPhonemes(const std::string& voice, const std::string& utf8Text, char separator = '_');

				// The same with espeakPHONEMES_TIE: no separator, the letters of one phoneme joined
				// by U+0361 ("t͡ʃ"), as phonemizer's tie option (misaki's fallback for Kokoro).
				std::string TextToPhonemesTied(const std::string& voice, const std::string& utf8Text);

			private:
				CEspeakLibrary() = default;
				void Load(const std::string& libraryPath, const std::string& dataDir);
				void SelectVoice(const std::string& voice);   // with m_mutex held
				std::string Convert(const std::string& voice, const std::string& utf8Text, int phonemeMode);

				typedef int (*TInitialize)(int output, int bufferLength, const char* path, int options);
				typedef int (*TSetVoiceByName)(const char* name);
				// espeak_VOICE of speak_lib.h (unchanged since espeak 1.x).
				struct SEspeakVoice
				{
					const char* name;
					const char* languages;
					const char* identifier;
					unsigned char gender;
					unsigned char age;
					unsigned char variant;
					unsigned char xx1;
					int score;
					void* spare;
				};
				typedef int (*TSetVoiceByProperties)(SEspeakVoice* voice);
				typedef const char* (*TTextToPhonemes)(const void** text, int textMode, int phonemeMode);
				typedef const char* (*TInfo)(const char** dataPath);
				typedef int (*TTerminate)();

				void* m_module = nullptr;
				TInitialize m_initialize = nullptr;
				TSetVoiceByName m_setVoiceByName = nullptr;
				TSetVoiceByProperties m_setVoiceByProperties = nullptr;
				TTextToPhonemes m_textToPhonemes = nullptr;
				TInfo m_info = nullptr;
				TTerminate m_terminate = nullptr;

				std::mutex m_mutex;
				std::string m_libraryPath;
				std::string m_dataDir;
				std::string m_version;
				std::string m_currentVoice;
			};

			typedef std::shared_ptr<CEspeakLibrary> CEspeakLibraryPtr;
		}
	}
}
