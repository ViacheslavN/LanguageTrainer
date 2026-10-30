#pragma once

#include "Recorder.h"
#include "SpscRingBuffer.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Portable IRecorder over any IAudioCaptureDevice, following the reference recorder:
			//   real-time OnCapture()  -> lock-free ring (whole frames only)
			//   worker, every 10 ms    -> down-mix to mono, RMS of what arrived (VAD),
			//                             level events, soxr HQ resample to 16 kHz
			//   end of take            -> flush, peak-normalize to 0.9, OnRecordFinished()
			// Auto-stop: silenceTimeoutMs of silence after speech has started (the lead-in
			// pause never counts), or maxLengthMs. Both are measured in audio time, not
			// wall-clock time, so a busy machine cannot shorten a take.
			class CRecorder final : public IRecorder, private IAudioSink
			{
			public:
				CRecorder();
				~CRecorder() override;

				CRecorder(const CRecorder&) = delete;
				CRecorder& operator=(const CRecorder&) = delete;

				void SetListener(IRecorderListener* listener) override;
				void SetCaptureDevice(IAudioCaptureDevicePtr device) override;
				IAudioCaptureDevicePtr GetCaptureDevice() const override;

				void Start(const SRecorderParams& params) override;
				void Stop() override;
				void Cancel() override;
				bool IsRecording() const override;

				// Peak-normalizes in place like the reference normalize_audio(); returns the gain.
				static float Normalize(std::vector<float>& samples, float ceiling, float minPeak, float* peakOut);

			private:
				// IAudioSink
				void OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept override;
				void OnCaptureStopped(const std::string& reason) noexcept override;

				enum class ERequest
				{
					None,
					Stop,
					Cancel
				};

				void WorkerLoop(IAudioCaptureDevicePtr device, SRecorderParams params, SAudioFormat format, IRecorderListener* listener);
				void JoinWorker();
				void Request(ERequest request);

			private:
				mutable std::mutex m_mutex;           // API state below
				std::condition_variable m_wakeWorker;
				IRecorderListener* m_listener = nullptr;
				IAudioCaptureDevicePtr m_device;
				std::thread m_worker;
				ERequest m_request = ERequest::None;  // guarded by m_mutex

				std::atomic<bool> m_recording{ false };

				// Shared with the real-time thread.
				TSpscRingBuffer<float> m_ring;
				uint16_t m_channels = 1;              // set before the device starts
				std::atomic<uint64_t> m_droppedFrames{ 0 };
				std::atomic<bool> m_deviceLost{ false };
				std::string m_deviceLostReason;       // guarded by m_mutex
			};
		}
	}
}
