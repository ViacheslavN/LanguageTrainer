#include "CoreBridge.h"

#include "Core/App/AppContext.h"
#include "Core/App/ModelInstaller.h"
#include "PracticeBridge.h"
#include "Core/Audio/AudioDeviceTester.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

namespace LanguageTrainer
{
	namespace ui
	{
		namespace
		{
			using namespace core;

			std::vector<SDeviceChoice> ListDevices(const audio::IAudioDeviceFactoryPtr& factory, audio::EAudioDirection direction)
			{
				std::vector<SDeviceChoice> choices;
				for (const audio::IAudioDeviceDescriptorPtr& device : factory->EnumerateDevices(direction))
				{
					SDeviceChoice choice;
					choice.id = device->GetId();
					choice.name = device->GetName();
					choice.isDefault = device->IsDefault();
					choices.push_back(choice);
				}
				return choices;
			}

			class CDeviceSettings final : public IDeviceSettings
			{
			public:
				explicit CDeviceSettings(app::IAppContextPtr context)
					: m_context(std::move(context))
					, m_factory(m_context->GetDeviceFactory())
				{
					if (!m_factory)
						throw CommonLib::CExcBase("This platform has no audio devices support yet");
					m_tester.reset(new audio::CAudioDeviceTester(m_factory));
					const app::SAudioSettings saved = m_context->GetAudioSettings();
					m_microphoneId = saved.microphoneId;
					m_speakerId = saved.speakerId;
				}

				std::vector<SDeviceChoice> GetMicrophones() override { return ListDevices(m_factory, audio::EAudioDirection::Capture); }
				std::vector<SDeviceChoice> GetSpeakers() override { return ListDevices(m_factory, audio::EAudioDirection::Playback); }

				std::string GetSavedMicrophoneId() const override { return m_context->GetAudioSettings().microphoneId; }
				std::string GetSavedSpeakerId() const override { return m_context->GetAudioSettings().speakerId; }

				void SelectMicrophone(const std::string& id) override
				{
					m_microphoneId = id;
					Tester().SelectMicrophone(Find(audio::EAudioDirection::Capture, id));
				}

				void SelectSpeaker(const std::string& id) override
				{
					m_speakerId = id;
					Tester().SelectSpeaker(Find(audio::EAudioDirection::Playback, id));
				}

				void PlayTestSound() override { Tester().PlayTestSound(); }
				void StartTestRecording(unsigned seconds) override { Tester().StartTestRecording(seconds); }

				void StopTest() override
				{
					if (m_tester)
						m_tester->StopTest();
				}

				SDeviceTestStatus GetStatus() override
				{
					SDeviceTestStatus status;
					if (!m_tester)
						return status;
					const audio::CAudioDeviceTester::SStatus tester = m_tester->GetStatus();
					switch (tester.state)
					{
					case audio::CAudioDeviceTester::EState::Idle: status.state = SDeviceTestStatus::EState::Idle; break;
					case audio::CAudioDeviceTester::EState::PlayingTestSound: status.state = SDeviceTestStatus::EState::PlayingTestSound; break;
					case audio::CAudioDeviceTester::EState::Recording: status.state = SDeviceTestStatus::EState::Recording; break;
					case audio::CAudioDeviceTester::EState::PlayingRecording: status.state = SDeviceTestStatus::EState::PlayingRecording; break;
					}
					status.level = tester.level;
					status.seconds = tester.seconds;
					status.duration = tester.duration;
					status.microphoneError = tester.microphoneError;
					status.hasRecording = tester.hasRecording;
					status.recordedSeconds = tester.recordedSeconds;
					status.recordingSilent = tester.hasRecording && tester.recordedPeak < audio::CAudioDeviceTester::SilenceThreshold;
					return status;
				}

				void Save() override
				{
					m_tester.reset();   // the test devices are closed before the application's are re-bound
					app::SAudioSettings settings = m_context->GetAudioSettings();
					settings.microphoneId = m_microphoneId;
					settings.speakerId = m_speakerId;
					m_context->SetAudioSettings(settings);
				}

			private:
				audio::CAudioDeviceTester& Tester()
				{
					if (!m_tester)
						throw CommonLib::CExcBase("The device settings were already saved");
					return *m_tester;
				}

