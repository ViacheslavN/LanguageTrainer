#pragma once

#include "WasapiDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				// A microphone through WASAPI shared mode, float32 at the device's mix rate.
				class CWasapiCaptureDevice final : public TWasapiDevice<IAudioCaptureDevice>
				{
				public:
					explicit CWasapiCaptureDevice(CWasapiDeviceDescriptorPtr descriptor);
					~CWasapiCaptureDevice() override;

					void Start(IAudioSink* sink) override;

				private:
					void OnStreamOpened(CWasapiStream& stream) override;
					HRESULT OnStreamStarting(CWasapiStream& stream) noexcept override;
					HRESULT OnStreamEvent(CWasapiStream& stream) noexcept override;
					void OnStreamEnded(const std::string& reason) noexcept override;

				private:
					std::atomic<IAudioSink*> m_sink{ nullptr };
					std::vector<float> m_silence;  // handed to the sink for AUDCLNT_BUFFERFLAGS_SILENT packets
				};
			}
		}
	}
}
