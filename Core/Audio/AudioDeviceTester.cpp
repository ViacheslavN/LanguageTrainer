#include "AudioDeviceTester.h"

#include "AudioPlayerFactory.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <cmath>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			CAudioDeviceTester::CAudioDeviceTester(IAudioDeviceFactoryPtr deviceFactory)
				: m_deviceFactory(std::move(deviceFactory))
			{
				if (!m_deviceFactory)
					throw CommonLib::CExcBase("AudioDeviceTester: the device factory is null");
				m_playerFactory = CreateAudioPlayerFactory(m_deviceFactory);
			}

			CAudioDeviceTester::~CAudioDeviceTester()
			{
				try
				{
					StopTest();
					CloseMicrophone();
				}
				catch (...)
				{
				}
			}

			void CAudioDeviceTester::SelectMicrophone(const IAudioDeviceDescriptorPtr& descriptor)
			{
				StopTest();
				CloseMicrophone();

				const IAudioDeviceDescriptorPtr device = descriptor ? descriptor : m_deviceFactory->GetDefaultDevice(EAudioDirection::Capture);
				if (!device)
					throw CommonLib::CExcBase("No microphone found");
				{
					std::lock_guard<std::mutex> lock(m_errorMutex);
					m_microphoneError.clear();
				}

				IAudioCaptureDevicePtr microphone = m_deviceFactory->CreateCaptureDevice(device);
				m_recordFormat = microphone->Open();
				m_record.assign(m_recordFormat.SamplesFromFrames(m_recordFormat.FramesFromMilliseconds(MaxRecordSeconds * 1000)), 0.0f);
				m_recordLimit.store(0, std::memory_order_relaxed);
				m_recordWritten.store(0, std::memory_order_relaxed);
				try
				{
					microphone->Start(this);
				}
				catch (...)
				{
					microphone->Close();
					throw;
				}
				m_microphone = microphone;
			}

			void CAudioDeviceTester::SelectSpeaker(const IAudioDeviceDescriptorPtr& descriptor)
			{
				StopTest();
				m_player.reset();

				const IAudioDeviceDescriptorPtr device = descriptor ? descriptor : m_playerFactory->GetDefaultDevice();
				if (!device)
					throw CommonLib::CExcBase("No speaker found");
				m_player = m_playerFactory->CreatePlayer(device);
			}

			void CAudioDeviceTester::PlayTestSound()
			{
				StopTest();
				if (!m_player)
					throw CommonLib::CExcBase("No speaker is selected");
				m_player->Play(MakeTestSound());
				m_state = EState::PlayingTestSound;
			}

			void CAudioDeviceTester::StartTestRecording(uint32_t seconds)
			{
				StopTest();
				if (!m_microphone || !m_microphone->IsRunning())
					throw CommonLib::CExcBase("The microphone is not running");
				if (!m_player)
					throw CommonLib::CExcBase("No speaker is selected");

				// The buffer exists since the microphone was opened; only the limit changes.
				const uint32_t limitSeconds = (std::max)(uint32_t(1), (std::min)(seconds, MaxRecordSeconds));
				m_recordLimit.store(m_recordFormat.SamplesFromFrames(m_recordFormat.FramesFromMilliseconds(limitSeconds * 1000)), std::memory_order_relaxed);
				m_recordWritten.store(0, std::memory_order_relaxed);
				m_recording.store(true, std::memory_order_release);
				m_state = EState::Recording;
			}

			void CAudioDeviceTester::StopTest()
			{
				m_recording.store(false, std::memory_order_release);
				if (m_player)
					m_player->Stop();
				m_state = EState::Idle;
			}

			CAudioDeviceTester::SStatus CAudioDeviceTester::GetStatus()
			{
				SStatus status;
				status.level = m_peak.exchange(0.0f, std::memory_order_relaxed);
				{
					std::lock_guard<std::mutex> lock(m_errorMutex);
					status.microphoneError = m_microphoneError;
				}

				if (m_state == EState::Recording)
				{
					const size_t written = m_recordWritten.load(std::memory_order_acquire);
					const size_t limit = m_recordLimit.load(std::memory_order_relaxed);
					if (written >= limit || !status.microphoneError.empty())
						PlayRecording();
					else
						status.seconds = m_recordFormat.SecondsFromFrames(m_recordFormat.FramesFromSamples(limit - written));
				}

				const bool playing = m_state == EState::PlayingTestSound || m_state == EState::PlayingRecording;
				if (playing && (!m_player || !m_player->IsPlaying()))
					m_state = EState::Idle;
				else if (playing)
				{
					status.seconds = m_player->GetPositionSeconds();
					status.duration = m_player->GetDurationSeconds();
				}

				status.state = m_state;
				status.hasRecording = m_hasRecording;
				status.recordedSeconds = m_recordedSeconds;
				status.recordedPeak = m_recordedPeak;
				return status;
			}

			void CAudioDeviceTester::PlayRecording()
			{
				m_recording.store(false, std::memory_order_release);
				// The real-time thread may still be inside the OnCapture() that saw 'recording';
				// it only writes below the limit, and everything below 'written' is complete.
				const size_t written = (std::min)(m_recordWritten.load(std::memory_order_acquire), m_recordLimit.load(std::memory_order_relaxed));
				std::vector<float> samples(m_record.begin(), m_record.begin() + ptrdiff_t(written));
				m_state = EState::Idle;

				float peak = 0.0f;
				for (float value : samples)
					peak = (std::max)(peak, std::fabs(value));
				m_hasRecording = true;
				m_recordedSeconds = m_recordFormat.SecondsFromFrames(m_recordFormat.FramesFromSamples(samples.size()));
				m_recordedPeak = peak;

				if (samples.empty() || !m_player)
					return;
				m_player->Play(std::make_shared<SAudioClip>(std::move(samples), m_recordFormat));
				m_state = EState::PlayingRecording;
			}

			void CAudioDeviceTester::CloseMicrophone()
			{
				m_recording.store(false, std::memory_order_release);
				if (m_microphone)
				{
					m_microphone->Stop();   // returns after the last OnCapture()
					m_microphone->Close();
					m_microphone.reset();
				}
				m_peak.store(0.0f, std::memory_order_relaxed);
			}

			void CAudioDeviceTester::OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept
			{
				const size_t count = format.SamplesFromFrames(frames);

				float peak = 0.0f;
				for (size_t i = 0; i < count; ++i)
					peak = (std::max)(peak, std::fabs(samples[i]));

				float previous = m_peak.load(std::memory_order_relaxed);
				while (peak > previous && !m_peak.compare_exchange_weak(previous, peak, std::memory_order_relaxed))
				{
				}

				if (m_recording.load(std::memory_order_acquire))
				{
					const size_t limit = (std::min)(m_recordLimit.load(std::memory_order_relaxed), m_record.size());
					const size_t pos = m_recordWritten.load(std::memory_order_relaxed);
					const size_t n = pos < limit ? (std::min)(count, limit - pos) : 0;
					std::copy(samples, samples + n, m_record.begin() + ptrdiff_t(pos));
					m_recordWritten.store(pos + n, std::memory_order_release);
				}
			}

			void CAudioDeviceTester::OnCaptureStopped(const std::string& reason) noexcept
			{
				try
				{
					std::lock_guard<std::mutex> lock(m_errorMutex);
					m_microphoneError = reason.empty() ? std::string("the microphone stopped") : reason;
				}
				catch (...)
				{
				}
			}

			SAudioClipPtr CAudioDeviceTester::MakeTestSound()
			{
				// E5 then A5, 0.35 s each, with a short attack and an exponential decay.
				const uint32_t rate = 48000;
				const double notes[] = { 659.25, 880.0 };
				const double noteSeconds = 0.35;
				const double pi = 3.14159265358979323846;

				std::vector<float> samples;
				samples.reserve(size_t(rate * noteSeconds * 2));
				for (double frequency : notes)
				{
					const size_t frames = size_t(rate * noteSeconds);
					for (size_t i = 0; i < frames; ++i)
					{
						const double t = double(i) / rate;
						const double attack = (std::min)(1.0, t / 0.01);
						const double envelope = attack * std::exp(-t * 6.0);
						samples.push_back(float(0.3 * envelope * std::sin(2.0 * pi * frequency * t)));
					}
				}
				return std::make_shared<SAudioClip>(std::move(samples), SAudioFormat(rate, 1));
			}
		}
	}
}
