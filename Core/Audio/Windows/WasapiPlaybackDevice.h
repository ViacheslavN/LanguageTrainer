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
				// A speaker through WASAPI shared mode, float32 at the device's mix rate.
				// When the source returns fewer frames than asked (end of stream), the device
				// keeps feeding silence until the queued audio has been played, then stops
				// and calls IAudioSource::OnRenderStopped("end of stream").
				class CWasapiPlaybackDevice final : public TWasapiDevice<IAudioPlaybackDevice>
				{
				public:
					explicit CWasapiPlaybackDevice(CWasapiDeviceDescriptorPtr descriptor);
					~CWasapiPlaybackDevice() override;

					void Start(IAudioSource* source) override;
					uint32_t GetLatencyMs() const override;

				private:
					void OnStreamOpened(CWasapiStream& stream) override;
					HRESULT OnStreamStarting(CWasapiStream& stream) noexcept override;
					HRESULT OnStreamEvent(CWasapiStream& stream) noexcept override;
					void OnStreamEnded(const std::string& reason) noexcept override;

				private:
					std::atomic<IAudioSource*> m_source{ nullptr };
					bool m_endOfStream = false;   // device thread only
					UINT32 m_silenceQueued = 0;   // frames of silence queued after the end of the stream
				};
			}
		}
	}
}