				// Null for an empty id (the system default). Throws when the device is gone.
				audio::IAudioDeviceDescriptorPtr Find(audio::EAudioDirection direction, const std::string& id) const
				{
					if (id.empty())
						return nullptr;
					audio::IAudioDeviceDescriptorPtr device = m_factory->FindDevice(direction, id);
					if (!device)
						throw CommonLib::CExcBase("The device is not connected any more");
					return device;
				}

			private:
				app::IAppContextPtr m_context;
				audio::IAudioDeviceFactoryPtr m_factory;
				std::unique_ptr<audio::CAudioDeviceTester> m_tester;
				std::string m_microphoneId;
				std::string m_speakerId;
			};

			class CModelSettings final : public IModelSettings
			{
			public:
				explicit CModelSettings(app::IAppContextPtr context)
					: m_context(std::move(context))
					, m_installer([context = m_context]() { return context->GetModelStore(); })
				{
				}

				SModelSetup GetSetup() const override
				{
					const app::SModelSettings settings = m_context->GetModelSettings();
					const app::SAppPaths paths = m_context->GetPaths();
					SModelSetup setup;
					setup.defaultRoot = paths.modelsDir;
					setup.root = settings.root.empty() ? paths.modelsDir : settings.root;
					setup.threads = settings.threads;
					setup.useGpu = settings.gpu;
					setup.gpuName = m_context->GetGpuName();
					setup.canConvert = !paths.toolsDir.empty();
					setup.python = settings.python;
					setup.seedDir = settings.seedDir;
					return setup;
				}

				void ApplySetup(const SModelSetup& setup) override
				{
					if (m_installer.GetStatus().state != app::CModelInstaller::EState::Idle)
						throw CommonLib::CExcBase("Wait until the models are checked or installed");
					app::SModelSettings settings = m_context->GetModelSettings();
					settings.root = setup.root == m_context->GetPaths().modelsDir ? std::string() : setup.root;
					settings.threads = setup.threads;
					settings.gpu = setup.useGpu;
					settings.python = setup.python;
					settings.seedDir = setup.seedDir;
					m_context->SetModelSettings(settings);
				}

				bool Refresh() override { return m_installer.Refresh(); }
				bool Install(const std::vector<std::string>& ids) override { return m_installer.Install(ids); }
				void Cancel() override { m_installer.Cancel(); }

				SModelInstallStatus GetStatus() override
				{
					const app::CModelInstaller::SStatus installer = m_installer.GetStatus();
					SModelInstallStatus status;
					switch (installer.state)
					{
					case app::CModelInstaller::EState::Idle: status.state = SModelInstallStatus::EState::Idle; break;
					case app::CModelInstaller::EState::Checking: status.state = SModelInstallStatus::EState::Checking; break;
					case app::CModelInstaller::EState::Installing: status.state = SModelInstallStatus::EState::Installing; break;
					}
					switch (installer.lastResult)
					{
					case app::CModelInstaller::EResult::None: status.lastResult = SModelInstallStatus::EResult::None; break;
					case app::CModelInstaller::EResult::Succeeded: status.lastResult = SModelInstallStatus::EResult::Succeeded; break;
					case app::CModelInstaller::EResult::Failed: status.lastResult = SModelInstallStatus::EResult::Failed; break;
					case app::CModelInstaller::EResult::Cancelled: status.lastResult = SModelInstallStatus::EResult::Cancelled; break;
					}
					status.checked = installer.checked;
					status.checkCount = installer.checkCount;
					status.stage = installer.stage;
					status.done = installer.done;
					status.total = installer.total;
					status.bytesPerSecond = installer.bytesPerSecond;
					status.elapsedSeconds = installer.elapsedSeconds;
					status.log = installer.log;
					status.logCount = installer.logCount;
					status.error = installer.error;

					// the language list is asked only when the rows changed
					if (installer.checkCount != m_neededCheck)
					{
						m_needed = m_context->GetModelsFor(m_context->GetLanguage()->id);
						m_neededCheck = installer.checkCount;
					}
					for (const app::CModelInstaller::SModelRow& row : installer.models)
					{
						SModelChoice model;
						model.id = row.id;
						model.name = row.name;
						model.usedFor = row.usage == "asr" ? "Speech recognition" : row.usage == "tts" ? "Speech (voices)"
							: row.usage == "stt" ? "Speech to text (retelling)" : row.usage == "translation" ? "Translation" : row.usage == "llm" ? "Language model (feedback)" : row.usage;
						for (const std::string& id : m_needed)
							model.needed = model.needed || id == row.id;
						model.sizeBytes = row.size;
						model.installed = row.installed;
						model.install = row.route == models::EInstallRoute::Download ? SModelChoice::EInstall::Download
							: row.route == models::EInstallRoute::Convert ? SModelChoice::EInstall::Convert : SModelChoice::EInstall::Unavailable;
						model.problem = row.reason;
						model.path = row.path;
						status.models.push_back(model);
					}
					return status;
				}

