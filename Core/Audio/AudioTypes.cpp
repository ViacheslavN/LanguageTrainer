#include "AudioTypes.h"

#include <cmath>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			bool SAudioFormat::IsValid() const
			{
				return sampleRate > 0 && channels > 0;
			}

			size_t SAudioFormat::SamplesFromFrames(size_t frames) const
			{
				return frames * channels;
			}

			size_t SAudioFormat::FramesFromSamples(size_t samples) const
			{
				return channels != 0 ? samples / channels : 0;
			}

			double SAudioFormat::SecondsFromFrames(size_t frames) const
			{
				return sampleRate != 0 ? double(frames) / double(sampleRate) : 0.0;
			}

			size_t SAudioFormat::FramesFromMilliseconds(uint32_t ms) const
			{
				return size_t((uint64_t(sampleRate) * ms) / 1000);
			}

			std::string SAudioFormat::ToString() const
			{
				return std::to_string(sampleRate) + " Hz, " + std::to_string(channels) + (channels == 1 ? " channel" : " channels");
			}

			bool SAudioFormat::operator==(const SAudioFormat& other) const
			{
				return sampleRate == other.sampleRate && channels == other.channels;
			}

			bool SAudioFormat::operator!=(const SAudioFormat& other) const
			{
				return !(*this == other);
			}

			const char* ToString(EAudioDirection direction)
			{
				switch (direction)
				{
				case EAudioDirection::Capture:
					return "capture";
				case EAudioDirection::Playback:
					return "playback";
				}
				return "unknown";
			}

			SAudioLevel MeasureLevel(const float* samples, size_t count)
			{
				SAudioLevel level;
				if (samples == nullptr || count == 0)
					return level;

				double sumSquares = 0.0;
				for (size_t i = 0; i < count; ++i)
				{
					const float value = samples[i];
					sumSquares += double(value) * value;
					const float absValue = std::fabs(value);
					if (absValue > level.peak)
						level.peak = absValue;
				}

				level.rms = float(std::sqrt(sumSquares / double(count)));
				return level;
			}
		}
	}
}
