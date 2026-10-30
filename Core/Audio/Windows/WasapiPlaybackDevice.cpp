#include "WasapiCommon.h"
#include "WasapiPlaybackDevice.h"

#include <cstring>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				CWasapiPlaybackDevice::CWasapiPlaybackDevice(CWasapiDeviceDescriptorPtr descriptor)
					: TWasapiDevice<IAudioPlaybackDevice>(std::move(descriptor))
				{
				}

				CWasapiPlaybackDevice::~CWasapiPlaybackDevice()
				{
					CloseNoThrow();
				}

				void CWasapiPlaybackDevice::Start(IAudioSource* source)
				{
					if (source == nullptr)
						throw CommonLib::CExcBase("WASAPI: Start() of playback device '{0}' needs a source", m_stream.GetDescriptor()->GetName());

					m_source = source;
					try
					{
						m_stream.Start();
					}
					catch (...)
					{
						m_source = nullptr;
						throw;
					}
				}

				uint32_t CWasapiPlaybackDevice::GetLatencyMs() const
				{
					return m_stream.GetLatencyMs();
				}

				void CWasapiPlaybackDevice::OnStreamOpened(CWasapiStream& /*stream*/)
				{
				}

				HRESULT CWasapiPlaybackDevice::OnStreamStarting(CWasapiStream& stream) noexcept
				{
					m_endOfStream = false;
					m_silenceQueued = 0;

					// Prefill the whole buffer with silence so the first period does not glitch.
					IAudioRenderClient* render = stream.GetRenderClient();
					BYTE* data = nullptr;
					HRESULT hr = render->GetBuffer(stream.GetBufferFrames(), &data);
					if (FAILED(hr))
						return hr;
					return render->ReleaseBuffer(stream.GetBufferFrames(), AUDCLNT_BUFFERFLAGS_SILENT);
				}

				HRESULT CWasapiPlaybackDevice::OnStreamEvent(CWasapiStream& stream) noexcept
				{
					IAudioClient* client = stream.GetAudioClient();
					IAudioRenderClient* render = stream.GetRenderClient();
					const UINT32 bufferFrames = stream.GetBufferFrames();
					const SAudioFormat& format = stream.GetStreamFormat();

					UINT32 padding = 0;
					HRESULT hr = client->GetCurrentPadding(&padding);
					if (FAILED(hr))
						return hr;

					if (m_endOfStream && padding <= m_silenceQueued)
						return S_FALSE;   // everything the source produced has been played

					const UINT32 available = bufferFrames - padding;
					if (available == 0)
						return S_OK;

					BYTE* data = nullptr;
					hr = render->GetBuffer(available, &data);
					if (FAILED(hr))
						return hr;

					if (m_endOfStream)
					{
						m_silenceQueued = (std::min)(bufferFrames, m_silenceQueued + available);
						return render->ReleaseBuffer(available, AUDCLNT_BUFFERFLAGS_SILENT);
					}

					float* buffer = reinterpret_cast<float*>(data);
					IAudioSource* source = m_source;
					const size_t written = source != nullptr ? (std::min)(source->OnRender(buffer, available, format), size_t(available)) : 0;
					if (written < available)
					{
						std::memset(buffer + format.SamplesFromFrames(written), 0, format.SamplesFromFrames(available - written) * sizeof(float));
						m_endOfStream = true;
						m_silenceQueued = UINT32(available - written);
					}

					return render->ReleaseBuffer(available, 0);
				}

				void CWasapiPlaybackDevice::OnStreamEnded(const std::string& reason) noexcept
				{
					IAudioSource* source = m_source.exchange(nullptr);
					if (source != nullptr)
						source->OnRenderStopped(reason);
				}
			}
		}
	}
}
