#pragma once

#include <string>

namespace LanguageTrainer
{
	namespace testapp
	{
		// Device choice of the test app. An empty id means "system default".
		// Stored under HKCU\Software\LanguageTrainer\TestAppWTL\Audio.
		struct SAudioSettings
		{
			std::string microphoneId;   // IAudioDeviceDescriptor::GetId(), UTF-8
			std::string speakerId;
			std::string asrModelPath;   // wav2vec2 export folder (tools/export_wav2vec2.py), UTF-8
			std::string asrPhrase;      // the phrase to say, shown as expected phones (UTF-8)
			std::string ttsVoice;       // Kokoro voice ("af_heart"); empty: the default

			// Practice window
			std::string practiceText;   // the practice text (UTF-8); empty: a built-in sample
			std::string practiceVoice;  // empty: af_heart
			double practiceSpeed = 1.0; // prompt playback speed
			bool practicePlayBack = true;   // play the take back before scoring
			bool practiceRandomVoice = false;

			void Load();
			void Save() const;
		};

		// Models dialog: where models are installed and how they are built.
		// Stored under HKCU\Software\LanguageTrainer\TestAppWTL\Models.
		struct SModelSettings
		{
			std::string root;      // models folder (empty: <source tree>\models)
			std::string python;    // python.exe for converting (empty: "python" from PATH)
			std::string seed;      // optional folder with original files (Hugging Face snapshot)

			void Load();
			void Save() const;
		};

		std::wstring Utf8ToWide(const std::string& text);
		std::string WideToUtf8(const std::wstring& text);
	}
}
