#pragma once

#include "Player.h"
#include "AudioDeviceFactory.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Portable IAudioPlayerFactory: the devices come from any IAudioDeviceFactory
			// (WASAPI on Windows), the players are CAudioPlayer.
			class CAudioPlayerFactory final : public IAudioPlayerFactory
			{
			public:
				explicit CAudioPlayerFactory(IAudioDeviceFactoryPtr deviceFactory);

				TAudioDeviceDescriptorList GetDevices() override;
				IAudioDeviceDescriptorPtr GetDefaultDevice() override;
				IAudioDeviceDescriptorPtr FindDevice(const std::string& id) override;
				IAudioPlayerPtr CreatePlayer(const IAudioDeviceDescriptorPtr& descriptor) override;
				IAudioPlayerPtr CreateDefaultPlayer() override;

			private:
				IAudioDeviceFactoryPtr m_deviceFactory;
			};

			IAudioPlayerFactoryPtr CreateAudioPlayerFactory(IAudioDeviceFactoryPtr deviceFactory);
		}
	}
}
