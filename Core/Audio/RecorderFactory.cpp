#include "RecorderFactory.h"
#include "AudioRecorder.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			CRecorderFactory::CRecorderFactory(IAudioDeviceFactoryPtr deviceFactory)
				: m_deviceFactory(std::move(deviceFactory))
			{
				if (!m_deviceFactory)
					throw CommonLib::CExcBase("RecorderFactory: the device factory is null");
			}

			TAudioDeviceDescriptorList CRecorderFactory::GetDevices()
			{
				return m_deviceFactory->EnumerateDevices(EAudioDirection::Capture);
			}

			IAudioDeviceDescriptorPtr CRecorderFactory::GetDefaultDevice()
			{
				return m_deviceFactory->GetDefaultDevice(EAudioDirection::Capture);
			}

			IAudioDeviceDescriptorPtr CRecorderFactory::FindDevice(const std::string& id)
			{
				return m_deviceFactory->FindDevice(EAudioDirection::Capture, id);
			}

			IRecorderPtr CRecorderFactory::CreateRecorder(const IAudioDeviceDescriptorPtr& descriptor)
			{
				try
				{
					std::shared_ptr<CRecorder> recorder = std::make_shared<CRecorder>();
					recorder->SetCaptureDevice(m_deviceFactory->CreateCaptureDevice(descriptor));
					return recorder;
				}
				catch (std::exception& exc)
				{
					CommonLib::CExcBase::RegenExcT("RecorderFactory: failed to create a recorder for '{0}'",
						descriptor ? descriptor->GetName() : std::string("<null>"), exc);
				}
				return nullptr;
			}

			IRecorderPtr CRecorderFactory::CreateDefaultRecorder()
			{
				IAudioDeviceDescriptorPtr descriptor = GetDefaultDevice();
				if (!descriptor)
					throw CommonLib::CExcBase("RecorderFactory: there is no default microphone");
				return CreateRecorder(descriptor);
			}

			IRecorderFactoryPtr CreateRecorderFactory(IAudioDeviceFactoryPtr deviceFactory)
			{
				return std::make_shared<CRecorderFactory>(std::move(deviceFactory));
			}
		}
	}
}
