// AudioDeviceTesterTest: CAudioDeviceTester against fake devices.
//   AudioDeviceTesterTest.exe        -> "ALL OK (0 failures)"

#include "Core/Audio/AudioDeviceTester.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace LanguageTrainer::core::audio;

namespace
{
	int g_failures = 0;

#define CHECK(condition) do { if (!(condition)) { ++g_failures; std::printf("FAIL line %d: %s\n", __LINE__, #condition); } } while (0)

	class CFakeDescriptor final : public IAudioDeviceDescriptor
	{
	public:
		CFakeDescriptor(std::string id, EAudioDirection direction, bool isDefault)
			: m_id(std::move(id)), m_name("Fake " + m_id), m_direction(direction), m_default(isDefault) {}

		const std::string& GetId() const override { return m_id; }
		const std::string& GetName() const override { return m_name; }
		const std::string& GetBackendName() const override { return m_backend; }
		EAudioDirection GetDirection() const override { return m_direction; }
		bool IsDefault() const override { return m_default; }
		SAudioFormat GetNativeFormat() const override { return SAudioFormat(48000, 1); }

	private:
		std::string m_id;
		std::string m_name;
		std::string m_backend = "fake";
		EAudioDirection m_direction;
		bool m_default;
	};

	// Delivers 10 ms blocks of a constant level every millisecond (ten times real time).
	class CFakeMicrophone final : public IAudioCaptureDevice
	{
	public:
		CFakeMicrophone(IAudioDeviceDescriptorPtr descriptor, float level) : m_descriptor(std::move(descriptor)), m_level(level) {}
		~CFakeMicrophone() override { Stop(); }

		IAudioDeviceDescriptorPtr GetDescriptor() const override { return m_descriptor; }
		SAudioFormat Open() override { m_open = true; return m_format; }
		void Close() override { Stop(); m_open = false; }
		bool IsOpen() const override { return m_open; }
		bool IsRunning() const override { return m_running; }
		SAudioFormat GetFormat() const override { return m_format; }

		void Start(IAudioSink* sink) override
		{
			m_running = true;
			m_thread = std::thread([this, sink]()
			{
				const std::vector<float> block(480, m_level);
				while (m_running)
				{
					if (fail.exchange(false))
					{
						m_running = false;
						sink->OnCaptureStopped("unplugged");
						return;
					}
					sink->OnCapture(block.data(), block.size(), m_format);
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			});
		}

		void Stop() override
		{
			m_running = false;
			if (m_thread.joinable())
				m_thread.join();
		}

		std::atomic<bool> fail{ false };

	private:
		IAudioDeviceDescriptorPtr m_descriptor;
		float m_level;
		SAudioFormat m_format = SAudioFormat(48000, 1);
		std::atomic<bool> m_open{ false };
		std::atomic<bool> m_running{ false };
		std::thread m_thread;
	};

	// Pulls 10 ms blocks every millisecond and keeps what was played.
	struct SPlayed
	{
		std::mutex mutex;
		std::vector<float> samples;
		int starts = 0;
	};

	class CFakeSpeaker final : public IAudioPlaybackDevice
	{
	public:
		CFakeSpeaker(IAudioDeviceDescriptorPtr descriptor, std::shared_ptr<SPlayed> played)
			: m_descriptor(std::move(descriptor)), m_played(std::move(played)) {}
		~CFakeSpeaker() override { Stop(); }

		IAudioDeviceDescriptorPtr GetDescriptor() const override { return m_descriptor; }
		SAudioFormat Open() override { m_open = true; return m_format; }
		void Close() override { Stop(); m_open = false; }
		bool IsOpen() const override { return m_open; }
		bool IsRunning() const override { return m_running; }
		SAudioFormat GetFormat() const override { return m_format; }
		uint32_t GetLatencyMs() const override { return 0; }

		void Start(IAudioSource* source) override
		{
			Stop();
			{
				std::lock_guard<std::mutex> lock(m_played->mutex);
				m_played->samples.clear();
				m_played->starts += 1;
			}
			m_running = true;
			m_thread = std::thread([this, source]()
			{
				std::vector<float> block(480);
				while (m_running)
				{
					const size_t frames = source->OnRender(block.data(), block.size(), m_format);
					{
						std::lock_guard<std::mutex> lock(m_played->mutex);
						m_played->samples.insert(m_played->samples.end(), block.begin(), block.begin() + ptrdiff_t(frames));
					}
					if (frames < block.size())
					{
						m_running = false;
						source->OnRenderStopped("end of stream");
						return;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
				}
			});
		}

		void Stop() override
		{
			m_running = false;
			if (m_thread.joinable() && m_thread.get_id() != std::this_thread::get_id())
				m_thread.join();
		}

	private:
		IAudioDeviceDescriptorPtr m_descriptor;
		std::shared_ptr<SPlayed> m_played;
		SAudioFormat m_format = SAudioFormat(48000, 1);
		std::atomic<bool> m_open{ false };
		std::atomic<bool> m_running{ false };
		std::thread m_thread;
	};

