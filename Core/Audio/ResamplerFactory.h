#pragma once

#include "Resampler.h"

#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			enum class EResamplerQuality
			{
				High,   // soxr HQ: what librosa.resample uses, required on the scoring path
				Fast    // linear interpolation: playback and previews
			};

			// soxr when the build found it (LANGUAGETRAINER_HAVE_SOXR), otherwise linear.
			// Check GetResamplerName() when the quality matters.
			IResamplerPtr CreateResampler(uint32_t inputRate, uint32_t outputRate, uint16_t channels,
				EResamplerQuality quality = EResamplerQuality::High);

			bool IsHighQualityResamplerAvailable();

			// "soxr HQ" or "linear", for logs and diagnostics.
			std::string GetResamplerName(EResamplerQuality quality);
		}
	}
}
