#pragma once

#include "../AudioDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				// An MMDevice endpoint as CWasapiDeviceFactory enumerated it.
				// Keeps the UTF-16 endpoint id that IMMDeviceEnumerator::GetDevice() needs.
				class CWasapiDeviceDescriptor : public IAudioDeviceDescriptor
				{
				public:
					CWasapiDeviceDescriptor(std::wstring endpointId, std::string name, EAudioDirection direction,
						bool isDefault, SAudioFormat nativeFormat);

					const std::string& GetId() const override;
					const std::string& GetName() const override;
					const std::string& GetBackendName() const override;
					EAudioDirection GetDirection() const override;
					bool IsDefault() const override;
					SAudioFormat GetNativeFormat() const override;

					const std::wstring& GetEndpointId() const;

					static const std::string& BackendName();

				private:
					std::wstring m_endpointId;
					std::string m_id;     // UTF-8 copy of m_endpointId
					std::string m_name;
					EAudioDirection m_direction;
					bool m_isDefault;
					SAudioFormat m_nativeFormat;
				};

				typedef std::shared_ptr<const CWasapiDeviceDescriptor> CWasapiDeviceDescriptorPtr;
			}
		}
	}
}
