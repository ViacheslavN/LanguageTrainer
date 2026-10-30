#include "AudioTestController.h"

#include "Core/Audio/AudioPlayerFactory.h"
#include "Core/Audio/RecorderFactory.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace LanguageTrainer
{
	namespace testapp
	{
		CAudioTestController::CAudioTestController(IAudioDeviceFactoryPtr deviceFactory)
			: m_deviceFactory(std::move(deviceFactory))
		{
			m_playerFactory = CreateAudioPlayerFactory(m_deviceFactory);
			m_recorderFactory = CreateRecorderFactory(m_deviceFactory);
		}

		CAudioTestController::~CAudioTestController()
		{
			try
			{
				StopTest();
				if (m_recorder)
				{
					m_recorder->Cancel();   // its worker calls back into this object
					m_recorder.reset();
				}
				CloseMicrophone();
			}
			catch (...)
			{
			}
		}

		TAudioDeviceDescriptorList CAudioTestController::GetMicrophones()
		{
			return m_deviceFactory->EnumerateDevices(EAudioDirection::Capture);
		}

		TAudioDeviceDescriptorList CAudioTestController::GetSpeakers()
		{
			return m_playerFactory->GetDevices();
		}

		IAudioDeviceDescriptorPtr CAudioTestController::GetDefaultMicrophone()
		{
			return m_deviceFactory->GetDefaultDevice(EAudioDirection::Capture);
		}

		IAudioDeviceDescriptorPtr CAudioTestController::GetDefaultSpeaker()
		{
			return m_playerFactory->GetDefaultDevice();
		}

		void CAudioTestController::SelectMicrophone(const IAudioDeviceDescriptorPtr& descriptor)
		{
			if (m_state == EState::Recording || m_state == EState::RecordingPhrase)
				StopTest();
			if (m_recorder)
			{
				m_recorder->Cancel();
				m_recorder.reset();
			}
			CloseMicrophone();

			IAudioDeviceDescriptorPtr device = descriptor ? descriptor : GetDefaultMicrophone();
			if (!device)
				throw std::runtime_error("No microphone found");

			{
				std::lock_guard<std::mutex> lock(m_errorMutex);
				m_microphoneError.clear();
			}

			IAudioCaptureDevicePtr microphone = m_deviceFactory->CreateCaptureDevice(device);
			m_recordFormat = microphone->Open();
			m_record.assign(m_recordFormat.SamplesFromFrames(m_recordFormat.FramesFromMilliseconds(MaxRecordSeconds * 1000)), 0.0f);
			m_recordLimit.store(0, std::memory_order_relaxed);
			microphone->Start(this);
			m_microphone = microphone;

			// The recorder opens its own client on the same endpoint (shared mode allows
			// several), so the level meter keeps running while a phrase is recorded.
			m_recorder = m_recorderFactory->CreateRecorder(device);
			m_recorder->SetListener(this);
		}

		void CAudioTestController::SelectSpeaker(const IAudioDeviceDescriptorPtr& descriptor)
		{
			StopTest();

			IAudioDeviceDescriptorPtr device = descriptor ? descriptor : GetDefaultSpeaker();
			if (!device)
				throw std::runtime_error("No speaker found");

			m_player = m_playerFactory->CreatePlayer(device);
		}

		void CAudioTestController::PlayTestSound()
		{
			StopTest();
			if (!m_player)
				throw std::runtime_error("No speaker is selected");

			m_player->Play(MakeTestSound());
			m_state = EState::PlayingTestSound;
		}

		void CAudioTestController::PlayClip(SAudioClipPtr clip)
		{
			StopTest();
			if (!m_player)
				throw std::runtime_error("No speaker is selected");
			if (!clip || clip->samples.empty())
				return;
			m_player->Play(std::move(clip));
			m_state = EState::PlayingClip;
		}

		void CAudioTestController::StartTestRecording(uint32_t seconds)
		{
			StopTest();
			if (!m_microphone || !m_microphone->IsRunning())
				throw std::runtime_error("The microphone is not running");
			if (!m_player)
				throw std::runtime_error("No speaker is selected");

			// The buffer exists since the microphone was opened; only the limit changes.
			const uint32_t limitSeconds = (std::min)(seconds, MaxRecordSeconds);
			m_recordLimit.store(m_recordFormat.SamplesFromFrames(m_recordFormat.FramesFromMilliseconds(limitSeconds * 1000)), std::memory_order_relaxed);
			m_recordWritten.store(0, std::memory_order_relaxed);
			m_recording.store(true, std::memory_order_release);
			m_state = EState::Recording;
		}

		void CAudioTestController::StopTest()
		{
			if (m_recorder && m_recorder->IsRecording())
				m_recorder->Cancel();
			m_recording.store(false, std::memory_order_release);
			if (m_player)
				m_player->Stop();
			m_state = EState::Idle;
		}

		CAudioTestController::SStatus CAudioTestController::GetStatus()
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

			if (m_state == EState::RecordingPhrase)
			{
				SUtterancePtr utterance;
				std::string error;
				{
					std::lock_guard<std::mutex> lock(m_phraseMutex);
					utterance = std::move(m_phraseUtterance);
					m_phraseUtterance.reset();
					error.swap(m_phraseError);
				}

				status.phraseSpeechDetected = m_phraseSpeech.load();
				status.phraseElapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_phraseStart).count();

				if (!error.empty())
				{
					m_phraseResult = SPhraseResult();
					m_phraseResult.valid = true;
					m_phraseResult.id = ++m_phraseCount;
					m_phraseResult.error = error;
					m_lastPhrase.reset();
					m_state = EState::Idle;
				}
				else if (utterance)
				{
					m_phraseResult = SPhraseResult();
					m_phraseResult.valid = true;
					m_phraseResult.id = ++m_phraseCount;
					m_lastPhrase = utterance;
					m_phraseResult.stopReason = ToString(utterance->stopReason);
					m_phraseResult.seconds = utterance->DurationSeconds();
					m_phraseResult.speechDetected = utterance->speechDetected;
					m_phraseResult.rawPeak = utterance->rawPeak;
					m_phraseResult.gain = utterance->gain;
					m_phraseResult.resampler = utterance->resampler;
					m_phraseResult.captureFormat = utterance->captureFormat;
					m_phraseResult.droppedFrames = utterance->droppedFrames;
					m_phraseResult.noiseRms = utterance->noiseRms;
					m_phraseResult.speechRms = utterance->speechRms;
					m_phraseResult.speechThreshold = utterance->speechThreshold;

					m_state = EState::Idle;
					if (!utterance->samples.empty() && m_player)
					{
						m_player->Play(std::make_shared<SAudioClip>(utterance->samples, utterance->format));
						m_state = EState::PlayingPhrase;
					}
				}
			}

			if ((m_state == EState::PlayingTestSound || m_state == EState::PlayingRecording || m_state == EState::PlayingPhrase
				|| m_state == EState::PlayingClip)
				&& m_player && !m_player->IsPlaying())
				m_state = EState::Idle;

			if (m_state == EState::PlayingTestSound || m_state == EState::PlayingRecording || m_state == EState::PlayingPhrase
				|| m_state == EState::PlayingClip)
			{
				status.seconds = m_player->GetPositionSeconds();
				status.duration = m_player->GetDurationSeconds();
			}

			status.state = m_state;
			status.hasRecording = m_hasRecording;
			status.recordedSeconds = m_recordedSeconds;
			status.recordedPeak = m_recordedPeak;
			status.phrase = m_phraseResult;
			return status;
		}

		void CAudioTestController::PlayRecording()
		{
			m_recording.store(false, std::memory_order_release);
			const size_t written = (std::min)(m_recordWritten.load(std::memory_order_acquire), m_recordLimit.load(std::memory_order_relaxed));

			std::vector<float> samples(m_record.begin(), m_record.begin() + ptrdiff_t(written));
			m_state = EState::Idle;

			float peak = 0.0f;
			for (float value : samples)
				peak = (std::max)(peak, std::fabs(value));
			m_hasRecording = true;
			m_recordedSeconds = m_recordFormat.SecondsFromFrames(m_recordFormat.FramesFromSamples(samples.size()));
			m_recordedPeak = peak;

			if (samples.empty())
				return;

			m_player->Play(std::make_shared<SAudioClip>(std::move(samples), m_recordFormat));
			m_state = EState::PlayingRecording;
		}

		void CAudioTestController::StartPhraseRecording()
		{
			StopTest();
			if (!m_recorder)
				throw std::runtime_error("The microphone is not open");
			if (!m_player)
				throw std::runtime_error("No speaker is selected");

			{
				std::lock_guard<std::mutex> lock(m_phraseMutex);
				m_phraseUtterance.reset();
				m_phraseError.clear();
			}
			m_phraseSpeech = false;
			m_phraseStart = std::chrono::steady_clock::now();

			m_recorder->Start(SRecorderParams());   // reference defaults
			m_state = EState::RecordingPhrase;
		}

		void CAudioTestController::StopPhraseRecording()
		{
			if (m_recorder && m_state == EState::RecordingPhrase)
				m_recorder->Stop();   // the take is finished and played back as usual
		}

		void CAudioTestController::OnRecordStarted()
		{
		}

		void CAudioTestController::OnLevel(const SAudioLevel& /*level*/)
		{
			// The meter follows the monitoring stream; nothing to do here.
		}

		void CAudioTestController::OnSpeechDetected()
		{
			m_phraseSpeech = true;
		}

		void CAudioTestController::OnRecordFinished(SUtterancePtr utterance)
		{
			std::lock_guard<std::mutex> lock(m_phraseMutex);
			m_phraseUtterance = std::move(utterance);
		}

		void CAudioTestController::OnRecordError(const std::string& message)
		{
			std::lock_guard<std::mutex> lock(m_phraseMutex);
			m_phraseError = message.empty() ? std::string("recording failed") : message;
		}

		void CAudioTestController::CloseMicrophone()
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

		void CAudioTestController::OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept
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

		void CAudioTestController::OnCaptureStopped(const std::string& reason) noexcept
		{
			try
			{
				std::lock_guard<std::mutex> lock(m_errorMutex);
				m_microphoneError = reason;
			}
			catch (...)
			{
			}
		}

		SAudioClipPtr CAudioTestController::MakeTestSound()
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
