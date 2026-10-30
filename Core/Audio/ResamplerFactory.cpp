#include "ResamplerFactory.h"
#include "LinearResampler.h"

#ifdef LANGUAGETRAINER_HAVE_SOXR
#include "SoxrResampler.h"
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			IResamplerPtr CreateResampler(uint32_t inputRate, uint32_t outputRate, uint16_t channels, EResamplerQuality quality)
			{
#ifdef LANGUAGETRAINER_HAVE_SOXR
				if (quality == EResamplerQuality::High)
					return IResamplerPtr(new CSoxrResampler(inputRate, outputRate, channels));
#else
				(void)quality;
#endif
				return IResamplerPtr(new CLinearResampler(inputRate, outputRate, channels));
			}

			bool IsHighQualityResamplerAvailable()
			{
#ifdef LANGUAGETRAINER_HAVE_SOXR
				return true;
#else
				return false;
#endif
			}

			std::string GetResamplerName(EResamplerQuality quality)
			{
				return quality == EResamplerQuality::High && IsHighQualityResamplerAvailable() ? "soxr HQ" : "linear";
			}
		}
	}
}
