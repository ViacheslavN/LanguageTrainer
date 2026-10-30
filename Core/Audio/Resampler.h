#pragma once

#include "AudioTypes.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Streaming sample-rate converter, mono or interleaved.
			// The reference implementation is libsoxr in HQ mode: librosa.resample uses
			// soxr_hq by default, so matching it keeps scores comparable with the reference implementation.
			// Not thread-safe; one instance per stream, used from a worker thread.
			class IResampler
			{
			public:
				virtual ~IResampler() = default;

				virtual SAudioFormat GetInputFormat() const = 0;
				virtual SAudioFormat GetOutputFormat() const = 0;

				// Converts 'inFrames' input frames and appends the result to 'out'.
				// Returns the number of frames appended (the filter delay means it can be
				// fewer than inFrames * ratio until Flush()).
				virtual size_t Process(const float* in, size_t inFrames, std::vector<float>& out) = 0;

				// Drains the filter at the end of a stream. Appends the remaining frames to 'out'.
				virtual size_t Flush(std::vector<float>& out) = 0;

				// Clears the filter state for a new stream with the same formats.
				virtual void Reset() = 0;
			};

			typedef std::unique_ptr<IResampler> IResamplerPtr;
		}
	}
}
