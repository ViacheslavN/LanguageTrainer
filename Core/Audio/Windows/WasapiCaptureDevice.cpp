#include "WasapiCommon.h"
#include "WasapiCaptureDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				CWasapiCaptureDevice::CWasapiCaptureDevice(CWasapiDeviceDescriptorPtr descriptor)
					: TWasapiDevice<IAudioCaptureDevice>(std::move(descriptor))
				{
				}

				CWasapiCaptureDevice::~CWasapiCaptureDevice()
				{
					CloseNoThrow();
				}

				void CWasapiCaptureDevice::Start(IAudioSink* sink)
				{
					if (sink == nullptr)
						throw CommonLib::CExcBase("WASAPI: Start() of capture device '{0}' needs a sink", m_stream.GetDescriptor()->GetName());

					m_sink = sink;
					try
					{
						m_stream.Start();
					}
					catch (...)
					{
						m_sink = nullptr;
						throw;
					}
				}

				void CWasapiCaptureDevice::OnStreamOpened(CWasapiStream& stream)
				{
					m_silence.assign(stream.GetStreamFormat().SamplesFromFrames(stream.GetBufferFrames()), 0.0f);
				}

				HRESULT CWasapiCaptureDevice::OnStreamStarting(CWasapiStream& /*stream*/) noexcept
				{
					return S_OK;
				}

				HRESULT CWasapiCaptureDevice::OnStreamEvent(CWasapiStream& stream) noexcept
				{
					IAudioCaptureClient* capture = stream.GetCaptureClient();
					IAudioSink* sink = m_sink;
					const SAudioFormat& format = stream.GetStreamFormat();

					UINT32 packetFrames = 0;
					HRESULT hr = capture->GetNextPacketSize(&packetFrames);
					while (SUCCEEDED(hr) && packetFrames > 0)
					{
						BYTE* data = nullptr;
						UINT32 frames = 0;
						DWORD flags = 0;
						hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
						if (FAILED(hr))
							return hr;
						if (hr == AUDCLNT_S_BUFFER_EMPTY)
							break;   // nothing to release

						if (frames > 0 && sink != nullptr)
						{
							const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0
								&& format.SamplesFromFrames(frames) <= m_silence.size();
							const float* samples = silent ? m_silence.data() : reinterpret_cast<const float*>(data);
							sink->OnCapture(samples, frames, format);
						}

						hr = capture->ReleaseBuffer(frames);
						if (FAILED(hr))
							return hr;

						hr = capture->GetNextPacketSize(&packetFrames);
					}
					return SUCCEEDED(hr) ? S_OK : hr;
				}

				void CWasapiCaptureDevice::OnStreamEnded(const std::string& reason) noexcept
				{
					IAudioSink* sink = m_sink.exchange(nullptr);
					if (sink != nullptr)
						sink->OnCaptureStopped(reason);
				}
			}
		}
	}
}
