#pragma once

#include "AudioDeviceFactory.h"
#include "Player.h"

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// The audio side of a "devices" settings page, free of any UI code: the page
			// forwards clicks and polls GetStatus() from a timer (about every 50 ms).
			//   - keeps the selected microphone open and measures its level (the meter),
			//   - plays a test sound on the selected speaker,
			//   - records a few seconds and plays them back, as a test call does.
			// It uses devices of its own, not the application's recorder and player, so
			// nothing is changed until the page saves the choice.
			// All methods are called from one thread (the UI's).
			class CAudioDeviceTester final : private IAudioSink
			{
			public:
				enum class EState
				{
					Idle,
					PlayingTestSound,
					Recording,
					PlayingRecording
				};

				struct SStatus
				{
					EState state = EState::Idle;
					float level = 0.0f;            // microphone peak since the last call, 0..1
					double seconds = 0.0;          // recording: seconds left; playback: position
					double duration = 0.0;         // length of what is playing
					std::string microphoneError;   // set when the microphone stopped by itself

					// The last test recording (hasRecording = false before the first one).
					bool hasRecording = false;
					double recordedSeconds = 0.0;
					float recordedPeak = 0.0f;     // 0..1; below SilenceThreshold the take is silent
				};

				static constexpr float SilenceThreshold = 0.003f;   // about -50 dBFS
				static constexpr uint32_t MaxRecordSeconds = 30;

				// Throws CommonLib::CExcBase when the factory is null.
				explicit CAudioDeviceTester(IAudioDeviceFactoryPtr deviceFactory);
				~CAudioDeviceTester();

				CAudioDeviceTester(const CAudioDeviceTester&) = delete;
				CAudioDeviceTester& operator=(const CAudioDeviceTester&) = delete;

				// nullptr selects the system default. Stops a running test; the microphone is
				// opened and metered from here on. Throw CommonLib::CExcBase when there is no
				// such device or it cannot be opened (nothing is selected then).
				void SelectMicrophone(const IAudioDeviceDescriptorPtr& descriptor);
				void SelectSpeaker(const IAudioDeviceDescriptorPtr& descriptor);

				// Throw CommonLib::CExcBase when the device they need is not selected.
				void PlayTestSound();
				// Records 'seconds' (at most MaxRecordSeconds), then plays the take back.
				void StartTestRecording(uint32_t seconds);
				void StopTest();

				// Advances the test (recording finished -> playback) and returns the state.
				SStatus GetStatus();

				// A short two-note chime, mono.
				static SAudioClipPtr MakeTestSound();

			private:
				// IAudioSink: real-time thread
				void OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept override;
				void OnCaptureStopped(const std::string& reason) noexcept override;

				void CloseMicrophone();
				void PlayRecording();

			private:
				IAudioDeviceFactoryPtr m_deviceFactory;
				IAudioPlayerFactoryPtr m_playerFactory;
				IAudioCaptureDevicePtr m_microphone;
				IAudioPlayerPtr m_player;
				EState m_state = EState::Idle;

				// Shared with the real-time thread.
				std::atomic<float> m_peak{ 0.0f };
				std::atomic<bool> m_recording{ false };
				std::atomic<size_t> m_recordWritten{ 0 };
				std::atomic<size_t> m_recordLimit{ 0 };   // samples to record this time
				std::vector<float> m_record;      // allocated once per microphone, before Start(): never resized while it runs
				SAudioFormat m_recordFormat;

				bool m_hasRecording = false;
				double m_recordedSeconds = 0.0;
				float m_recordedPeak = 0.0f;

				std::mutex m_errorMutex;
				std::string m_microphoneError;
			};
		}
	}
}
