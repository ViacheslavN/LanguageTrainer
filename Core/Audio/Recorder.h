#pragma once

#include "AudioDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			enum class ERecordStopReason
			{
				Silence,     // the speaker was silent for SRecorderParams::silenceTimeoutMs
				MaxLength,   // SRecorderParams::maxLengthMs reached
				User,        // IRecorder::Stop()
				DeviceLost   // the capture device stopped by itself
			};

			// One recorded take, ready for the recognizer: 16 kHz mono float in [-1, 1].
			struct SUtterance
			{
				std::vector<float> samples;
				SAudioFormat format = SAudioFormat(ModelSampleRate, 1);
				ERecordStopReason stopReason = ERecordStopReason::User;
				bool speechDetected = false; // false: nothing above the silence threshold

				// Diagnostics
				SAudioFormat captureFormat;  // what the device delivered
				float rawPeak = 0.0f;        // peak before normalization, 0..1
				float gain = 1.0f;           // normalization gain applied (1 = none)
				uint64_t droppedFrames = 0;  // lost because the worker fell behind (should stay 0)
				// Levels the voice detection saw, RMS of each ~10 ms poll, 0..1 (before normalization):
				float noiseRms = 0.0f;       // 10th percentile: the room / microphone noise floor
				float speechRms = 0.0f;      // 90th percentile: how loud the speech was
				float speechThreshold = 0.0f;// SRecorderParams::silenceThreshold used for this take
				std::string resampler;       // "soxr HQ" or "linear"

				double DurationSeconds() const { return format.SecondsFromFrames(format.FramesFromSamples(samples.size())); }
			};

			typedef std::shared_ptr<SUtterance> SUtterancePtr;

			const char* ToString(ERecordStopReason reason);

			// Defaults match the reference implementation (config.py silence_threshold, silence_timeout,
			// max_record_seconds; recorder.py normalize_audio).
			struct SRecorderParams
			{
				float silenceThreshold = 0.01f;             // RMS strictly above it counts as speech
				uint32_t silenceTimeoutMs = 3000;           // auto-stop after this much silence following speech
				uint32_t maxLengthMs = 120000;              // hard limit of one take, in audio time (2 minutes)
				uint32_t levelIntervalMs = 50;              // how often OnLevel() is called
				uint32_t pollIntervalMs = 10;               // worker cadence: VAD granularity
				uint32_t ringBufferMs = 2000;               // real-time -> worker buffer size

				bool normalize = true;                      // scale the take so its peak is normalizeCeiling
				float normalizeCeiling = 0.9f;
				float normalizeMinPeak = 0.01f;             // quieter takes are left as they are (noise floor)
			};

			// Recorder events. Called on the recorder's worker thread, never on the
			// real-time thread; a UI frontend marshals them onto its own thread.
			class IRecorderListener
			{
			public:
				virtual ~IRecorderListener() = default;

				virtual void OnRecordStarted() = 0;
				virtual void OnLevel(const SAudioLevel& level) = 0;
				virtual void OnSpeechDetected() = 0;
				virtual void OnRecordFinished(SUtterancePtr utterance) = 0;
				virtual void OnRecordError(const std::string& message) = 0;
			};

			// Turns a capture device into utterances: real-time capture -> ring buffer ->
			// worker thread (down-mix, resample to 16 kHz, silence detection, level events).
			class IRecorder
			{
			public:
				virtual ~IRecorder() = default;

				virtual void SetListener(IRecorderListener* listener) = 0;

				// The microphone to record from, created by IAudioDeviceFactory. The recorder
				// opens it on Start() if it is closed. Changing it while recording throws.
				virtual void SetCaptureDevice(IAudioCaptureDevicePtr device) = 0;
				virtual IAudioCaptureDevicePtr GetCaptureDevice() const = 0;

				// Non-blocking. Throws if no capture device is set. The result arrives through IRecorderListener::OnRecordFinished().
				virtual void Start(const SRecorderParams& params) = 0;
				virtual void Stop() = 0;   // ends the take with ERecordStopReason::User
				virtual void Cancel() = 0; // ends the take without OnRecordFinished()

				virtual bool IsRecording() const = 0;
			};

			typedef std::shared_ptr<IRecorder> IRecorderPtr;

			// Creates recorders for the microphones an IAudioDeviceFactory sees; the
			// counterpart of IAudioPlayerFactory.
			class IRecorderFactory
			{
			public:
				virtual ~IRecorderFactory() = default;

				// Capture devices present now, and the system default (nullptr when none).
				virtual TAudioDeviceDescriptorList GetDevices() = 0;
				virtual IAudioDeviceDescriptorPtr GetDefaultDevice() = 0;

				// Looks up a device by the id saved in the settings; nullptr when it is gone.
				virtual IAudioDeviceDescriptorPtr FindDevice(const std::string& id) = 0;

				// A recorder bound to 'descriptor' (a capture device of this factory's backend).
				// Throws CommonLib::CExcBase.
				virtual IRecorderPtr CreateRecorder(const IAudioDeviceDescriptorPtr& descriptor) = 0;

				// A recorder on the system default microphone. Throws if there is none.
				virtual IRecorderPtr CreateDefaultRecorder() = 0;
			};

			typedef std::shared_ptr<IRecorderFactory> IRecorderFactoryPtr;
		}
	}
}
