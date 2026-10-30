#pragma once

#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Sample rate every model of the core works at (wav2vec2, scoring, prosody).
			// Devices run at their native rate; the recorder resamples to this one.
			constexpr uint32_t ModelSampleRate = 16000;

			// All PCM inside the core is 32-bit float in [-1, 1], interleaved by channel.
			// A "frame" is one sample per channel: frames * channels = samples.
			struct SAudioFormat
			{
				uint32_t sampleRate = 0;
				uint16_t channels = 0;

				SAudioFormat() = default;
				SAudioFormat(uint32_t rate, uint16_t numChannels) : sampleRate(rate), channels(numChannels) {}

				bool IsValid() const;
				size_t SamplesFromFrames(size_t frames) const;
				size_t FramesFromSamples(size_t samples) const;
				double SecondsFromFrames(size_t frames) const;
				size_t FramesFromMilliseconds(uint32_t ms) const;
				std::string ToString() const;

				bool operator==(const SAudioFormat& other) const;
				bool operator!=(const SAudioFormat& other) const;
			};

			enum class EAudioDirection
			{
				Capture,
				Playback
			};

			const char* ToString(EAudioDirection direction);

			// Root-mean-square and peak of a block of samples, for level meters and silence detection.
			struct SAudioLevel
			{
				float rms = 0.0f;
				float peak = 0.0f;
			};

			SAudioLevel MeasureLevel(const float* samples, size_t count);
		}
	}
}
