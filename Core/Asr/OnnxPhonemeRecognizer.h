#pragma once

#include "PhonemeRecognizer.h"
#include "CtcDecoder.h"

#include "Core/Onnx/OnnxSession.h"

#include <mutex>

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			// What tools/export_wav2vec2.py wrote into model.json, with defaults for a bare
			// model.onnx + vocab.json.
			struct SWav2Vec2ModelInfo
			{
				std::string name;                       // "facebook/wav2vec2-xlsr-53-espeak-cv-ft"
				uint32_t sampleRate = 16000;
				uint32_t frameStride = 320;             // samples per CTC frame
				bool doNormalize = true;
				std::string inputName = "input_values";
				std::string outputName = "logits";
			};

			// wav2vec2 CTC phoneme model on ONNX Runtime. SRecognizerConfig::modelPath is the
			// export directory (model.onnx, vocab.json, model.json) or the .onnx file itself;
			// vocabularyPath overrides <dir>/vocab.json.
			class COnnxPhonemeRecognizer final : public IPhonemeRecognizer
			{
			public:
				explicit COnnxPhonemeRecognizer(const SRecognizerConfig& config);

				std::string GetModelName() const override;
				SRecognitionResult Recognize(const float* samples, size_t count,
					const common::ICancelToken* cancel = nullptr) override;
				void WarmUp() override;

				const SWav2Vec2ModelInfo& GetModelInfo() const { return m_info; }
				const SCtcVocabulary& GetVocabulary() const { return m_vocabulary; }
				const std::string& GetProviderNote() const { return m_session->GetProviderNote(); }

				// Below this the convolutional front end produces no frame (one 25 ms window).
				static constexpr size_t MinSamples = 400;

			private:
				SRecognizerConfig m_config;
				SWav2Vec2ModelInfo m_info;
				SCtcVocabulary m_vocabulary;
				onnx::COnnxSessionPtr m_session;
				std::mutex m_runMutex;                  // "one call at a time" made safe
				std::vector<float> m_normalized;
			};
		}
	}
}