	// Two microphones (loud default "mic1", silent "mic2") and one speaker; either list can be emptied.
	class CFakeFactory final : public IAudioDeviceFactory
	{
	public:
		std::string GetName() const override { return "fake"; }

		TAudioDeviceDescriptorList EnumerateDevices(EAudioDirection direction) override
		{
			if (direction == EAudioDirection::Capture)
				return noMicrophones ? TAudioDeviceDescriptorList() : TAudioDeviceDescriptorList{ m_mic1, m_mic2 };
			return noSpeakers ? TAudioDeviceDescriptorList() : TAudioDeviceDescriptorList{ m_speaker };
		}

		IAudioDeviceDescriptorPtr GetDefaultDevice(EAudioDirection direction) override
		{
			const TAudioDeviceDescriptorList devices = EnumerateDevices(direction);
			return devices.empty() ? nullptr : devices.front();
		}

		IAudioDeviceDescriptorPtr FindDevice(EAudioDirection direction, const std::string& id) override
		{
			for (const IAudioDeviceDescriptorPtr& device : EnumerateDevices(direction))
			{
				if (device->GetId() == id)
					return device;
			}
			return nullptr;
		}

		IAudioCaptureDevicePtr CreateCaptureDevice(const IAudioDeviceDescriptorPtr& descriptor) override
		{
			if (failOpen)
				throw CommonLib::CExcBase("the device is in use");
			lastMicrophone = std::make_shared<CFakeMicrophone>(descriptor, descriptor->GetId() == "mic1" ? 0.25f : 0.0f);
			return lastMicrophone;
		}

		IAudioPlaybackDevicePtr CreatePlaybackDevice(const IAudioDeviceDescriptorPtr& descriptor) override
		{
			return std::make_shared<CFakeSpeaker>(descriptor, played);
		}

		IAudioDevicePtr CreateDevice(const IAudioDeviceDescriptorPtr& descriptor) override
		{
			if (descriptor->GetDirection() == EAudioDirection::Capture)
				return CreateCaptureDevice(descriptor);
			return CreatePlaybackDevice(descriptor);
		}

		std::shared_ptr<SPlayed> played = std::make_shared<SPlayed>();
		std::shared_ptr<CFakeMicrophone> lastMicrophone;
		bool noMicrophones = false;
		bool noSpeakers = false;
		bool failOpen = false;

	private:
		IAudioDeviceDescriptorPtr m_mic1 = std::make_shared<CFakeDescriptor>("mic1", EAudioDirection::Capture, true);
		IAudioDeviceDescriptorPtr m_mic2 = std::make_shared<CFakeDescriptor>("mic2", EAudioDirection::Capture, false);
		IAudioDeviceDescriptorPtr m_speaker = std::make_shared<CFakeDescriptor>("spk1", EAudioDirection::Playback, true);
	};

	typedef CAudioDeviceTester::EState EState;

	// Polls GetStatus() like the dialog's timer until 'condition' holds (5 s at most).
	bool Poll(CAudioDeviceTester& tester, const std::function<bool(const CAudioDeviceTester::SStatus&)>& condition,
		CAudioDeviceTester::SStatus* last = nullptr)
	{
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		for (;;)
		{
			const CAudioDeviceTester::SStatus status = tester.GetStatus();
			if (last != nullptr)
				*last = status;
			if (condition(status))
				return true;
			if (std::chrono::steady_clock::now() >= until)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	}

	template <typename F>
	bool Throws(F&& call)
	{
		try
		{
			call();
		}
		catch (const std::exception&)
		{
			return true;
		}
		return false;
	}

	void TestSound()
	{
		auto factory = std::make_shared<CFakeFactory>();
		CAudioDeviceTester tester(factory);
		CHECK(tester.GetStatus().state == EState::Idle && !tester.GetStatus().hasRecording);
		CHECK(Throws([&]() { tester.PlayTestSound(); }));           // no speaker selected
		CHECK(Throws([&]() { tester.StartTestRecording(1); }));     // no microphone

		tester.SelectSpeaker(nullptr);                              // the system default
		tester.PlayTestSound();
		CHECK(tester.GetStatus().state == EState::PlayingTestSound);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Idle; }));
		const SAudioClipPtr sound = CAudioDeviceTester::MakeTestSound();
		{
			std::lock_guard<std::mutex> lock(factory->played->mutex);
			CHECK(factory->played->samples.size() == sound->samples.size());   // the whole chime, same rate
		}

