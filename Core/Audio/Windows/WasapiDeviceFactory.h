#pragma once

#include "../AudioDeviceFactory.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				// IAudioDeviceFactory over the Windows MMDevice API / WASAPI shared mode.
				// Stateless: every call enumerates afresh, so it always sees the devices
				// present now. Methods may be called from any thread, STA or MTA.
				class CWasapiDeviceFactory final : public IAudioDeviceFactory
				{
				public:
					std::string GetName() const override;
					TAudioDeviceDescriptorList EnumerateDevices(EAudioDirection direction) override;
					IAudioDeviceDescriptorPtr GetDefaultDevice(EAudioDirection direction) override;
					IAudioDeviceDescriptorPtr FindDevice(EAudioDirection direction, const std::string& id) override;

					IAudioCaptureDevicePtr CreateCaptureDevice(const IAudioDeviceDescriptorPtr& descriptor) override;
					IAudioPlaybackDevicePtr CreatePlaybackDevice(const IAudioDeviceDescriptorPtr& descriptor) override;
					IAudioDevicePtr CreateDevice(const IAudioDeviceDescriptorPtr& descriptor) override;
				};

				IAudioDeviceFactoryPtr CreateWasapiDeviceFactory();
			}
		}
	}
}
