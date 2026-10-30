#pragma once

#include "PhonemeRecognizer.h"

#include <cstddef>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			// The wav2vec2 feature extractor's zero-mean / unit-variance normalization
			// (Wav2Vec2FeatureExtractor.zero_mean_unit_var_norm): (x - mean) / sqrt(var + 1e-7).
			void NormalizeWaveform(const float* samples, size_t count, std::vector<float>& out);

			struct SCtcVocabulary
			{
				std::vector<std::string> tokens;   // id -> token
				int blankId = 0;                   // CTC blank, the tokenizer's pad token
				std::string wordDelimiter;         // "|" for the espeak models; never a phone
			};

			// Greedy CTC exactly as the Python reference (_recognize_with_conf): per frame the argmax token
			// and its softmax probability; runs of the same id collapse into one phone whose
			// confidence is the maximum over the run; blank and the word delimiter are dropped.
			// logits: frames x vocab, row-major.
			TRecognizedPhones DecodeGreedyCtc(const float* logits, size_t frames, size_t vocabSize,
				const SCtcVocabulary& vocabulary);
		}
	}
}
