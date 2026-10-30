#pragma once

#include "Recorder.h"
#include "AudioDeviceFactory.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Portable IRecorderFactory: microphones from any IAudioDeviceFactory, recorders are CRecorder.
			class CRecorderFactory final : public IRecorderFactory
			{
			public:
				explicit CRecorderFactory(IAudioDeviceFactoryPtr deviceFactory);

				TAudioDeviceDescriptorList GetDevices() override;
				IAudioDeviceDescriptorPtr GetDefaultDevice() override;
				IAudioDeviceDescriptorPtr FindDevice(const std::string& id) override;
				IRecorderPtr CreateRecorder(const IAudioDeviceDescriptorPtr& descriptor) override;
				IRecorderPtr CreateDefaultRecorder() override;

			private:
				IAudioDeviceFactoryPtr m_deviceFactory;
			};

			IRecorderFactoryPtr CreateRecorderFactory(IAudioDeviceFactoryPtr deviceFactory);
		}
	}
}
