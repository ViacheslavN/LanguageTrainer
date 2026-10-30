#pragma once

#include "Player.h"

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Portable IAudioPlayer over any IAudioPlaybackDevice.
			// Play() converts the clip to the device format up front (channel mapping,
			// CLinearResampler for the rate), so OnRender() only copies.
			class CAudioPlayer final : public IAudioPlayer, private IAudioSource
			{
			public:
				CAudioPlayer();
				~CAudioPlayer() override;

				CAudioPlayer(const CAudioPlayer&) = delete;
				CAudioPlayer& operator=(const CAudioPlayer&) = delete;

				void SetListener(IAudioPlayerListener* listener) override;
				void SetPlaybackDevice(IAudioPlaybackDevicePtr device) override;
				IAudioPlaybackDevicePtr GetPlaybackDevice() const override;

				void Play(SAudioClipPtr clip) override;
				void Stop() override;
				bool WaitFinished(uint32_t timeoutMs) override;

				bool IsPlaying() const override;
				double GetPositionSeconds() const override;
				double GetDurationSeconds() const override;

				// Channel mapping + rate conversion of a whole clip; public for tests.
				static std::vector<float> ConvertClip(const SAudioClip& clip, const SAudioFormat& target);

			private:
				// IAudioSource
				size_t OnRender(float* buffer, size_t frames, const SAudioFormat& format) noexcept override;
				void OnRenderStopped(const std::string& reason) noexcept override;

				void StopDevice();
				void Finish(bool completed, const std::string& reason);

			private:
				mutable std::mutex m_mutex;            // API calls and state transitions
				std::condition_variable m_finishedCv;
				IAudioPlayerListener* m_listener = nullptr;
				IAudioPlaybackDevicePtr m_device;

				std::vector<float> m_buffer;           // the current clip in the device format
				SAudioFormat m_bufferFormat;
				std::atomic<size_t> m_frame{ 0 };      // next frame to render
				std::atomic<bool> m_playing{ false };
				bool m_finished = true;                // guarded by m_mutex
			};
		}
	}
}
