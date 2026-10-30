#pragma once

#include "WasapiCommon.h"
#include "WasapiDeviceDescriptor.h"

#include <atomic>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				class CWasapiStream;

				// Direction-specific part of a device, called by CWasapiStream on the device thread.
				class IWasapiStreamHandler
				{
				public:
					virtual ~IWasapiStreamHandler() = default;

					// After a successful open. Not real-time: may allocate.
					virtual void OnStreamOpened(CWasapiStream& stream) = 0;

					// Before IAudioClient::Start(). Not real-time. Playback prefills the buffer here.
					virtual HRESULT OnStreamStarting(CWasapiStream& stream) noexcept = 0;

					// Real-time: the WASAPI buffer event fired. Return S_OK to keep streaming,
					// S_FALSE to end the stream normally, a failure code to abort it.
					virtual HRESULT OnStreamEvent(CWasapiStream& stream) noexcept = 0;

					// The stream ended by itself (S_FALSE or an error from OnStreamEvent, device
					// invalidated). Streaming has already been stopped; not real-time.
					// Not called after IAudioDevice::Stop() or Close().
					virtual void OnStreamEnded(const std::string& reason) noexcept = 0;
				};

				// One WASAPI shared-mode, event-driven stream on a dedicated thread.
				// Every COM call is made on that thread; the public methods post a command
				// to it and wait for the result, so they can be called from any thread.
				// Failures are thrown as CommonLib::CComExc.
				class CWasapiStream
				{
				public:
					CWasapiStream(CWasapiDeviceDescriptorPtr descriptor, IWasapiStreamHandler* handler);
					~CWasapiStream();

					CWasapiStream(const CWasapiStream&) = delete;
					CWasapiStream& operator=(const CWasapiStream&) = delete;

					SAudioFormat Open();
					void Close();
					void Start();
					void Stop();

					bool IsOpen() const;
					bool IsRunning() const;
					SAudioFormat GetFormat() const;
					uint32_t GetLatencyMs() const;
					const CWasapiDeviceDescriptorPtr& GetDescriptor() const;

					// For the handler, on the device thread only.
					IAudioClient* GetAudioClient() const { return m_client.Get(); }
					IAudioCaptureClient* GetCaptureClient() const { return m_captureClient.Get(); }
					IAudioRenderClient* GetRenderClient() const { return m_renderClient.Get(); }
					UINT32 GetBufferFrames() const { return m_bufferFrames; }
					const SAudioFormat& GetStreamFormat() const { return m_format; }

				private:
					enum class ECommand
					{
						None,
						Start,
						Stop,
						Close
					};

					void ThreadProc();
					HRESULT OpenOnDeviceThread(const char*& failedStep);
					void ReleaseOnDeviceThread();
					HRESULT ExecuteCommand(ECommand command);
					void StopStreaming();
					void EndStream(HRESULT reason);
					void SendCommand(ECommand command, const char* what);
					bool IsDeviceThread() const;

				private:
					const CWasapiDeviceDescriptorPtr m_descriptor;
					IWasapiStreamHandler* const m_handler;

					std::mutex m_apiMutex;             // one public call at a time
					std::thread m_thread;
					std::atomic<DWORD> m_threadId{ 0 };
					CWinHandle m_commandEvent;         // API -> device thread
					CWinHandle m_doneEvent;            // device thread -> API
					CWinHandle m_bufferEvent;          // WASAPI -> device thread
					ECommand m_command = ECommand::None;
					HRESULT m_commandResult = S_OK;
					const char* m_failedStep = "";

					std::atomic<bool> m_open{ false };
					std::atomic<bool> m_running{ false };
					bool m_streaming = false;          // device thread only

					ComPtr<IMMDevice> m_device;
					ComPtr<IAudioClient> m_client;
					ComPtr<IAudioCaptureClient> m_captureClient;
					ComPtr<IAudioRenderClient> m_renderClient;
					SAudioFormat m_format;
					UINT32 m_bufferFrames = 0;
					REFERENCE_TIME m_latency = 0;      // 100 ns units
				};
			}
		}
	}
}
