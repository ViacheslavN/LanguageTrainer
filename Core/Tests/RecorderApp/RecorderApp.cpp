// RecorderApp: interactive console test of the audio layer.
//   1. CWasapiDeviceFactory lists the microphones and speakers; the last entry is
//      "default device"; the user picks one of each.
//   2. Records up to 20 seconds (any key stops earlier) with a live level meter.
//   3. Plays the take back through an IAudioPlayer from CAudioPlayerFactory, which
//      converts channels and rate to the speaker's format.
//   4. Menu: play again, record again, choose devices, quit.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <conio.h>

#include "Core/Audio/AudioPlayerFactory.h"
#include "Core/Audio/Windows/WasapiDeviceFactory.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>

using namespace LanguageTrainer::core::audio;

namespace
{
	const uint32_t RecordSeconds = 20;

	// Preallocated take: the real-time callback copies and advances an index, nothing else.
	class CCaptureBuffer : public IAudioSink
	{
	public:
		CCaptureBuffer(const SAudioFormat& format, uint32_t seconds)
			: m_format(format)
			, m_samples(format.SamplesFromFrames(format.FramesFromMilliseconds(seconds * 1000)))
		{
		}

		void OnCapture(const float* samples, size_t frames, const SAudioFormat& format) noexcept override
		{
			const size_t pos = m_written.load(std::memory_order_relaxed);
			const size_t count = (std::min)(format.SamplesFromFrames(frames), m_samples.size() - pos);
			std::copy(samples, samples + count, m_samples.begin() + pos);
			m_written.store(pos + count, std::memory_order_release);
		}

		void OnCaptureStopped(const std::string& reason) noexcept override
		{
			m_stopReason = reason;
			m_stopped = true;
		}

		size_t Written() const { return m_written.load(std::memory_order_acquire); }
		bool IsFull() const { return Written() >= m_samples.size(); }
		bool IsStopped() const { return m_stopped; }
		const std::string& StopReason() const { return m_stopReason; }
		const float* Data() const { return m_samples.data(); }
		const SAudioFormat& Format() const { return m_format; }

		SAudioClipPtr TakeClip()
		{
			std::vector<float> samples(m_samples.begin(), m_samples.begin() + Written());
			return std::make_shared<SAudioClip>(std::move(samples), m_format);
		}

	private:
		SAudioFormat m_format;
		std::vector<float> m_samples;
		std::atomic<size_t> m_written{ 0 };
		std::atomic<bool> m_stopped{ false };
		std::string m_stopReason;
	};

	bool KeyPressed()
	{
		if (!_kbhit())
			return false;
		while (_kbhit())
			_getch();
		return true;
	}

	std::string LevelBar(float rms)
	{
		const float db = rms > 0.0f ? 20.0f * std::log10(rms) : -100.0f;
		const int width = 30;
		const int filled = (std::max)(0, (std::min)(width, int((db + 60.0f) / 60.0f * width)));   // -60 dB .. 0 dB
		char text[16] = {};
		std::snprintf(text, sizeof(text), "%6.1f dB", (std::max)(db, -99.9f));
		return "[" + std::string(size_t(filled), '#') + std::string(size_t(width - filled), '.') + "] " + text;
	}

	std::string ReadLine()
	{
		std::string line;
		std::getline(std::cin, line);
		line.erase(0, line.find_first_not_of(" \t"));
		line.erase(line.find_last_not_of(" \t\r") + 1);
		return line;
	}

	// Prints the devices, the last entry being "Default device", and reads the choice.
	IAudioDeviceDescriptorPtr ChooseDevice(const char* title, const TAudioDeviceDescriptorList& devices,
		const IAudioDeviceDescriptorPtr& defaultDevice)
	{
		if (devices.empty() && !defaultDevice)
			throw std::runtime_error(std::string("no ") + title + " found");

		std::printf("\n%s:\n", title);
		for (size_t i = 0; i < devices.size(); ++i)
		{
			const IAudioDeviceDescriptorPtr& d = devices[i];
			std::printf("  %zu. %s  [%s]%s\n", i + 1, d->GetName().c_str(), d->GetNativeFormat().ToString().c_str(),
				d->IsDefault() ? "  (default)" : "");
		}
		const size_t defaultChoice = devices.size() + 1;
		std::printf("  %zu. Default device%s\n", defaultChoice,
			defaultDevice ? (" - " + defaultDevice->GetName()).c_str() : " (none)");

		for (;;)
		{
			std::printf("Choose 1-%zu (Enter = %zu): ", defaultChoice, defaultChoice);
			const std::string line = ReadLine();
			if (!std::cin)
				throw std::runtime_error("input closed");

			size_t choice = defaultChoice;
			if (!line.empty())
			{
				try
				{
					choice = size_t(std::stoul(line));
				}
				catch (...)
				{
					choice = 0;
				}
			}

			if (choice >= 1 && choice <= devices.size())
				return devices[choice - 1];
			if (choice == defaultChoice && defaultDevice)
				return defaultDevice;
			std::printf("  invalid choice\n");
		}
	}

