#pragma once

#include "Resampler.h"

struct soxr;

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// libsoxr in HQ mode, float32 interleaved in and out: the same converter and
			// recipe as librosa.resample(res_type="soxr_hq"), so the 16 kHz signal matches
			// what the reference implementation scored. Built only when CMake finds soxr (LANGUAGETRAINER_HAVE_SOXR).
			class CSoxrResampler final : public IResampler
			{
			public:
				CSoxrResampler(uint32_t inputRate, uint32_t outputRate, uint16_t channels);
				~CSoxrResampler() override;

				CSoxrResampler(const CSoxrResampler&) = delete;
				CSoxrResampler& operator=(const CSoxrResampler&) = delete;

				SAudioFormat GetInputFormat() const override;
				SAudioFormat GetOutputFormat() const override;

				size_t Process(const float* in, size_t inFrames, std::vector<float>& out) override;
				size_t Flush(std::vector<float>& out) override;
				void Reset() override;

			private:
				size_t Drain(const float* in, size_t inFrames, std::vector<float>& out);

			private:
				SAudioFormat m_inFormat;
				SAudioFormat m_outFormat;
				soxr* m_soxr = nullptr;
			};
		}
	}
}
