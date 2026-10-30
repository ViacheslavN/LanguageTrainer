#pragma once

#include "AudioDevice.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			// Entry point of an audio backend: enumerates the endpoints and creates devices
			// for them. One implementation per backend (miniaudio, WASAPI, a WAV-file
			// factory for tests). Thread-safe: may be called from any non-real-time thread.
			class IAudioDeviceFactory
			{
			public:
				virtual ~IAudioDeviceFactory() = default;

				virtual std::string GetName() const = 0;

				// Snapshot of the endpoints present now. Devices come and go (USB headsets),
				// so the UI calls this again when it opens the device list.
				virtual TAudioDeviceDescriptorList EnumerateDevices(EAudioDirection direction) = 0;

				// The system default endpoint, or nullptr when there is none.
				virtual IAudioDeviceDescriptorPtr GetDefaultDevice(EAudioDirection direction) = 0;

				// Looks up a device by the id saved in the settings. Returns nullptr when it
				// is not present any more; the caller then falls back to GetDefaultDevice().
				virtual IAudioDeviceDescriptorPtr FindDevice(EAudioDirection direction, const std::string& id) = 0;

				// Create a device from a descriptor this factory enumerated.
				// Throw CommonLib::CExcBase when the descriptor came from another factory or
				// has the wrong direction. The device is created closed; call Open().
				virtual IAudioCaptureDevicePtr CreateCaptureDevice(const IAudioDeviceDescriptorPtr& descriptor) = 0;
				virtual IAudioPlaybackDevicePtr CreatePlaybackDevice(const IAudioDeviceDescriptorPtr& descriptor) = 0;

				// Direction-agnostic variant: dispatches on descriptor->GetDirection().
				virtual IAudioDevicePtr CreateDevice(const IAudioDeviceDescriptorPtr& descriptor) = 0;
			};

			typedef std::shared_ptr<IAudioDeviceFactory> IAudioDeviceFactoryPtr;
		}
	}
}
