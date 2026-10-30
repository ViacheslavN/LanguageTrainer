#pragma once

#include "AudioTypes.h"

#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Writes interleaved float samples as a 32-bit IEEE float WAV, so the file holds
			// exactly what the recorder produced (Python's soundfile reads it back bit-exact).
			// path is UTF-8. Throws CommonLib::CExcBase on errors.
			void WriteWavFile(const std::string& path, const float* samples, size_t sampleCount, const SAudioFormat& format);
		}
	}
}
