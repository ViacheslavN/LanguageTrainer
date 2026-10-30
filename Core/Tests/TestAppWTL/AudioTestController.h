#pragma once

#include "Core/Audio/AudioDeviceFactory.h"
#include "Core/Audio/Player.h"
#include "Core/Audio/Recorder.h"

#include <chrono>

#include <atomic>
#include <mutex>

namespace LanguageTrainer
{
	namespace testapp
	{
		using namespace core::audio;

		// The audio part of the settings dialog, free of any UI code (no ATL/WTL), so
		// the dialog only forwards clicks and polls GetStatus() from a timer:
		//   - keeps the selected microphone running and measures its level (meter),
		//   - plays a test sound on the selected speaker,
		//   - makes a test recording and plays it back (like the Teams test call).
		//   - records a phrase through IRecorder (auto-stop on silence, 16 kHz) and plays it back.
		// All methods are called from the UI thread.
		class CAudioTestController final : private IAudioSink, private IRecorderListener
		{
		public:
			enum class EState
			{
				Idle,
				PlayingTestSound,
				Recording,
				PlayingRecording,
				RecordingPhrase,
				PlayingPhrase,
				PlayingClip
			};

			// Result of the last phrase recording (the recorder's SUtterance, summarized).
			struct SPhraseResult
			{
				bool valid = false;
				uint32_t id = 0;             // increases with every finished phrase
				std::string error;           // set when the recorder failed
				std::string stopReason;      // "silence", "maximum length", "stopped", "device lost"
				double seconds = 0.0;
				bool speechDetected = false;
				float rawPeak = 0.0f;
				float gain = 1.0f;
				std::string resampler;       // "soxr HQ" or "linear"
				SAudioFormat captureFormat;
				uint64_t droppedFrames = 0;
				float noiseRms = 0.0f;       // recorder statistics, see SUtterance
				float speechRms = 0.0f;
				float speechThreshold = 0.0f;
			};

			struct SStatus
			{
				EState state = EState::Idle;
				float level = 0.0f;            // microphone peak since the last call, 0..1
				double seconds = 0.0;          // recording: seconds left; playback: position
				double duration = 0.0;         // length of what is playing
				std::string microphoneError;   // set when the microphone stopped by itself

				// Result of the last test recording (hasRecording = false before the first one).
				bool hasRecording = false;
				double recordedSeconds = 0.0;
				float recordedPeak = 0.0f;     // 0..1; below SilenceThreshold the take is silent

				// Phrase recording (EState::RecordingPhrase / PlayingPhrase).
				bool phraseSpeechDetected = false;
				double phraseElapsed = 0.0;    // seconds since the phrase recording started
				SPhraseResult phrase;          // the last finished phrase
			};

			static constexpr float SilenceThreshold = 0.003f;   // about -50 dBFS

			explicit CAudioTestController(IAudioDeviceFactoryPtr deviceFactory);
			~CAudioTestController();

			CAudioTestController(const CAudioTestController&) = delete;
			CAudioTestController& operator=(const CAudioTestController&) = delete;

			TAudioDeviceDescriptorList GetMicrophones();
			TAudioDeviceDescriptorList GetSpeakers();
			IAudioDeviceDescriptorPtr GetDefaultMicrophone();
			IAudioDeviceDescriptorPtr GetDefaultSpeaker();

			// nullptr selects the system default. Restarts the level meter / player.
			// Throws CommonLib::CExcBase when the device cannot be opened.
			void SelectMicrophone(const IAudioDeviceDescriptorPtr& descriptor);
			void SelectSpeaker(const IAudioDeviceDescriptorPtr& descriptor);

			static constexpr uint32_t MaxRecordSeconds = 30;

			void PlayTestSound();
			// Plays any clip (the TTS prompt) on the selected speaker.
			void PlayClip(SAudioClipPtr clip);
			// Records 'seconds' (at most MaxRecordSeconds), then plays the take back.
			void StartTestRecording(uint32_t seconds);
			void StopTest();

			// Records one phrase with the reference defaults (stops 3 s after speech, max 20 s),
			// then plays the 16 kHz utterance back. StopPhraseRecording() ends it early.
			void StartPhraseRecording();
			void StopPhraseRecording();

			// The 16 kHz utterance of the last finished phrase (SPhraseResult::id), nullptr before
			// the first one; it is kept for the recognizer.
			SUtterancePtr GetLastPhrase() const { return m_lastPhrase; }

			// Advances the test (recording finished -> playback) and returns the state.
			SStatus GetStatus();

			// A short two-note chime, mono, used by PlayTestSound().
			static SAudioClipPtr MakeTestSound();

		private:
			// IAudioSink: real-time thread
			void OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept override;
			void OnCaptureStopped(const std::string& reason) noexcept override;

			// IRecorderListener: the recorder's worker thread
			void OnRecordStarted() override;
			void OnLevel(const SAudioLevel& level) override;
			void OnSpeechDetected() override;
			void OnRecordFinished(SUtterancePtr utterance) override;
			void OnRecordError(const std::string& message) override;

			void CloseMicrophone();
			void PlayRecording();

		private:
			IAudioDeviceFactoryPtr m_deviceFactory;
			IAudioPlayerFactoryPtr m_playerFactory;
			IAudioCaptureDevicePtr m_microphone;
			IAudioPlayerPtr m_player;
			IRecorderFactoryPtr m_recorderFactory;
			IRecorderPtr m_recorder;             // its own device on the same microphone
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

			// Phrase recording: written by the recorder's worker, read by GetStatus().
			std::mutex m_phraseMutex;
			SUtterancePtr m_phraseUtterance;      // finished, not yet played
			std::string m_phraseError;
			std::atomic<bool> m_phraseSpeech{ false };
			std::chrono::steady_clock::time_point m_phraseStart;
			SPhraseResult m_phraseResult;
			SUtterancePtr m_lastPhrase;
			uint32_t m_phraseCount = 0;
		};
	}
}
