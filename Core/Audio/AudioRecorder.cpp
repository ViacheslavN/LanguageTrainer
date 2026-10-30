#include "AudioRecorder.h"
#include "ResamplerFactory.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			const char* ToString(ERecordStopReason reason)
			{
				switch (reason)
				{
				case ERecordStopReason::Silence:
					return "silence";
				case ERecordStopReason::MaxLength:
					return "maximum length";
				case ERecordStopReason::User:
					return "stopped";
				case ERecordStopReason::DeviceLost:
					return "device lost";
				}
				return "unknown";
			}

			CRecorder::CRecorder() = default;

			CRecorder::~CRecorder()
			{
				try
				{
					Cancel();
				}
				catch (...)
				{
				}
			}

			void CRecorder::SetListener(IRecorderListener* listener)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_listener = listener;
			}

			void CRecorder::SetCaptureDevice(IAudioCaptureDevicePtr device)
			{
				if (m_recording)
					throw CommonLib::CExcBase("Recorder: cannot change the microphone while recording");
				JoinWorker();
				std::lock_guard<std::mutex> lock(m_mutex);
				m_device = std::move(device);
			}

			IAudioCaptureDevicePtr CRecorder::GetCaptureDevice() const
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				return m_device;
			}

			bool CRecorder::IsRecording() const
			{
				return m_recording;
			}

			void CRecorder::Start(const SRecorderParams& params)
			{
				if (m_recording)
					throw CommonLib::CExcBase("Recorder: a take is already in progress");
				JoinWorker();   // the previous take's worker, if it is still finishing

				IAudioCaptureDevicePtr device;
				IRecorderListener* listener = nullptr;
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					device = m_device;
					listener = m_listener;
				}

				try
				{
					if (!device)
						throw CommonLib::CExcBase("Recorder: no microphone is set");

					const SAudioFormat format = device->IsOpen() ? device->GetFormat() : device->Open();
					if (!format.IsValid())
						throw CommonLib::CExcBase("Recorder: the microphone reports an invalid format");

					// Everything the real-time thread touches is prepared before Start().
					m_channels = format.channels;
					m_ring.Reset(format.SamplesFromFrames(format.FramesFromMilliseconds((std::max)(params.ringBufferMs, 100u))));
					m_droppedFrames = 0;
					m_deviceLost = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_request = ERequest::None;
						m_deviceLostReason.clear();
					}

					// Device first, worker second: the worker is the only one that stops the
					// device, and creating it after Start() returned orders the two calls. The
					// ring fills in the meantime; nothing is lost.
					device->Start(this);

					m_recording = true;
					try
					{
						m_worker = std::thread(&CRecorder::WorkerLoop, this, device, params, format, listener);
					}
					catch (...)
					{
						m_recording = false;
						device->Stop();
						throw;
					}
				}
				catch (std::exception& exc)
				{
					CommonLib::CExcBase::RegenExc("Recorder: failed to start recording", exc);
				}
			}

			void CRecorder::Stop()
			{
				if (m_recording)
					Request(ERequest::Stop);
			}

			void CRecorder::Cancel()
			{
				if (m_recording)
					Request(ERequest::Cancel);
				JoinWorker();
			}

			void CRecorder::Request(ERequest request)
			{
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					if (m_request != ERequest::Cancel)   // Cancel wins over Stop
						m_request = request;
				}
				m_wakeWorker.notify_all();
			}

			void CRecorder::JoinWorker()
			{
				if (!m_worker.joinable())
					return;

				// Start() or Cancel() from inside a listener callback runs on the worker
				// itself: it returns right after the callback, so let it go.
				if (m_worker.get_id() == std::this_thread::get_id())
					m_worker.detach();
				else
					m_worker.join();
			}

			void CRecorder::OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept
			{
				// Whole frames only, so the worker never sees half a frame.
				const size_t channels = format.channels;
				const size_t room = m_ring.Free() / channels;
				const size_t accepted = (std::min)(frames, room);
				m_ring.Write(samples, accepted * channels);
				if (accepted < frames)
					m_droppedFrames.fetch_add(frames - accepted, std::memory_order_relaxed);
			}

			void CRecorder::OnCaptureStopped(const std::string& reason) noexcept
			{
				try
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_deviceLostReason = reason;
					}
					m_deviceLost = true;
					m_wakeWorker.notify_all();
				}
				catch (...)
				{
				}
			}

			void CRecorder::WorkerLoop(IAudioCaptureDevicePtr device, SRecorderParams params, SAudioFormat format, IRecorderListener* listener)
			{
				bool deviceStopped = false;
				try
				{
					if (listener != nullptr)
						listener->OnRecordStarted();

					IResamplerPtr resampler = CreateResampler(format.sampleRate, ModelSampleRate, 1, EResamplerQuality::High);

					SUtterancePtr utterance = std::make_shared<SUtterance>();
					utterance->captureFormat = format;
					utterance->resampler = GetResamplerName(EResamplerQuality::High);
					utterance->samples.reserve(size_t(ModelSampleRate) * (std::min)(params.maxLengthMs, 60000u) / 1000 + 1024);

					const size_t channels = format.channels;
					const uint64_t silenceFrames = format.FramesFromMilliseconds(params.silenceTimeoutMs);
					const uint64_t maxFrames = format.FramesFromMilliseconds(params.maxLengthMs);
					const uint64_t levelFrames = (std::max)(uint64_t(1), uint64_t(format.FramesFromMilliseconds(params.levelIntervalMs)));
					const auto pollInterval = std::chrono::milliseconds((std::max)(params.pollIntervalMs, 1u));

					std::vector<float> block(m_ring.Capacity() - m_ring.Capacity() % channels);
					std::vector<float> mono;
					mono.reserve(block.size() / channels);
					std::vector<float> pollRms;   // for the noise / speech level statistics
					pollRms.reserve(size_t((std::min)(params.maxLengthMs, 60000u) / (std::max)(params.pollIntervalMs, 1u)) + 64);

					uint64_t frames = 0;
					uint64_t lastVoiceFrame = 0;
					uint64_t lastLevelFrame = 0;
					bool speech = false;
					bool cancelled = false;
					ERecordStopReason reason = ERecordStopReason::User;

					// Down-mix what arrived to mono, run the VAD on it and feed the resampler.
					// Returns the number of frames processed.
					auto consume = [&](bool runVad) -> size_t
					{
						const size_t samples = m_ring.Read(block.data(), block.size());
						const size_t count = samples / channels;
						if (count == 0)
							return 0;

						mono.resize(count);
						double sumSquares = 0.0;
						float peak = 0.0f;
						for (size_t f = 0; f < count; ++f)
						{
							float sum = 0.0f;
							for (size_t c = 0; c < channels; ++c)
								sum += block[f * channels + c];
							const float value = sum / float(channels);
							mono[f] = value;
							sumSquares += double(value) * value;
							peak = (std::max)(peak, std::fabs(value));
						}
						frames += count;

						if (runVad)
						{
							const float rms = float(std::sqrt(sumSquares / double(count)));
							pollRms.push_back(rms);
							// Strictly above: at a zero threshold digital silence must not count as speech.
							if (rms > params.silenceThreshold)
							{
								if (!speech && listener != nullptr)
									listener->OnSpeechDetected();
								speech = true;
								lastVoiceFrame = frames;
							}
							if (listener != nullptr && frames - lastLevelFrame >= levelFrames)
							{
								lastLevelFrame = frames;
								SAudioLevel level;
								level.rms = rms;
								level.peak = peak;
								listener->OnLevel(level);
							}
						}

						resampler->Process(mono.data(), count, utterance->samples);
						return count;
					};

					for (;;)
					{
						ERequest request = ERequest::None;
						{
							std::unique_lock<std::mutex> lock(m_mutex);
							m_wakeWorker.wait_for(lock, pollInterval, [this] { return m_request != ERequest::None || m_deviceLost.load(); });
							request = m_request;
						}

						if (request == ERequest::Cancel)
						{
							cancelled = true;
							break;
						}

						while (consume(true) > 0)
						{
						}

						if (request == ERequest::Stop)
						{
							reason = ERecordStopReason::User;
							break;
						}
						if (m_deviceLost)
						{
							reason = ERecordStopReason::DeviceLost;
							break;
						}
						if (speech && frames - lastVoiceFrame >= silenceFrames)
						{
							reason = ERecordStopReason::Silence;
							break;
						}
						if (frames >= maxFrames)
						{
							reason = ERecordStopReason::MaxLength;
							break;
						}
					}

					// Stop the device; Stop() returns after its last OnCapture(), so the ring is final.
					device->Stop();
					deviceStopped = true;

					if (cancelled)
					{
						m_recording = false;
						return;
					}

					while (consume(false) > 0)
					{
					}
					resampler->Flush(utterance->samples);

					utterance->stopReason = reason;
					utterance->speechDetected = speech;
					utterance->droppedFrames = m_droppedFrames.load();
					utterance->speechThreshold = params.silenceThreshold;
					if (!pollRms.empty())
					{
						auto percentile = [&pollRms](double p) -> float
						{
							std::vector<float> values(pollRms);
							const size_t index = (std::min)(values.size() - 1, size_t(p * double(values.size() - 1) + 0.5));
							std::nth_element(values.begin(), values.begin() + ptrdiff_t(index), values.end());
							return values[index];
						};
						utterance->noiseRms = percentile(0.10);
						utterance->speechRms = percentile(0.90);
					}
					utterance->gain = params.normalize
						? Normalize(utterance->samples, params.normalizeCeiling, params.normalizeMinPeak, &utterance->rawPeak)
						: 1.0f;
					if (!params.normalize)
						Normalize(utterance->samples, 1.0f, 2.0f, &utterance->rawPeak);   // measures only: minPeak > 1 never scales

					m_recording = false;
					if (listener != nullptr)
						listener->OnRecordFinished(utterance);
					// Nothing below may touch members: Start() from the callback may have detached this thread.
				}
				catch (std::exception& exc)
				{
					if (!deviceStopped)
					{
						try
						{
							device->Stop();
						}
						catch (...)
						{
						}
					}
					m_recording = false;
					if (listener != nullptr)
					{
						try
						{
							listener->OnRecordError(exc.what());
						}
						catch (...)
						{
						}
					}
				}
			}

			float CRecorder::Normalize(std::vector<float>& samples, float ceiling, float minPeak, float* peakOut)
			{
				float peak = 0.0f;
				for (float value : samples)
					peak = (std::max)(peak, std::fabs(value));
				if (peakOut != nullptr)
					*peakOut = peak;

				if (peak < minPeak || peak <= 0.0f)
					return 1.0f;   // near-silent: do not boost the noise floor

				const float gain = ceiling / peak;
				for (float& value : samples)
					value *= gain;
				return gain;
			}
		}
	}
}
