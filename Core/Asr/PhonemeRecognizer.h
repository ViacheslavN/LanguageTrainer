#pragma once

#include "Core/Common/Cancel.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			// One phone the acoustic model heard, as an espeak-style IPA token.
			struct SRecognizedPhone
			{
				std::string ipa;           // "ð", "eɪ", "tʃ"
				float confidence = 0.0f;   // pooled softmax posterior of its frames, 0..1
				uint32_t firstFrame = 0;   // CTC frames, see SRecognitionResult::frameSeconds
				uint32_t lastFrame = 0;
			};

			typedef std::vector<SRecognizedPhone> TRecognizedPhones;

			struct SRecognitionResult
			{
				TRecognizedPhones phones;
				double frameSeconds = 0.02;       // wav2vec2: 320 samples at 16 kHz
				double durationSeconds = 0.0;     // of the input audio
				double processingSeconds = 0.0;   // inference time, for diagnostics
			};

			enum class EExecutionProvider
			{
				Cpu,
				Cuda,
				DirectML,
				CoreML
			};

			struct SRecognizerConfig
			{
				std::string modelPath;          // wav2vec2 phoneme model exported to ONNX
				std::string vocabularyPath;     // vocab.json: token id -> IPA
				EExecutionProvider provider = EExecutionProvider::Cpu;
				uint32_t threads = 0;           // 0: runtime default
				// Gate for hallucinated insertions: phones below this confidence are dropped
				// (reference INSERTION_CONF_MIN, 0 = keep the plain argmax path).
				float minConfidence = 0.0f;
			};

			// Speech -> phones (wav2vec2 CTC with greedy decoding). Input is the recorder's
			// output: 16 kHz mono float in [-1, 1], silence already trimmed.
			// Blocking; call from a worker thread. One call at a time per instance.
			class IPhonemeRecognizer
			{
			public:
				virtual ~IPhonemeRecognizer() = default;

				static constexpr uint32_t SampleRate = 16000;

				virtual std::string GetModelName() const = 0;

				// Returns an empty result when cancelled. Throws CommonLib::CExcBase on errors.
				virtual SRecognitionResult Recognize(const float* samples, size_t count,
					const common::ICancelToken* cancel = nullptr) = 0;

				// A dummy pass so the first real call is not slow (graph optimisation, allocations).
				virtual void WarmUp() = 0;
			};

			typedef std::shared_ptr<IPhonemeRecognizer> IPhonemeRecognizerPtr;

			class IPhonemeRecognizerFactory
			{
			public:
				virtual ~IPhonemeRecognizerFactory() = default;

				// Execution providers this build and machine support (CPU is always there).
				virtual std::vector<EExecutionProvider> GetAvailableProviders() const = 0;

				// Loads the model (seconds). Throws CommonLib::CExcBase.
				virtual IPhonemeRecognizerPtr CreateRecognizer(const SRecognizerConfig& config) = 0;
			};

			typedef std::shared_ptr<IPhonemeRecognizerFactory> IPhonemeRecognizerFactoryPtr;
		}
	}
}
