#pragma once

#include "AudioTypes.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Threading contract for the whole file
			// -------------------------------------
			// OnCapture() and OnRender() are called on the backend's real-time audio thread.
			// Implementations must not block, lock a mutex, allocate, log or throw there:
			// copy the data into a lock-free ring buffer and return. Everything else
			// (resampling, silence detection, UI events) happens on a worker thread.
			//
			// The other methods may throw CommonLib::CExcBase (open failures, unsupported
			// format, device gone) and are not real-time safe.

			// Describes one endpoint as the factory enumerated it. Immutable, cheap to copy
			// around by pointer. A backend implementation keeps its native identity here
			// (ma_device_id, an IMMDevice id string, ...), which is why it is an interface
			// and not a plain struct: only the factory that made it can turn it into a device.
			class IAudioDeviceDescriptor
			{
			public:
				virtual ~IAudioDeviceDescriptor() = default;

				// Stable across runs where the OS allows it; store this in the settings and
				// look the device up again with IAudioDeviceFactory::FindDevice().
				virtual const std::string& GetId() const = 0;
				virtual const std::string& GetName() const = 0;      // UTF-8, for the UI
				virtual const std::string& GetBackendName() const = 0; // "WASAPI", "CoreAudio", "WAV file", ...
				virtual EAudioDirection GetDirection() const = 0;
				virtual bool IsDefault() const = 0;
				virtual SAudioFormat GetNativeFormat() const = 0;   // the device's mixer format, typically 48000 Hz
			};

			typedef std::shared_ptr<const IAudioDeviceDescriptor> IAudioDeviceDescriptorPtr;
			typedef std::vector<IAudioDeviceDescriptorPtr> TAudioDeviceDescriptorList;

			// Receives captured audio. Implemented by the recorder.
			class IAudioSink
			{
			public:
				virtual ~IAudioSink() = default;

				// Real-time thread. 'frames' frames of interleaved float samples in 'format'.
				virtual void OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept = 0;

				// The device stopped by itself (unplugged, disabled, driver error); not called
				// after Stop(). May come on the device's own thread, but outside real-time
				// processing: locking and allocating are fine, Stop()/Start() may be called,
				// Close() must not. No more OnCapture() follows.
				virtual void OnCaptureStopped(const std::string& reason) noexcept = 0;
			};

			// Produces audio for playback. Implemented by the player (TTS output, recorded takes).
			class IAudioSource
			{
			public:
				virtual ~IAudioSource() = default;

				// Real-time thread. Fill 'frames' frames of 'buffer' in 'format'.
				// Returns the number of frames written; fewer than requested means the end
				// of the stream (the device fills the rest with silence and stops).
				virtual size_t OnRender(float* buffer, size_t frames, const SAudioFormat& format) noexcept = 0;

				// Playback reached the end of the stream (reason "end of stream") or the device
				// stopped by itself; not called after Stop(). Same thread rules as
				// IAudioSink::OnCaptureStopped().
				virtual void OnRenderStopped(const std::string& reason) noexcept = 0;
			};

			// What capture and playback devices have in common.
			// Lifecycle: Open() -> Start() -> Stop() -> Close(); Start/Stop may repeat.
			// The device is bound to its descriptor for life; to switch devices, create a new one.
			class IAudioDevice
			{
			public:
				virtual ~IAudioDevice() = default;

				virtual IAudioDeviceDescriptorPtr GetDescriptor() const = 0;

				// Opens the device in its native (mixer) format and returns that format.
				virtual SAudioFormat Open() = 0;
				virtual void Close() = 0;

				// Returns only after the last real-time callback has finished, so the
				// sink or source passed to Start() may be destroyed after Stop().
				virtual void Stop() = 0;

				virtual bool IsOpen() const = 0;
				virtual bool IsRunning() const = 0;
				virtual SAudioFormat GetFormat() const = 0;
			};

			typedef std::shared_ptr<IAudioDevice> IAudioDevicePtr;

			// A microphone.
			class IAudioCaptureDevice : public IAudioDevice
			{
			public:
				virtual ~IAudioCaptureDevice() = default;

				// The sink must stay alive until Stop() returns.
				virtual void Start(IAudioSink* sink) = 0;
			};

			typedef std::shared_ptr<IAudioCaptureDevice> IAudioCaptureDevicePtr;

			// A speaker.
			class IAudioPlaybackDevice : public IAudioDevice
			{
			public:
				virtual ~IAudioPlaybackDevice() = default;

				// The source must stay alive until Stop() returns.
				virtual void Start(IAudioSource* source) = 0;

				// Output latency reported by the backend, for aligning the lip-sync level
				// track with what the user actually hears.
				virtual uint32_t GetLatencyMs() const = 0;
			};

			typedef std::shared_ptr<IAudioPlaybackDevice> IAudioPlaybackDevicePtr;
		}
	}
}
