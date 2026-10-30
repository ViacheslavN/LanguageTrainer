#pragma once

// Common includes and helpers of the WASAPI backend. Windows only.
// CommonLib.h comes first: it pulls in <winsock2.h> before <windows.h>.
#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"
#include "CommonLib/exception/ComExc.h"
#include "CommonLib/str/StringEncoding.h"

#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>

#include <mutex>
#include <string>

#include "../AudioTypes.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				using Microsoft::WRL::ComPtr;

				// Joins the multithreaded apartment for the lifetime of the object.
				// A thread already in an STA (a WPF/WinForms UI thread) stays there:
				// RPC_E_CHANGED_MODE is accepted, the MMDevice API works in both.
				class CComInit
				{
				public:
					CComInit();
					~CComInit();

					CComInit(const CComInit&) = delete;
					CComInit& operator=(const CComInit&) = delete;

				private:
					bool m_uninitialize = false;
				};

				// Owns a Win32 HANDLE (events here).
				class CWinHandle
				{
				public:
					CWinHandle() = default;
					explicit CWinHandle(HANDLE handle) : m_handle(handle) {}
					~CWinHandle() { Reset(); }

					CWinHandle(const CWinHandle&) = delete;
					CWinHandle& operator=(const CWinHandle&) = delete;

					void Reset(HANDLE handle = nullptr);
					HANDLE Get() const { return m_handle; }
					explicit operator bool() const { return m_handle != nullptr; }

				private:
					HANDLE m_handle = nullptr;
				};

				// Frees memory returned by COM (CoTaskMemAlloc): mix formats, device ids.
				template<class T>
				class TCoTaskMemPtr
				{
				public:
					TCoTaskMemPtr() = default;
					~TCoTaskMemPtr() { CoTaskMemFree(m_ptr); }

					TCoTaskMemPtr(const TCoTaskMemPtr&) = delete;
					TCoTaskMemPtr& operator=(const TCoTaskMemPtr&) = delete;

					T** operator&() { CoTaskMemFree(m_ptr); m_ptr = nullptr; return &m_ptr; }
					T* operator->() const { return m_ptr; }
					T* Get() const { return m_ptr; }

				private:
					T* m_ptr = nullptr;
				};

				// Creates an auto-reset event or throws CommonLib::CWinExc.
				HANDLE CreateAutoResetEvent();

				// Throws CommonLib::CComExc when hr is a failure code.
				void ThrowIfFailed(HRESULT hr, const char* what);

				std::string HResultToString(HRESULT hr);

				EDataFlow ToDataFlow(EAudioDirection direction);

				// The device format reduced to what the core uses: rate and channel count.
				SAudioFormat ToAudioFormat(const WAVEFORMATEX* format);

				// true for 32-bit IEEE float, plain or WAVE_FORMAT_EXTENSIBLE.
				bool IsFloat32(const WAVEFORMATEX* format);

				// 32-bit float, interleaved, same rate, channels and channel mask as 'mixFormat'.
				WAVEFORMATEXTENSIBLE MakeFloat32Format(const WAVEFORMATEX* mixFormat);

				// Friendly name of an endpoint ("Microphone (USB Audio Device)"), UTF-8.
				std::string GetFriendlyName(IMMDevice* device);

				// Endpoint id as UTF-16 (what IMMDeviceEnumerator::GetDevice takes).
				std::wstring GetDeviceId(IMMDevice* device);
			}
		}
	}
}