		// Stop in the middle
		tester.PlayTestSound();
		tester.StopTest();
		CHECK(tester.GetStatus().state == EState::Idle);
	}

	void TestRecording()
	{
		auto factory = std::make_shared<CFakeFactory>();
		CAudioDeviceTester tester(factory);
		tester.SelectSpeaker(factory->FindDevice(EAudioDirection::Playback, "spk1"));
		tester.SelectMicrophone(nullptr);                           // mic1, level 0.25

		// the meter
		CAudioDeviceTester::SStatus status;
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.level > 0.2f; }, &status));
		CHECK(status.level < 0.3f && status.microphoneError.empty());

		// one second recorded, then played back
		tester.StartTestRecording(1);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Recording && s.seconds > 0.0 && s.seconds <= 1.0; }));
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::PlayingRecording; }, &status));
		CHECK(status.hasRecording && status.recordedSeconds > 0.99 && status.recordedSeconds < 1.01);
		CHECK(status.recordedPeak > 0.2f && status.duration > 0.99);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Idle; }));
		{
			std::lock_guard<std::mutex> lock(factory->played->mutex);
			CHECK(factory->played->samples.size() == 48000);
			CHECK(!factory->played->samples.empty() && factory->played->samples.front() == 0.25f && factory->played->samples.back() == 0.25f);
		}

		// the silent microphone: recorded, flagged by its peak
		tester.SelectMicrophone(factory->FindDevice(EAudioDirection::Capture, "mic2"));
		tester.StartTestRecording(1);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state != EState::Recording; }, &status));
		CHECK(status.hasRecording && status.recordedPeak < CAudioDeviceTester::SilenceThreshold);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Idle; }));

		// stopped early: nothing is played, the earlier result stays
		tester.StartTestRecording(30);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Recording; }));
		const int starts = factory->played->starts;
		tester.StopTest();
		CHECK(tester.GetStatus().state == EState::Idle && factory->played->starts == starts);

		// the microphone vanishes while recording: the part recorded is played, the error is reported
		tester.SelectMicrophone(nullptr);
		tester.StartTestRecording(30);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Recording && s.seconds < 29.5; }));
		factory->lastMicrophone->fail = true;
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return !s.microphoneError.empty() && s.state != EState::Recording; }, &status));
		CHECK(status.microphoneError == "unplugged" && status.recordedSeconds > 0.4 && status.recordedSeconds < 29.0);
		CHECK(Poll(tester, [](const CAudioDeviceTester::SStatus& s) { return s.state == EState::Idle; }));
		CHECK(Throws([&]() { tester.StartTestRecording(1); }));     // not running any more

		// selecting it again clears the error
		tester.SelectMicrophone(nullptr);
		CHECK(tester.GetStatus().microphoneError.empty());
	}

	void TestMissingDevices()
	{
		auto factory = std::make_shared<CFakeFactory>();
		CAudioDeviceTester tester(factory);
		factory->noMicrophones = true;
		factory->noSpeakers = true;
		CHECK(Throws([&]() { tester.SelectMicrophone(nullptr); }));
		CHECK(Throws([&]() { tester.SelectSpeaker(nullptr); }));
		CHECK(tester.GetStatus().level == 0.0f);

		factory->noMicrophones = false;
		factory->noSpeakers = false;
		factory->failOpen = true;
		CHECK(Throws([&]() { tester.SelectMicrophone(nullptr); }));
		factory->failOpen = false;
		tester.SelectMicrophone(nullptr);
		tester.SelectSpeaker(nullptr);
		tester.StartTestRecording(1);
		// destroyed while recording: no hang, no callback into a dead object
	}

	void TestNullFactory()
	{
		CHECK(Throws([]() { CAudioDeviceTester tester(nullptr); }));
	}
}

int main()
{
	TestSound();
	TestRecording();
	TestMissingDevices();
	TestNullFactory();
	std::printf("%s (%d failures)\n", g_failures == 0 ? "ALL OK" : "FAILURES", g_failures);
	return g_failures == 0 ? 0 : 1;
}
