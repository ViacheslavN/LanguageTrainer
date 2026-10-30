#include "AudioPlayerFactory.h"
#include "AudioPlayer.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			CAudioPlayerFactory::CAudioPlayerFactory(IAudioDeviceFactoryPtr deviceFactory)
				: m_deviceFactory(std::move(deviceFactory))
			{
				if (!m_deviceFactory)
					throw CommonLib::CExcBase("AudioPlayerFactory: the device factory is null");
			}

			TAudioDeviceDescriptorList CAudioPlayerFactory::GetDevices()
			{
				return m_deviceFactory->EnumerateDevices(EAudioDirection::Playback);
			}

			IAudioDeviceDescriptorPtr CAudioPlayerFactory::GetDefaultDevice()
			{
				return m_deviceFactory->GetDefaultDevice(EAudioDirection::Playback);
			}

			IAudioDeviceDescriptorPtr CAudioPlayerFactory::FindDevice(const std::string& id)
			{
				return m_deviceFactory->FindDevice(EAudioDirection::Playback, id);
			}

			IAudioPlayerPtr CAudioPlayerFactory::CreatePlayer(const IAudioDeviceDescriptorPtr& descriptor)
			{
				try
				{
					std::shared_ptr<CAudioPlayer> player = std::make_shared<CAudioPlayer>();
					player->SetPlaybackDevice(m_deviceFactory->CreatePlaybackDevice(descriptor));
					return player;
				}
				catch (std::exception& exc)
				{
					CommonLib::CExcBase::RegenExcT("AudioPlayerFactory: failed to create a player for '{0}'",
						descriptor ? descriptor->GetName() : std::string("<null>"), exc);
				}
				return nullptr;
			}

			IAudioPlayerPtr CAudioPlayerFactory::CreateDefaultPlayer()
			{
				IAudioDeviceDescriptorPtr descriptor = GetDefaultDevice();
				if (!descriptor)
					throw CommonLib::CExcBase("AudioPlayerFactory: there is no default playback device");
				return CreatePlayer(descriptor);
			}

			IAudioPlayerFactoryPtr CreateAudioPlayerFactory(IAudioDeviceFactoryPtr deviceFactory)
			{
				return std::make_shared<CAudioPlayerFactory>(std::move(deviceFactory));
			}
		}
	}
}