			private:
				app::IAppContextPtr m_context;
				app::CModelInstaller m_installer;
				std::vector<std::string> m_needed;
				uint64_t m_neededCheck = ~uint64_t(0);
			};

			app::SAppContextConfig ContextConfig()
			{
				app::SAppContextConfig config;
#ifdef LANGUAGETRAINER_TOOLS_DIR
				// a build from the source tree: the model conversion scripts are in tools/
				config.paths.toolsDir = LANGUAGETRAINER_TOOLS_DIR;
#endif
				return config;
			}

			class CAppBridge final : public IAppBridge
			{
			public:
				CAppBridge()
					: m_context(app::CreateAppContext(ContextConfig()))
				{
				}

				std::vector<SLanguageChoice> GetLanguages() const override
				{
					std::vector<SLanguageChoice> choices;
					for (const common::SLanguageProfilePtr& language : m_context->GetLanguages()->GetLanguages())
						choices.push_back({ language->id, language->displayName });
					return choices;
				}

				std::string GetLanguageId() const override { return m_context->GetLanguage()->id; }

				void SetLanguage(const std::string& id) override
				{
					app::SLearningSettings settings = m_context->GetLearningSettings();
					if (settings.languageId == id)
						return;
					settings.languageId = id;
					m_context->SetLearningSettings(settings);
				}

				bool HasAudio() const override { return m_context->GetDeviceFactory() != nullptr; }

				std::unique_ptr<IDeviceSettings> OpenDeviceSettings() override
				{
					return std::unique_ptr<IDeviceSettings>(new CDeviceSettings(m_context));
				}

				std::unique_ptr<IModelSettings> OpenModelSettings() override
				{
					return std::unique_ptr<IModelSettings>(new CModelSettings(m_context));
				}

				std::unique_ptr<IPracticeSession> OpenPractice() override
				{
					return CreatePracticeSession(m_context);
				}

				std::unique_ptr<IDictation> OpenDictation() override
				{
					return CreateDictation(m_context);
				}

				std::unique_ptr<IRetelling> OpenRetelling() override
				{
					return CreateRetelling(m_context);
				}

				std::string DescribeDevices() const override
				{
					const audio::IAudioDeviceFactoryPtr factory = m_context->GetDeviceFactory();
					if (!factory)
						return "No audio devices support on this platform yet";
					const app::SAudioSettings settings = m_context->GetAudioSettings();
					try
					{
						return "Microphone: " + Name(factory, audio::EAudioDirection::Capture, settings.microphoneId)
							+ "      Speaker: " + Name(factory, audio::EAudioDirection::Playback, settings.speakerId);
					}
					catch (const std::exception& exc)
					{
						return std::string("Audio devices: ") + exc.what();
					}
				}

				std::string GetStartupNotice() const override { return m_context->GetStatus().settingsProblem; }

			private:
				// The device in use for a saved id: that device, else the system default.
				static std::string Name(const audio::IAudioDeviceFactoryPtr& factory, audio::EAudioDirection direction, const std::string& id)
				{
					audio::IAudioDeviceDescriptorPtr device;
					if (!id.empty())
						device = factory->FindDevice(direction, id);
					const bool chosen = device != nullptr;
					if (!device)
						device = factory->GetDefaultDevice(direction);
					if (!device)
						return "none";
					return chosen ? device->GetName() : device->GetName() + " (system default)";
				}

			private:
				app::IAppContextPtr m_context;
			};
		}

		std::unique_ptr<IAppBridge> CreateAppBridge()
		{
			return std::unique_ptr<IAppBridge>(new CAppBridge());
		}
	}
}
