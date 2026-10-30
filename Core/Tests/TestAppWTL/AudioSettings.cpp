#include "AudioSettings.h"

#include <windows.h>

#include <cstdlib>

namespace LanguageTrainer
{
	namespace testapp
	{
		namespace
		{
			const wchar_t* const RegistryKey = L"Software\\LanguageTrainer\\TestAppWTL\\Audio";
			const wchar_t* const MicrophoneValue = L"Microphone";
			const wchar_t* const SpeakerValue = L"Speaker";
			const wchar_t* const AsrModelValue = L"AsrModel";

			std::wstring ReadString(HKEY key, const wchar_t* name)
			{
				DWORD type = 0;
				DWORD size = 0;
				if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || type != REG_SZ || size == 0)
					return std::wstring();

				std::wstring value(size / sizeof(wchar_t), L'\0');
				if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value[0]), &size) != ERROR_SUCCESS)
					return std::wstring();

				value.resize(wcsnlen(value.c_str(), value.size()));
				return value;
			}

			void WriteString(HKEY key, const wchar_t* name, const std::wstring& value)
			{
				RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
					DWORD((value.size() + 1) * sizeof(wchar_t)));
			}
		}

		namespace
		{
			const wchar_t* const ModelsKey = L"Software\\LanguageTrainer\\TestAppWTL\\Models";
		}

		void SModelSettings::Load()
		{
			HKEY key = nullptr;
			if (RegOpenKeyExW(HKEY_CURRENT_USER, ModelsKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
				return;
			root = WideToUtf8(ReadString(key, L"Root"));
			python = WideToUtf8(ReadString(key, L"Python"));
			seed = WideToUtf8(ReadString(key, L"Seed"));
			RegCloseKey(key);
		}

		void SModelSettings::Save() const
		{
			HKEY key = nullptr;
			if (RegCreateKeyExW(HKEY_CURRENT_USER, ModelsKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
				return;
			WriteString(key, L"Root", Utf8ToWide(root));
			WriteString(key, L"Python", Utf8ToWide(python));
			WriteString(key, L"Seed", Utf8ToWide(seed));
			RegCloseKey(key);
		}

		void SAudioSettings::Load()
		{
			HKEY key = nullptr;
			if (RegOpenKeyExW(HKEY_CURRENT_USER, RegistryKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
				return;   // first run: defaults

			microphoneId = WideToUtf8(ReadString(key, MicrophoneValue));
			speakerId = WideToUtf8(ReadString(key, SpeakerValue));
			asrModelPath = WideToUtf8(ReadString(key, AsrModelValue));
			asrPhrase = WideToUtf8(ReadString(key, L"AsrPhrase"));
			ttsVoice = WideToUtf8(ReadString(key, L"TtsVoice"));
			practiceText = WideToUtf8(ReadString(key, L"PracticeText"));
			practiceVoice = WideToUtf8(ReadString(key, L"PracticeVoice"));
			const std::wstring speed = ReadString(key, L"PracticeSpeed");
			if (!speed.empty())
			{
				const double value = std::wcstod(speed.c_str(), nullptr);
				if (value >= 0.5 && value <= 2.0)
					practiceSpeed = value;
			}
			const std::wstring options = ReadString(key, L"PracticeOptions");   // "playback,random" flags as 0/1
			if (options.size() >= 2)
			{
				practicePlayBack = options[0] == L'1';
				practiceRandomVoice = options[1] == L'1';
			}
			RegCloseKey(key);
		}

		void SAudioSettings::Save() const
		{
			HKEY key = nullptr;
			if (RegCreateKeyExW(HKEY_CURRENT_USER, RegistryKey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
				return;

			WriteString(key, MicrophoneValue, Utf8ToWide(microphoneId));
			WriteString(key, SpeakerValue, Utf8ToWide(speakerId));
			WriteString(key, AsrModelValue, Utf8ToWide(asrModelPath));
			WriteString(key, L"AsrPhrase", Utf8ToWide(asrPhrase));
			WriteString(key, L"TtsVoice", Utf8ToWide(ttsVoice));
			WriteString(key, L"PracticeText", Utf8ToWide(practiceText));
			WriteString(key, L"PracticeVoice", Utf8ToWide(practiceVoice));
			WriteString(key, L"PracticeSpeed", std::to_wstring(practiceSpeed));
			WriteString(key, L"PracticeOptions", std::wstring(practicePlayBack ? L"1" : L"0") + (practiceRandomVoice ? L"1" : L"0"));
			RegCloseKey(key);
		}

		std::wstring Utf8ToWide(const std::string& text)
		{
			if (text.empty())
				return std::wstring();
			const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
			std::wstring result(size_t(length), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), &result[0], length);
			return result;
		}

		std::string WideToUtf8(const std::wstring& text)
		{
			if (text.empty())
				return std::string();
			const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
			std::string result(size_t(length), '\0');
			WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), &result[0], length, nullptr, nullptr);
			return result;
		}
	}
}
