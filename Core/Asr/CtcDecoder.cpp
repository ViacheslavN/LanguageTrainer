#include "CtcDecoder.h"

#include <cmath>

namespace LanguageTrainer
{
	namespace core
	{
		namespace asr
		{
			void NormalizeWaveform(const float* samples, size_t count, std::vector<float>& out)
			{
				out.resize(count);
				if (count == 0)
					return;

				double sum = 0.0;
				for (size_t i = 0; i < count; ++i)
					sum += samples[i];
				const double mean = sum / double(count);

				double squares = 0.0;
				for (size_t i = 0; i < count; ++i)
				{
					const double d = samples[i] - mean;
					squares += d * d;
				}
				const double variance = squares / double(count);   // numpy var(): population variance
				const double scale = 1.0 / std::sqrt(variance + 1e-7);

				for (size_t i = 0; i < count; ++i)
					out[i] = float((samples[i] - mean) * scale);
			}

			TRecognizedPhones DecodeGreedyCtc(const float* logits, size_t frames, size_t vocabSize,
				const SCtcVocabulary& vocabulary)
			{
				TRecognizedPhones phones;
				if (frames == 0 || vocabSize == 0)
					return phones;

				// Per frame: argmax (first index on ties, as torch) and its softmax probability,
				// which is 1 / sum(exp(l_i - l_max)).
				std::vector<int> frameIds(frames);
				std::vector<float> frameConfidence(frames);
				for (size_t f = 0; f < frames; ++f)
				{
					const float* row = logits + f * vocabSize;
					size_t best = 0;
					for (size_t v = 1; v < vocabSize; ++v)
					{
						if (row[v] > row[best])
							best = v;
					}
					double denominator = 0.0;
					for (size_t v = 0; v < vocabSize; ++v)
						denominator += std::exp(double(row[v]) - double(row[best]));
					frameIds[f] = int(best);
					frameConfidence[f] = float(1.0 / denominator);
				}

				size_t i = 0;
				while (i < frames)
				{
					size_t j = i;
					float confidence = frameConfidence[i];
					while (j + 1 < frames && frameIds[j + 1] == frameIds[i])
					{
						++j;
						if (frameConfidence[j] > confidence)
							confidence = frameConfidence[j];
					}

					const int id = frameIds[i];
					if (id != vocabulary.blankId && id >= 0 && size_t(id) < vocabulary.tokens.size())
					{
						const std::string& token = vocabulary.tokens[size_t(id)];
						if (!token.empty() && token != vocabulary.wordDelimiter)
						{
							SRecognizedPhone phone;
							phone.ipa = token;
							phone.confidence = confidence;
							phone.firstFrame = uint32_t(i);
							phone.lastFrame = uint32_t(j);
							phones.push_back(std::move(phone));
						}
					}
					i = j + 1;
				}
				return phones;
			}
		}
	}
}
