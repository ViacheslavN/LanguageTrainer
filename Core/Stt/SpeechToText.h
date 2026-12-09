#pragma once

#include "Core/Audio/AudioTypes.h"
#include "Core/Common/Cancel.h"
#include "Core/Common/Progress.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace stt
		{
			struct STranscriptSegment
			{
				double startSeconds = 0.0;
				double endSeconds = 0.0;
				std::string text;
			};

			struct STranscript
			{
				std::string text;                         // the segments joined with spaces
				std::vector<STranscriptSegment> segments;
			};

			struct SSpeechToTextConfig
			{
				std::string modelFile;    // the ggml model (UTF-8 path)
				uint32_t threads = 0;     // 0: automatic
				bool useGpu = false;      // on the graphics card, when the engine can (else, and on a failure, the CPU)
			};

			// Speech -> text. Blocking; one call at a time per instance (later calls wait).
			class ISpeechToText
			{
			public:
				virtual ~ISpeechToText() = default;

				virtual std::string GetBackendName() const = 0;   // "whisper.cpp"

				// 'samples' are mono, 16 kHz (audio::ModelSampleRate), -1..1. 'languageCode' is
				// ISO 639-1 ("en", "cs"); empty: detected. 'progress' gets 0..100.
				// Returns an empty transcript when cancelled or when nothing was said.
				// Throws CommonLib::CExcBase.
				virtual STranscript Transcribe(const std::vector<float>& samples, const std::string& languageCode,
					common::IProgressListener* progress, const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<ISpeechToText> ISpeechToTextPtr;

			class ISpeechToTextFactory
			{
			public:
				virtual ~ISpeechToTextFactory() = default;

				// Loads the model (seconds). Throws CommonLib::CExcBase.
				virtual ISpeechToTextPtr Create(const SSpeechToTextConfig& config) = 0;
			};

			typedef std::shared_ptr<ISpeechToTextFactory> ISpeechToTextFactoryPtr;

			// The whisper.cpp engine; null when the build has no whisper.cpp.
			ISpeechToTextFactoryPtr CreateWhisperFactory();

			// Whisper writes notes about sounds into its text - "[BLANK_AUDIO]", "(music)",
			// "*laughs*" - and repeats spaces: this leaves the words.
			std::string CleanTranscriptText(const std::string& text);
		}
	}
}