	SAudioClipPtr Record(IAudioCaptureDevice& mic)
	{
		const SAudioFormat format = mic.IsOpen() ? mic.GetFormat() : mic.Open();
		CCaptureBuffer take(format, RecordSeconds);

		std::printf("\nRecording from '%s' (%s), up to %u s. Speak now, press any key to stop.\n",
			mic.GetDescriptor()->GetName().c_str(), format.ToString().c_str(), RecordSeconds);

		KeyPressed();   // drop keys typed earlier
		mic.Start(&take);

		size_t shown = 0;
		while (!take.IsFull() && !take.IsStopped() && !KeyPressed())
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			const size_t written = take.Written();
			const SAudioLevel level = MeasureLevel(take.Data() + shown, written - shown);
			shown = written;
			std::printf("\r  %s  %5.1f / %u s ", LevelBar(level.rms).c_str(),
				format.SecondsFromFrames(format.FramesFromSamples(written)), RecordSeconds);
			std::fflush(stdout);
		}
		mic.Stop();
		std::printf("\n");

		if (take.IsStopped())
			std::printf("  capture stopped by the device: %s\n", take.StopReason().c_str());

		SAudioClipPtr clip = take.TakeClip();
		const SAudioLevel total = MeasureLevel(clip->samples.data(), clip->samples.size());
		std::printf("  recorded %.1f s, peak %.3f, rms %.4f%s\n", clip->DurationSeconds(), total.peak, total.rms,
			total.peak < 0.01f ? "  (silence: is the right microphone selected and not muted?)" : "");
		return clip;
	}

	IAudioDeviceDescriptorPtr ChooseMicrophone(IAudioDeviceFactory& factory)
	{
		return ChooseDevice("Microphones", factory.EnumerateDevices(EAudioDirection::Capture),
			factory.GetDefaultDevice(EAudioDirection::Capture));
	}

	IAudioDeviceDescriptorPtr ChooseSpeaker(IAudioPlayerFactory& factory)
	{
		return ChooseDevice("Speakers", factory.GetDevices(), factory.GetDefaultDevice());
	}

	void Play(IAudioPlayer& player, const SAudioClipPtr& clip)
	{
		if (!clip || clip->samples.empty())
		{
			std::printf("  nothing recorded yet\n");
			return;
		}

		IAudioPlaybackDevicePtr speaker = player.GetPlaybackDevice();
		std::printf("\nPlaying on '%s'. Press any key to stop.\n", speaker->GetDescriptor()->GetName().c_str());

		KeyPressed();
		player.Play(clip);
		std::printf("  device %s, latency %u ms\n", speaker->GetFormat().ToString().c_str(), speaker->GetLatencyMs());

		while (!player.WaitFinished(100))
		{
			if (KeyPressed())
			{
				player.Stop();
				break;
			}
			std::printf("\r  %5.1f / %.1f s ", player.GetPositionSeconds(), player.GetDurationSeconds());
			std::fflush(stdout);
		}
		std::printf("\r  %5.1f / %.1f s  done\n", player.GetPositionSeconds(), player.GetDurationSeconds());
	}

	class CPrintListener : public IAudioPlayerListener
	{
	public:
		void OnPlaybackFinished(bool completed, const std::string& reason) override
		{
			if (!completed && reason != "stopped")
				std::printf("\n  playback ended: %s\n", reason.c_str());
		}
	};
}

int main()
{
	SetConsoleOutputCP(CP_UTF8);   // device names are UTF-8

	try
	{
		IAudioDeviceFactoryPtr factory = LanguageTrainer::core::audio::windows::CreateWasapiDeviceFactory();
		std::printf("LanguageTrainer RecorderApp - audio backend: %s\n", factory->GetName().c_str());

		IAudioPlayerFactoryPtr playerFactory = CreateAudioPlayerFactory(factory);

		CPrintListener listener;
		IAudioCaptureDevicePtr mic = factory->CreateCaptureDevice(ChooseMicrophone(*factory));
		IAudioPlayerPtr player = playerFactory->CreatePlayer(ChooseSpeaker(*playerFactory));
		player->SetListener(&listener);

		SAudioClipPtr clip = Record(*mic);
		Play(*player, clip);

		for (;;)
		{
			std::printf("\n[p] play again  [r] record again  [d] choose devices  [q] quit: ");
			const std::string line = ReadLine();
			if (!std::cin)
				break;

			const char command = line.empty() ? ' ' : char(std::tolower(static_cast<unsigned char>(line[0])));
			try
			{
				if (command == 'p')
				{
					Play(*player, clip);
				}
				else if (command == 'r')
				{
					clip = Record(*mic);
					Play(*player, clip);
				}
				else if (command == 'd')
				{
					player->Stop();
					mic->Close();
					mic = factory->CreateCaptureDevice(ChooseMicrophone(*factory));
					player = playerFactory->CreatePlayer(ChooseSpeaker(*playerFactory));
					player->SetListener(&listener);
				}
				else if (command == 'q')
				{
					break;
				}
			}
			catch (std::exception& exc)
			{
				std::printf("\nerror: %s\n", exc.what());
			}
		}

		player->Stop();
		return 0;
	}
	catch (std::exception& exc)
	{
		std::printf("\nerror: %s\n", exc.what());
		return 1;
	}
}
