#pragma once

#include "Resampler.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Streaming linear-interpolation resampler. Good enough for playback and tests;
			// the scoring path must use the soxr implementation (see Resampler.h), because
			// linear interpolation aliases and would shift scores against the reference implementation.
			// Converts the rate only: input and output have the same channel count.
			class CLinearResampler final : public IResampler
			{
			public:
				CLinearResampler(uint32_t inputRate, uint32_t outputRate, uint16_t channels);

				SAudioFormat GetInputFormat() const override;
				SAudioFormat GetOutputFormat() const override;

				size_t Process(const float* in, size_t inFrames, std::vector<float>& out) override;
				size_t Flush(std::vector<float>& out) override;
				void Reset() override;

			private:
				SAudioFormat m_inFormat;
				SAudioFormat m_outFormat;
				// Output frame k sits at input position k * inRate / outRate, kept as exact
				// integers so long streams do not drift by a frame.
				uint64_t m_outIndex = 0;       // next output frame since Reset()
				uint64_t m_inBase = 0;         // input frames already dropped from m_pending
				std::vector<float> m_pending;  // input not yet fully consumed (interleaved)
			};
		}
	}
}
