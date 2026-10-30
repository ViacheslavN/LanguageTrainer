#include "WasapiCommon.h"
#include "WasapiDeviceDescriptor.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				CWasapiDeviceDescriptor::CWasapiDeviceDescriptor(std::wstring endpointId, std::string name, EAudioDirection direction,
					bool isDefault, SAudioFormat nativeFormat)
					: m_endpointId(std::move(endpointId))
					, m_name(std::move(name))
					, m_direction(direction)
					, m_isDefault(isDefault)
					, m_nativeFormat(nativeFormat)
				{
					m_id = CommonLib::StringEncoding::str_w2utf8_safe(m_endpointId);
				}

				const std::string& CWasapiDeviceDescriptor::GetId() const
				{
					return m_id;
				}

				const std::string& CWasapiDeviceDescriptor::GetName() const
				{
					return m_name;
				}

				const std::string& CWasapiDeviceDescriptor::GetBackendName() const
				{
					return BackendName();
				}

				EAudioDirection CWasapiDeviceDescriptor::GetDirection() const
				{
					return m_direction;
				}

				bool CWasapiDeviceDescriptor::IsDefault() const
				{
					return m_isDefault;
				}

				SAudioFormat CWasapiDeviceDescriptor::GetNativeFormat() const
				{
					return m_nativeFormat;
				}

				const std::wstring& CWasapiDeviceDescriptor::GetEndpointId() const
				{
					return m_endpointId;
				}

				const std::string& CWasapiDeviceDescriptor::BackendName()
				{
					static const std::string name("WASAPI");
					return name;
				}
			}
		}
	}
}
