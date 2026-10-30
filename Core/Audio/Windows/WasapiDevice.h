#pragma once

#include "WasapiStream.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace audio
		{
			namespace windows
			{
				// The IAudioDevice part shared by the capture and playback devices:
				// everything is forwarded to the CWasapiStream.
				// A derived class must call CloseNoThrow() in its destructor: the stream
				// calls back into the derived class while it runs.
				template<class TInterface>
				class TWasapiDevice : public TInterface, protected IWasapiStreamHandler
				{
				public:
					explicit TWasapiDevice(CWasapiDeviceDescriptorPtr descriptor)
						: m_stream(std::move(descriptor), this)
					{
					}

					IAudioDeviceDescriptorPtr GetDescriptor() const override { return m_stream.GetDescriptor(); }
					SAudioFormat Open() override { return m_stream.Open(); }
					void Close() override { m_stream.Close(); }
					void Stop() override { m_stream.Stop(); }
					bool IsOpen() const override { return m_stream.IsOpen(); }
					bool IsRunning() const override { return m_stream.IsRunning(); }
					SAudioFormat GetFormat() const override { return m_stream.GetFormat(); }

				protected:
					void CloseNoThrow() noexcept
					{
						try
						{
							m_stream.Close();
						}
						catch (...)
						{
						}
					}

				protected:
					CWasapiStream m_stream;
				};
			}
		}
	}
}
