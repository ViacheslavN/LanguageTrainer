#pragma once

#include "AudioDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// A piece of audio in memory: a TTS phrase, a recorded take. Interleaved float in [-1, 1].
			struct SAudioClip
			{
				std::vector<float> samples;
				SAudioFormat format;

				SAudioClip() = default;
				SAudioClip(std::vector<float> data, SAudioFormat clipFormat) : samples(std::move(data)), format(clipFormat) {}

				size_t Frames() const { return format.FramesFromSamples(samples.size()); }
				double DurationSeconds() const { return format.SecondsFromFrames(Frames()); }
			};

			typedef std::shared_ptr<const SAudioClip> SAudioClipPtr;

			// Player events. Called on the playback device's thread outside real-time
			// processing, or on the thread that called Stop(); a UI marshals them itself.
			class IAudioPlayerListener
			{
			public:
				virtual ~IAudioPlayerListener() = default;

				// completed: the whole clip was played; false when stopped or the device failed.
				virtual void OnPlaybackFinished(bool completed, const std::string& reason) = 0;
			};

			// Plays clips on a playback device. Converts the clip's channel count and sample
			// rate to the device format before playback starts, so the real-time callback only copies.
			// State can be polled (IsPlaying, GetPositionSeconds) or followed through the listener.
			class IAudioPlayer
			{
			public:
				virtual ~IAudioPlayer() = default;

				virtual void SetListener(IAudioPlayerListener* listener) = 0;

				// The speaker, created by IAudioDeviceFactory. Opened on Play() if it is closed.
				// Changing it stops the current playback.
				virtual void SetPlaybackDevice(IAudioPlaybackDevicePtr device) = 0;
				virtual IAudioPlaybackDevicePtr GetPlaybackDevice() const = 0;

				// Non-blocking. Stops what is playing and starts 'clip' from the beginning.
				// Throws if no playback device is set or the clip format is invalid.
				virtual void Play(SAudioClipPtr clip) = 0;
				virtual void Stop() = 0;

				// Blocks until playback finishes or 'timeoutMs' passes. Returns true if finished.
				virtual bool WaitFinished(uint32_t timeoutMs) = 0;

				virtual bool IsPlaying() const = 0;
				virtual double GetPositionSeconds() const = 0;   // of the current clip
				virtual double GetDurationSeconds() const = 0;   // of the current clip
			};

			typedef std::shared_ptr<IAudioPlayer> IAudioPlayerPtr;

			// Creates players for the speakers an IAudioDeviceFactory sees. A frontend lists
			// GetDevices() in its settings and calls CreatePlayer() with the chosen one.
			class IAudioPlayerFactory
			{
			public:
				virtual ~IAudioPlayerFactory() = default;

				// Playback devices present now, and the system default (nullptr when none).
				virtual TAudioDeviceDescriptorList GetDevices() = 0;
				virtual IAudioDeviceDescriptorPtr GetDefaultDevice() = 0;

				// Looks up a device by the id saved in the settings; nullptr when it is gone.
				virtual IAudioDeviceDescriptorPtr FindDevice(const std::string& id) = 0;

				// A player bound to 'descriptor' (a playback device of this factory's backend).
				// The device is opened on the first Play(). Throws CommonLib::CExcBase.
				virtual IAudioPlayerPtr CreatePlayer(const IAudioDeviceDescriptorPtr& descriptor) = 0;

				// A player on the system default device. Throws if there is none.
				virtual IAudioPlayerPtr CreateDefaultPlayer() = 0;
			};

			typedef std::shared_ptr<IAudioPlayerFactory> IAudioPlayerFactoryPtr;
		}
	}
}
