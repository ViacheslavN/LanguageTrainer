#include "WasapiCommon.h"

#include "CommonLib/exception/WinExc.h"

#include <propsys.h>
#include <propvarutil.h>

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
					// Defined here rather than through <initguid.h> + ksmedia.h /
					// functiondiscoverykeys_devpkey.h, so no translation unit has to
					// instantiate those headers' GUIDs.
					const GUID SubtypeIeeeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
					const PROPERTYKEY DeviceFriendlyNameKey = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
				}

				CComInit::CComInit()
				{
					const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
					if (SUCCEEDED(hr))
						m_uninitialize = true;          // S_OK or S_FALSE: must be balanced
					else if (hr != RPC_E_CHANGED_MODE)   // already an STA thread: usable as it is
						throw CommonLib::CComExc(hr, "WASAPI: CoInitializeEx failed");
				}

				CComInit::~CComInit()
				{
					if (m_uninitialize)
						CoUninitialize();
				}

				void CWinHandle::Reset(HANDLE handle)
				{
					if (m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE)
						CloseHandle(m_handle);
					m_handle = handle;
				}

				HANDLE CreateAutoResetEvent()
				{
					HANDLE handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
					if (handle == nullptr)
						throw CommonLib::CWinExc("WASAPI: CreateEvent failed");
					return handle;
				}

				void ThrowIfFailed(HRESULT hr, const char* what)
				{
					if (FAILED(hr))
						throw CommonLib::CComExc(hr, "WASAPI: {0} failed", std::string(what));
				}

				std::string HResultToString(HRESULT hr)
				{
					char code[16] = {};
					snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(hr));
					return std::string(code) + " " + CommonLib::CComExc::GetComErrorDesc(hr);
				}

				EDataFlow ToDataFlow(EAudioDirection direction)
				{
					return direction == EAudioDirection::Capture ? eCapture : eRender;
				}

				SAudioFormat ToAudioFormat(const WAVEFORMATEX* format)
				{
					if (format == nullptr)
						return SAudioFormat();
					return SAudioFormat(format->nSamplesPerSec, format->nChannels);
				}

				bool IsFloat32(const WAVEFORMATEX* format)
				{
					if (format == nullptr || format->wBitsPerSample != 32)
						return false;
					if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
						return true;
					if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE && format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
					{
						const WAVEFORMATEXTENSIBLE* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
						return IsEqualGUID(ext->SubFormat, SubtypeIeeeFloat) != FALSE;
					}
					return false;
				}

				WAVEFORMATEXTENSIBLE MakeFloat32Format(const WAVEFORMATEX* mixFormat)
				{
					WAVEFORMATEXTENSIBLE result = {};
					result.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
					result.Format.nChannels = mixFormat->nChannels;
					result.Format.nSamplesPerSec = mixFormat->nSamplesPerSec;
					result.Format.wBitsPerSample = 32;
					result.Format.nBlockAlign = static_cast<WORD>(result.Format.nChannels * sizeof(float));
					result.Format.nAvgBytesPerSec = result.Format.nSamplesPerSec * result.Format.nBlockAlign;
					result.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
					result.Samples.wValidBitsPerSample = 32;
					result.SubFormat = SubtypeIeeeFloat;

					if (mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mixFormat->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
						result.dwChannelMask = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mixFormat)->dwChannelMask;
					else
						result.dwChannelMask = mixFormat->nChannels == 1 ? SPEAKER_FRONT_CENTER : (mixFormat->nChannels == 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT) : 0);

					return result;
				}

				std::string GetFriendlyName(IMMDevice* device)
				{
					ComPtr<IPropertyStore> props;
					ThrowIfFailed(device->OpenPropertyStore(STGM_READ, &props), "IMMDevice::OpenPropertyStore");

					PROPVARIANT value;
					PropVariantInit(&value);
					ThrowIfFailed(props->GetValue(DeviceFriendlyNameKey, &value), "IPropertyStore::GetValue(FriendlyName)");

					std::string name;
					if (value.vt == VT_LPWSTR && value.pwszVal != nullptr)
						name = CommonLib::StringEncoding::str_w2utf8_safe(value.pwszVal);
					PropVariantClear(&value);
					return name;
				}

				std::wstring GetDeviceId(IMMDevice* device)
				{
					TCoTaskMemPtr<WCHAR> id;
					ThrowIfFailed(device->GetId(&id), "IMMDevice::GetId");
					return id.Get() != nullptr ? std::wstring(id.Get()) : std::wstring();
				}
			}
		}
	}
}
