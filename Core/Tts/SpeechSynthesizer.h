#pragma once

#include "Core/Audio/Player.h"
#include "Core/Common/Cancel.h"
#include "Core/Common/Language.h"
#include "Core/Common/Progress.h"

#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace tts
		{
			struct SVoice
			{
				std::string id;            // "af_heart"
				std::string name;          // "Heart (US female)"
				std::string languageCode;  // "en"
				std::string accent;        // "american", "british", "castilian"
			};

			struct SSynthesisOptions
			{
				std::string voiceId;       // empty: the language profile's voice
				float speed = 1.0f;        // 0.5 .. 2.0
			};

			// Text -> speech: the prompt the user repeats and, for the phoneme engine, the
			// "ceiling" reference. Kokoro (English, 24 kHz) and Supertonic (Spanish, 44.1 kHz)
			// in the reference implementation; the clip carries its own format, the player converts it.
			// Blocking; call from a worker thread. One call at a time per instance.
			class ISpeechSynthesizer
			{
			public:
				virtual ~ISpeechSynthesizer() = default;

				virtual std::string GetBackendName() const = 0;
				virtual std::vector<SVoice> GetVoices() const = 0;

				// Returns nullptr when cancelled. Throws CommonLib::CExcBase.
				virtual audio::SAudioClipPtr Synthesize(const std::string& text, const SSynthesisOptions& options,
					const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<ISpeechSynthesizer> ISpeechSynthesizerPtr;

			class ISpeechSynthesizerFactory
			{
			public:
				virtual ~ISpeechSynthesizerFactory() = default;

				// Picks the backend from SLanguageProfile::ttsBackend and loads it (seconds).
				virtual ISpeechSynthesizerPtr CreateSynthesizer(const common::SLanguageProfile& language,
					common::IProgressListener* progress) = 0;
			};

			typedef std::shared_ptr<ISpeechSynthesizerFactory> ISpeechSynthesizerFactoryPtr;
		}
	}
}
