#include "WasapiCommon.h"
#include "WasapiStream.h"

#include <avrt.h>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				namespace
				{
					// Shared-mode buffer sizes. The buffer event still fires once per engine
					// period (~10 ms); a larger capture buffer only adds tolerance to hiccups.
					const REFERENCE_TIME CaptureBufferDuration = 100 * 10000;   // 100 ms
					const REFERENCE_TIME PlaybackBufferDuration = 50 * 10000;   // 50 ms

					// No buffer event for this long while streaming: ask the client whether
					// the device is still there (an invalidated endpoint stops signalling).
					const DWORD StallTimeoutMs = 2000;
				}

				CWasapiStream::CWasapiStream(CWasapiDeviceDescriptorPtr descriptor, IWasapiStreamHandler* handler)
					: m_descriptor(std::move(descriptor))
					, m_handler(handler)
				{
				}

				CWasapiStream::~CWasapiStream()
				{
					try
					{
						Close();
					}
					catch (...)
					{
					}
				}

				SAudioFormat CWasapiStream::Open()
				{
					std::lock_guard<std::mutex> lock(m_apiMutex);
					if (m_open)
						return m_format;

					try
					{
						m_commandEvent.Reset(CreateAutoResetEvent());
						m_doneEvent.Reset(CreateAutoResetEvent());
						m_bufferEvent.Reset(CreateAutoResetEvent());

						m_command = ECommand::None;
						m_commandResult = S_OK;
						m_failedStep = "";
						m_thread = std::thread(&CWasapiStream::ThreadProc, this);
						WaitForSingleObject(m_doneEvent.Get(), INFINITE);

						if (FAILED(m_commandResult))
						{
							m_thread.join();
							throw CommonLib::CComExc(m_commandResult, "WASAPI: {0} failed", std::string(m_failedStep));
						}
					}
					catch (std::exception& exc)
					{
						CommonLib::CExcBase::RegenExcT("WASAPI: failed to open {0} device '{1}'",
							ToString(m_descriptor->GetDirection()), m_descriptor->GetName(), exc);
					}

					m_open = true;
					return m_format;
				}

				void CWasapiStream::Close()
				{
					if (IsDeviceThread())
						throw CommonLib::CExcBase("WASAPI: Close() must not be called from an audio callback");

					std::lock_guard<std::mutex> lock(m_apiMutex);
					if (!m_open)
						return;

					m_command = ECommand::Close;
					SetEvent(m_commandEvent.Get());
					WaitForSingleObject(m_doneEvent.Get(), INFINITE);
					m_thread.join();
					m_open = false;
				}

				void CWasapiStream::Start()
				{
					SendCommand(ECommand::Start, "start");
				}

				void CWasapiStream::Stop()
				{
					SendCommand(ECommand::Stop, "stop");
				}

				bool CWasapiStream::IsOpen() const
				{
					return m_open;
				}

				bool CWasapiStream::IsRunning() const
				{
					return m_running;
				}

				SAudioFormat CWasapiStream::GetFormat() const
				{
					return m_open ? m_format : SAudioFormat();
				}

				uint32_t CWasapiStream::GetLatencyMs() const
				{
					return m_open ? static_cast<uint32_t>(m_latency / 10000) : 0;
				}

				const CWasapiDeviceDescriptorPtr& CWasapiStream::GetDescriptor() const
				{
					return m_descriptor;
				}

				void CWasapiStream::SendCommand(ECommand command, const char* what)
				{
					// From inside a handler callback (e.g. Stop() in OnCaptureStopped) the
					// device thread executes the command itself instead of waiting for itself.
					if (IsDeviceThread())
					{
						const HRESULT hr = ExecuteCommand(command);
						if (FAILED(hr))
							throw CommonLib::CComExc(hr, "WASAPI: failed to {0} device '{1}'", std::string(what), m_descriptor->GetName());
						return;
					}

					std::lock_guard<std::mutex> lock(m_apiMutex);
					if (!m_open)
						throw CommonLib::CExcBase("WASAPI: cannot {0} device '{1}': it is not open", std::string(what), m_descriptor->GetName());

					m_command = command;
					SetEvent(m_commandEvent.Get());
					WaitForSingleObject(m_doneEvent.Get(), INFINITE);

					if (FAILED(m_commandResult))
						throw CommonLib::CComExc(m_commandResult, "WASAPI: failed to {0} device '{1}'", std::string(what), m_descriptor->GetName());
				}

				bool CWasapiStream::IsDeviceThread() const
				{
					return m_threadId == GetCurrentThreadId();
				}

				void CWasapiStream::ThreadProc()
				{
					m_threadId = GetCurrentThreadId();

					HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
					if (FAILED(hr))
					{
						m_failedStep = "CoInitializeEx";
						m_commandResult = hr;
						m_threadId = 0;
						SetEvent(m_doneEvent.Get());
						return;
					}

					// MMCSS: keeps the thread scheduled under CPU load (llama.cpp, inference).
					DWORD taskIndex = 0;
					HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);

					const char* failedStep = "";
					hr = OpenOnDeviceThread(failedStep);
					m_failedStep = failedStep;
					m_commandResult = hr;
					SetEvent(m_doneEvent.Get());

					bool quit = FAILED(hr);   // open failed: Open() has been signalled and joins
					bool closing = false;
					while (!quit)
					{
						HANDLE handles[2] = { m_commandEvent.Get(), m_bufferEvent.Get() };
						const DWORD count = m_streaming ? 2 : 1;
						const DWORD wait = WaitForMultipleObjects(count, handles, FALSE, m_streaming ? StallTimeoutMs : INFINITE);

						if (wait == WAIT_OBJECT_0)
						{
							const ECommand command = m_command;
							m_commandResult = ExecuteCommand(command);
							closing = command == ECommand::Close;
							quit = closing;
							if (!closing)
								SetEvent(m_doneEvent.Get());
						}
						else if (wait == WAIT_OBJECT_0 + 1)
						{
							hr = m_handler->OnStreamEvent(*this);
							if (hr != S_OK)
								EndStream(hr);
						}
						else if (wait == WAIT_TIMEOUT)
						{
							UINT32 padding = 0;
							hr = m_client->GetCurrentPadding(&padding);
							if (FAILED(hr))
								EndStream(hr);
						}
						else
						{
							EndStream(HRESULT_FROM_WIN32(GetLastError()));
						}
					}

					ReleaseOnDeviceThread();
					if (mmcss != nullptr)
						AvRevertMmThreadCharacteristics(mmcss);
					CoUninitialize();
					m_threadId = 0;

					if (closing)
						SetEvent(m_doneEvent.Get());   // acknowledges Close after everything is released
				}

				HRESULT CWasapiStream::OpenOnDeviceThread(const char*& failedStep)
				{
					ComPtr<IMMDeviceEnumerator> enumerator;
					HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
					if (FAILED(hr)) { failedStep = "CoCreateInstance(MMDeviceEnumerator)"; return hr; }

					hr = enumerator->GetDevice(m_descriptor->GetEndpointId().c_str(), &m_device);
					if (FAILED(hr)) { failedStep = "IMMDeviceEnumerator::GetDevice"; return hr; }

					hr = m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(m_client.GetAddressOf()));
					if (FAILED(hr)) { failedStep = "IMMDevice::Activate(IAudioClient)"; return hr; }

					TCoTaskMemPtr<WAVEFORMATEX> mixFormat;
					hr = m_client->GetMixFormat(&mixFormat);
					if (FAILED(hr)) { failedStep = "IAudioClient::GetMixFormat"; return hr; }

					// The core works in float32 at the device's own rate and channel count.
					// If the engine format is not float, let the audio engine convert.
					WAVEFORMATEXTENSIBLE format = MakeFloat32Format(mixFormat.Get());
					DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
					if (!IsFloat32(mixFormat.Get()))
						flags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

					const bool capture = m_descriptor->GetDirection() == EAudioDirection::Capture;
					const REFERENCE_TIME bufferDuration = capture ? CaptureBufferDuration : PlaybackBufferDuration;

					hr = m_client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, bufferDuration, 0,
						reinterpret_cast<const WAVEFORMATEX*>(&format), nullptr);
					if (FAILED(hr)) { failedStep = "IAudioClient::Initialize"; return hr; }

					hr = m_client->SetEventHandle(m_bufferEvent.Get());
					if (FAILED(hr)) { failedStep = "IAudioClient::SetEventHandle"; return hr; }

					hr = m_client->GetBufferSize(&m_bufferFrames);
					if (FAILED(hr)) { failedStep = "IAudioClient::GetBufferSize"; return hr; }

					REFERENCE_TIME streamLatency = 0;
					if (FAILED(m_client->GetStreamLatency(&streamLatency)))
						streamLatency = 0;
					// What is queued ahead of the speaker: our buffer plus the engine's own latency.
					m_latency = capture ? streamLatency : streamLatency + bufferDuration;

					if (capture)
					{
						hr = m_client->GetService(IID_PPV_ARGS(&m_captureClient));
						if (FAILED(hr)) { failedStep = "IAudioClient::GetService(IAudioCaptureClient)"; return hr; }
					}
					else
					{
						hr = m_client->GetService(IID_PPV_ARGS(&m_renderClient));
						if (FAILED(hr)) { failedStep = "IAudioClient::GetService(IAudioRenderClient)"; return hr; }
					}

					m_format = SAudioFormat(format.Format.nSamplesPerSec, format.Format.nChannels);

					try
					{
						m_handler->OnStreamOpened(*this);
					}
					catch (...)
					{
						failedStep = "stream handler initialization";
						return E_OUTOFMEMORY;
					}

					return S_OK;
				}

				void CWasapiStream::ReleaseOnDeviceThread()
				{
					StopStreaming();
					m_captureClient.Reset();
					m_renderClient.Reset();
					m_client.Reset();
					m_device.Reset();
				}

				HRESULT CWasapiStream::ExecuteCommand(ECommand command)
				{
					switch (command)
					{
					case ECommand::Start:
					{
						if (m_streaming)
							return S_OK;
						if (!m_client)
							return AUDCLNT_E_NOT_INITIALIZED;

						HRESULT hr = m_handler->OnStreamStarting(*this);
						if (FAILED(hr))
							return hr;

						hr = m_client->Start();
						if (FAILED(hr))
							return hr;

						m_streaming = true;
						m_running = true;
						return S_OK;
					}
					case ECommand::Stop:
						StopStreaming();
						return S_OK;
					case ECommand::Close:
						StopStreaming();
						return S_OK;
					case ECommand::None:
						break;
					}
					return S_OK;
				}

				void CWasapiStream::StopStreaming()
				{
					if (!m_streaming)
						return;

					m_client->Stop();
					m_client->Reset();
					m_streaming = false;
					m_running = false;
				}

				void CWasapiStream::EndStream(HRESULT reason)
				{
					StopStreaming();

					std::string message;
					if (reason == S_FALSE)
						message = "end of stream";
					else if (reason == AUDCLNT_E_DEVICE_INVALIDATED)
						message = "device removed or disabled";
					else
						message = "stream error " + HResultToString(reason);

					m_handler->OnStreamEnded(message);
				}
			}
		}
	}
}
