#include "AudioPlayer.h"
#include "LinearResampler.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			CAudioPlayer::CAudioPlayer() = default;

			CAudioPlayer::~CAudioPlayer()
			{
				try
				{
					StopDevice();
				}
				catch (...)
				{
				}
			}

			void CAudioPlayer::SetListener(IAudioPlayerListener* listener)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_listener = listener;
			}

			void CAudioPlayer::SetPlaybackDevice(IAudioPlaybackDevicePtr device)
			{
				Stop();
				std::lock_guard<std::mutex> lock(m_mutex);
				m_device = std::move(device);
			}

			IAudioPlaybackDevicePtr CAudioPlayer::GetPlaybackDevice() const
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				return m_device;
			}

			void CAudioPlayer::Play(SAudioClipPtr clip)
			{
				try
				{
					if (!clip || !clip->format.IsValid())
						throw CommonLib::CExcBase("AudioPlayer: the clip is empty or has an invalid format");

					Stop();

					IAudioPlaybackDevicePtr device = GetPlaybackDevice();
					if (!device)
						throw CommonLib::CExcBase("AudioPlayer: no playback device is set");

					const SAudioFormat deviceFormat = device->IsOpen() ? device->GetFormat() : device->Open();

					{
						std::lock_guard<std::mutex> lock(m_mutex);
						// The device is stopped here, so the real-time thread is not reading m_buffer.
						m_buffer = ConvertClip(*clip, deviceFormat);
						m_bufferFormat = deviceFormat;
						m_frame = 0;
						m_finished = false;
						m_playing = true;
					}

					device->Start(this);
				}
				catch (std::exception& exc)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_playing = false;
						m_finished = true;
					}
					m_finishedCv.notify_all();
					CommonLib::CExcBase::RegenExc("AudioPlayer: failed to start playback", exc);
				}
			}

			void CAudioPlayer::Stop()
			{
				if (!m_playing)
					return;

				StopDevice();
				Finish(false, "stopped");
			}

			bool CAudioPlayer::WaitFinished(uint32_t timeoutMs)
			{
				std::unique_lock<std::mutex> lock(m_mutex);
				return m_finishedCv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return m_finished; });
			}

			bool CAudioPlayer::IsPlaying() const
			{
				return m_playing;
			}

			double CAudioPlayer::GetPositionSeconds() const
			{
				return m_bufferFormat.SecondsFromFrames(m_frame);
			}

			double CAudioPlayer::GetDurationSeconds() const
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				return m_bufferFormat.SecondsFromFrames(m_bufferFormat.FramesFromSamples(m_buffer.size()));
			}

			size_t CAudioPlayer::OnRender(float* buffer, size_t frames, const SAudioFormat& format) noexcept
			{
				// The device format cannot change while it runs; the buffer was built for it.
				const size_t totalFrames = format.FramesFromSamples(m_buffer.size());
				const size_t first = m_frame.load(std::memory_order_relaxed);
				const size_t count = first < totalFrames ? (std::min)(frames, totalFrames - first) : 0;

				if (count > 0)
					std::memcpy(buffer, m_buffer.data() + format.SamplesFromFrames(first), format.SamplesFromFrames(count) * sizeof(float));

				m_frame.store(first + count, std::memory_order_relaxed);
				return count;
			}

			void CAudioPlayer::OnRenderStopped(const std::string& reason) noexcept
			{
				Finish(reason == "end of stream", reason);
			}

			void CAudioPlayer::StopDevice()
			{
				IAudioPlaybackDevicePtr device = GetPlaybackDevice();
				if (device && device->IsRunning())
					device->Stop();
			}

			void CAudioPlayer::Finish(bool completed, const std::string& reason)
			{
				IAudioPlayerListener* listener = nullptr;
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					if (m_finished)
						return;   // already reported (Stop() racing with the end of the stream)
					m_finished = true;
					m_playing = false;
					listener = m_listener;
				}
				m_finishedCv.notify_all();

				if (listener != nullptr)
					listener->OnPlaybackFinished(completed, reason);
			}

			std::vector<float> CAudioPlayer::ConvertClip(const SAudioClip& clip, const SAudioFormat& target)
			{
				const SAudioFormat& source = clip.format;
				const size_t frames = clip.Frames();

				// 1. Channels: mono to all speakers, many to mono by averaging, otherwise by index.
				std::vector<float> mapped(target.SamplesFromFrames(frames));
				for (size_t f = 0; f < frames; ++f)
				{
					const float* in = &clip.samples[f * source.channels];
					float* out = &mapped[f * target.channels];
					if (target.channels == 1 && source.channels > 1)
					{
						float sum = 0.0f;
						for (uint16_t c = 0; c < source.channels; ++c)
							sum += in[c];
						out[0] = sum / float(source.channels);
					}
					else
					{
						for (uint16_t c = 0; c < target.channels; ++c)
							out[c] = in[c % source.channels];
					}
				}

				// 2. Rate.
				if (source.sampleRate == target.sampleRate)
					return mapped;

				CLinearResampler resampler(source.sampleRate, target.sampleRate, target.channels);
				std::vector<float> result;
				result.reserve(size_t(double(mapped.size()) * target.sampleRate / source.sampleRate) + target.channels * 4);
				resampler.Process(mapped.data(), frames, result);
				resampler.Flush(result);
				return result;
			}
		}
	}
}
