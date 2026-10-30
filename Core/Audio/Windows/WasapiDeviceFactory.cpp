#include "WasapiCommon.h"
#include "WasapiDeviceFactory.h"
#include "WasapiDeviceDescriptor.h"
#include "WasapiCaptureDevice.h"
#include "WasapiPlaybackDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				namespace
				{
					ComPtr<IMMDeviceEnumerator> CreateEnumerator()
					{
						ComPtr<IMMDeviceEnumerator> enumerator;
						ThrowIfFailed(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator)),
							"CoCreateInstance(MMDeviceEnumerator)");
						return enumerator;
					}

					// Id of the default endpoint, or empty when there is none.
					std::wstring GetDefaultEndpointId(IMMDeviceEnumerator* enumerator, EAudioDirection direction)
					{
						ComPtr<IMMDevice> device;
						const HRESULT hr = enumerator->GetDefaultAudioEndpoint(ToDataFlow(direction), eConsole, &device);
						if (hr == E_NOTFOUND || hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
							return std::wstring();
						ThrowIfFailed(hr, "IMMDeviceEnumerator::GetDefaultAudioEndpoint");
						return GetDeviceId(device.Get());
					}

					// The engine (mix) format, or an invalid format if the client cannot be activated:
					// a device that is listed but busy or broken still shows up in the list.
					SAudioFormat QueryNativeFormat(IMMDevice* device)
					{
						ComPtr<IAudioClient> client;
						if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(client.GetAddressOf()))))
							return SAudioFormat();

						TCoTaskMemPtr<WAVEFORMATEX> mixFormat;
						if (FAILED(client->GetMixFormat(&mixFormat)))
							return SAudioFormat();
						return ToAudioFormat(mixFormat.Get());
					}

					CWasapiDeviceDescriptorPtr MakeDescriptor(IMMDevice* device, EAudioDirection direction, const std::wstring& defaultId)
					{
						std::wstring endpointId = GetDeviceId(device);
						const bool isDefault = !defaultId.empty() && endpointId == defaultId;
						return std::make_shared<CWasapiDeviceDescriptor>(std::move(endpointId), GetFriendlyName(device),
							direction, isDefault, QueryNativeFormat(device));
					}

					CWasapiDeviceDescriptorPtr CheckDescriptor(const IAudioDeviceDescriptorPtr& descriptor, EAudioDirection direction)
					{
						if (!descriptor)
							throw CommonLib::CExcBase("WASAPI: device descriptor is null");

						CWasapiDeviceDescriptorPtr wasapi = std::dynamic_pointer_cast<const CWasapiDeviceDescriptor>(descriptor);
						if (!wasapi)
							throw CommonLib::CExcBase("WASAPI: device '{0}' belongs to the '{1}' backend", descriptor->GetName(), descriptor->GetBackendName());

						if (wasapi->GetDirection() != direction)
							throw CommonLib::CExcBase("WASAPI: device '{0}' is a {1} device, not a {2} device",
								wasapi->GetName(), std::string(ToString(wasapi->GetDirection())), std::string(ToString(direction)));

						return wasapi;
					}
				}

				std::string CWasapiDeviceFactory::GetName() const
				{
					return CWasapiDeviceDescriptor::BackendName();
				}

				TAudioDeviceDescriptorList CWasapiDeviceFactory::EnumerateDevices(EAudioDirection direction)
				{
					TAudioDeviceDescriptorList result;
					try
					{
						CComInit com;
						ComPtr<IMMDeviceEnumerator> enumerator = CreateEnumerator();
						const std::wstring defaultId = GetDefaultEndpointId(enumerator.Get(), direction);

						ComPtr<IMMDeviceCollection> collection;
						ThrowIfFailed(enumerator->EnumAudioEndpoints(ToDataFlow(direction), DEVICE_STATE_ACTIVE, &collection),
							"IMMDeviceEnumerator::EnumAudioEndpoints");

						UINT count = 0;
						ThrowIfFailed(collection->GetCount(&count), "IMMDeviceCollection::GetCount");
						result.reserve(count);

						for (UINT i = 0; i < count; ++i)
						{
							ComPtr<IMMDevice> device;
							ThrowIfFailed(collection->Item(i, &device), "IMMDeviceCollection::Item");
							result.push_back(MakeDescriptor(device.Get(), direction, defaultId));
						}
					}
					catch (std::exception& exc)
					{
						CommonLib::CExcBase::RegenExcT("WASAPI: failed to enumerate {0} devices", std::string(ToString(direction)), exc);
					}
					return result;
				}

				IAudioDeviceDescriptorPtr CWasapiDeviceFactory::GetDefaultDevice(EAudioDirection direction)
				{
					try
					{
						CComInit com;
						ComPtr<IMMDeviceEnumerator> enumerator = CreateEnumerator();

						ComPtr<IMMDevice> device;
						const HRESULT hr = enumerator->GetDefaultAudioEndpoint(ToDataFlow(direction), eConsole, &device);
						if (hr == E_NOTFOUND || hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
							return nullptr;
						ThrowIfFailed(hr, "IMMDeviceEnumerator::GetDefaultAudioEndpoint");

						return MakeDescriptor(device.Get(), direction, GetDeviceId(device.Get()));
					}
					catch (std::exception& exc)
					{
						CommonLib::CExcBase::RegenExcT("WASAPI: failed to get the default {0} device", std::string(ToString(direction)), exc);
					}
					return nullptr;
				}

				IAudioDeviceDescriptorPtr CWasapiDeviceFactory::FindDevice(EAudioDirection direction, const std::string& id)
				{
					if (id.empty())
						return nullptr;

					try
					{
						for (const IAudioDeviceDescriptorPtr& descriptor : EnumerateDevices(direction))
						{
							if (descriptor->GetId() == id)
								return descriptor;
						}
					}
					catch (std::exception& exc)
					{
						CommonLib::CExcBase::RegenExcT("WASAPI: failed to find {0} device '{1}'", std::string(ToString(direction)), id, exc);
					}
					return nullptr;
				}

				IAudioCaptureDevicePtr CWasapiDeviceFactory::CreateCaptureDevice(const IAudioDeviceDescriptorPtr& descriptor)
				{
					return std::make_shared<CWasapiCaptureDevice>(CheckDescriptor(descriptor, EAudioDirection::Capture));
				}

				IAudioPlaybackDevicePtr CWasapiDeviceFactory::CreatePlaybackDevice(const IAudioDeviceDescriptorPtr& descriptor)
				{
					return std::make_shared<CWasapiPlaybackDevice>(CheckDescriptor(descriptor, EAudioDirection::Playback));
				}

				IAudioDevicePtr CWasapiDeviceFactory::CreateDevice(const IAudioDeviceDescriptorPtr& descriptor)
				{
					if (!descriptor)
						throw CommonLib::CExcBase("WASAPI: device descriptor is null");

					if (descriptor->GetDirection() == EAudioDirection::Capture)
						return CreateCaptureDevice(descriptor);
					return CreatePlaybackDevice(descriptor);
				}

				IAudioDeviceFactoryPtr CreateWasapiDeviceFactory()
				{
					return std::make_shared<CWasapiDeviceFactory>();
				}
			}
		}
	}
}
