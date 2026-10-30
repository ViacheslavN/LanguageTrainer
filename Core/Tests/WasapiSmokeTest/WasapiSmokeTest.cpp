// Manual smoke test of the WASAPI backend:
//   1. lists capture and playback devices,
//   2. records 3 seconds from the default microphone (prints the level),
//   3. plays the recording back on the default speaker.
// Run it from a console: WasapiSmokeTest.exe

#include "Core/Audio/Windows/WasapiCommon.h"
#include "Core/Audio/Windows/WasapiDeviceFactory.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

using namespace LanguageTrainer::core::audio;

namespace
{
	// Fixed-size buffer: the real-time callback only copies and bumps an index.
	class CRecordSink : public IAudioSink
	{
	public:
		CRecordSink(SAudioFormat format, uint32_t seconds)
			: m_format(format), m_samples(format.SamplesFromFrames(format.FramesFromMilliseconds(seconds * 1000)))
		{
		}

		void OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept override
		{
			const size_t count = format.SamplesFromFrames(frames);
			const size_t pos = m_written.load(std::memory_order_relaxed);
			const size_t n = (std::min)(count, m_samples.size() - pos);
			std::copy(samples, samples + n, m_samples.begin() + pos);
			m_written.store(pos + n, std::memory_order_release);
		}

		void OnCaptureStopped(const std::string& reason) noexcept override
		{
			std::printf("capture stopped: %s\n", reason.c_str());
			m_stopped = true;
		}

		bool IsFull() const { return m_written.load(std::memory_order_acquire) >= m_samples.size(); }
		size_t Written() const { return m_written.load(std::memory_order_acquire); }
		bool IsStopped() const { return m_stopped; }
		const std::vector<float>& Samples() const { return m_samples; }
		const SAudioFormat& Format() const { return m_format; }

	private:
		SAudioFormat m_format;
		std::vector<float> m_samples;
		std::atomic<size_t> m_written{ 0 };
		std::atomic<bool> m_stopped{ false };
	};

	// Plays an interleaved buffer, converting the channel count naively if it differs.
	class CPlaySource : public IAudioSource
	{
	public:
		CPlaySource(const std::vector<float>& samples, SAudioFormat format) : m_samples(samples), m_format(format) {}

		size_t OnRender(float* buffer, size_t frames, const SAudioFormat& format) noexcept override
		{
			const size_t totalFrames = m_format.FramesFromSamples(m_samples.size());
			size_t i = 0;
			for (; i < frames && m_frame < totalFrames; ++i, ++m_frame)
			{
				for (uint16_t c = 0; c < format.channels; ++c)
					buffer[i * format.channels + c] = m_samples[m_frame * m_format.channels + (c % m_format.channels)];
			}
			return i;
		}

		void OnRenderStopped(const std::string& reason) noexcept override
		{
			std::printf("playback stopped: %s\n", reason.c_str());
			m_done = true;
		}

		bool IsDone() const { return m_done; }

	private:
		const std::vector<float>& m_samples;
		SAudioFormat m_format;
		size_t m_frame = 0;
		std::atomic<bool> m_done{ false };
	};

	void PrintDevices(IAudioDeviceFactory& factory, EAudioDirection direction)
	{
		std::printf("%s devices:\n", ToString(direction));
		for (const IAudioDeviceDescriptorPtr& d : factory.EnumerateDevices(direction))
			std::printf("  %s %s [%s]\n", d->IsDefault() ? "*" : " ", d->GetName().c_str(), d->GetNativeFormat().ToString().c_str());
	}
}

int main()
{
	try
	{
		IAudioDeviceFactoryPtr factory = windows::CreateWasapiDeviceFactory();
		PrintDevices(*factory, EAudioDirection::Capture);
		PrintDevices(*factory, EAudioDirection::Playback);

		IAudioDeviceDescriptorPtr micDesc = factory->GetDefaultDevice(EAudioDirection::Capture);
		IAudioDeviceDescriptorPtr spkDesc = factory->GetDefaultDevice(EAudioDirection::Playback);
		if (!micDesc || !spkDesc)
		{
			std::printf("no default microphone or speaker\n");
			return 1;
		}

		IAudioCaptureDevicePtr mic = factory->CreateCaptureDevice(micDesc);
		const SAudioFormat micFormat = mic->Open();
		std::printf("\nrecording 3 s from '%s' (%s)...\n", micDesc->GetName().c_str(), micFormat.ToString().c_str());

		CRecordSink sink(micFormat, 3);
		mic->Start(&sink);
		size_t shown = 0;
		while (!sink.IsFull() && !sink.IsStopped())
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			const size_t written = sink.Written();
			const SAudioLevel level = MeasureLevel(sink.Samples().data() + shown, written - shown);
			shown = written;
			std::printf("  rms %.3f  peak %.3f\n", level.rms, level.peak);
		}
		mic->Stop();
		mic->Close();

		IAudioPlaybackDevicePtr speaker = factory->CreatePlaybackDevice(spkDesc);
		const SAudioFormat spkFormat = speaker->Open();
		std::printf("\nplaying back on '%s' (%s), latency %u ms\n", spkDesc->GetName().c_str(), spkFormat.ToString().c_str(), speaker->GetLatencyMs());
		if (spkFormat.sampleRate != micFormat.sampleRate)
			std::printf("  note: rates differ (%u vs %u Hz), playback pitch will be off until the resampler exists\n", micFormat.sampleRate, spkFormat.sampleRate);

		CPlaySource source(sink.Samples(), micFormat);
		speaker->Start(&source);
		while (!source.IsDone())
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		speaker->Stop();
		speaker->Close();
		return 0;
	}
	catch (std::exception& exc)
	{
		std::printf("error: %s\n", exc.what());
		return 2;
	}
}
