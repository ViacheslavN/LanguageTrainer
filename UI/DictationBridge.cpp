#include "PracticeBridge.h"

#include <filesystem>
#include <fstream>
#include <iterator>

namespace LanguageTrainer
{
	namespace ui
	{
		using namespace core;

		namespace
		{
			class CDictation final : public IDictation
			{
			public:
				explicit CDictation(const app::IAppContextPtr& context)
					: m_context(context)
					, m_textFile(std::filesystem::u8path(context->GetPaths().dataDir) / "dictation-text.txt")
					, m_reader(context->CreateDictationReader())
				{
					std::ifstream file(m_textFile, std::ios::binary);
					if (file)
						m_text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
					m_context->LoadResources();   // the voice model, so the voices can be listed

					// Dictation starts dictating at once: a sentence is not read whole first
					// (also when a settings file saved earlier says otherwise).
					dictation::SReaderConfig config = m_reader->GetConfig();
					config.options.sentenceFirst = false;
					m_reader->SetConfig(config);
				}

				std::string GetText() const override { return m_text; }

				// ---- the voice and the pace --------------------------------------------------

				std::vector<SVoiceChoice> GetVoices() override
				{
					std::vector<SVoiceChoice> voices;
					for (const tts::SVoice& voice : m_context->GetVoices())
						voices.push_back({ voice.id, voice.name.empty() ? voice.id : voice.name });
					return voices;
				}

				std::string GetVoiceId() const override
				{
					const dictation::SReaderConfig config = m_reader->GetConfig();
					return config.voice.empty() ? config.language->ttsVoice : config.voice;
				}

				void SetVoice(const std::string& id) override
				{
					dictation::SReaderConfig config = m_reader->GetConfig();
					app::SLearningSettings learning = m_context->GetLearningSettings();
					app::SLanguageSettings language = m_context->GetLanguageSettings();
					const auto found = learning.languages.find(config.language->id);
					if (found != learning.languages.end())
						language = found->second;
					language.voice = id;
					learning.languages[config.language->id] = language;
					m_context->SetLearningSettings(learning);
					config.voice = id;
					m_reader->SetConfig(config);
				}

				SDictationSetup GetSetup() const override
				{
					const dictation::SDictationOptions options = m_reader->GetConfig().options;
					SDictationSetup setup;
					setup.speed = options.speed;
					setup.dictationSpeed = options.dictationSpeed;
					setup.repeats = options.repeats;
					setup.pause = options.pause == dictation::EPause::Short ? SDictationSetup::EPause::Short
						: options.pause == dictation::EPause::Long ? SDictationSetup::EPause::Long : SDictationSetup::EPause::Normal;
					setup.wordPause = options.wordPause;
					setup.partWords = options.partWords;
					setup.speakPunctuation = options.speakPunctuation;
					setup.canSpeakPunctuation = dictation::CanSpeakPunctuation(*m_reader->GetConfig().language);
					return setup;
				}

				void SetSetup(const SDictationSetup& setup) override
				{
					dictation::SReaderConfig config = m_reader->GetConfig();
					config.options.speed = setup.speed;
					config.options.dictationSpeed = setup.dictationSpeed;
					config.options.repeats = setup.repeats;
					config.options.pause = setup.pause == SDictationSetup::EPause::Short ? dictation::EPause::Short
						: setup.pause == SDictationSetup::EPause::Long ? dictation::EPause::Long : dictation::EPause::Normal;
					config.options.wordPause = setup.wordPause;
					config.options.partWords = setup.partWords;
					config.options.speakPunctuation = setup.speakPunctuation;
					app::SLearningSettings learning = m_context->GetLearningSettings();
					learning.dictation = config.options;
					m_context->SetLearningSettings(learning);   // validates
					m_reader->SetConfig(config);
				}

				// ---- reading -----------------------------------------------------------------

				bool Listen(const std::string& text) override { return Start(text, dictation::EReadMode::Listen); }
				bool Dictate(const std::string& text) override { return Start(text, dictation::EReadMode::Dictation); }
				void Stop() override { m_reader->Stop(); }

				SDictationStatus GetStatus() override
				{
					const dictation::SReaderStatus reader = m_reader->GetStatus();
					SDictationStatus status;
					switch (reader.state)
					{
					case dictation::EReaderState::Idle: status.state = SDictationStatus::EState::Idle; break;
					case dictation::EReaderState::Preparing: status.state = SDictationStatus::EState::Preparing; break;
					case dictation::EReaderState::Speaking: status.state = SDictationStatus::EState::Speaking; break;
					case dictation::EReaderState::Pausing: status.state = SDictationStatus::EState::Pausing; break;
					}
					status.dictating = reader.mode == dictation::EReadMode::Dictation;
					status.sentence = reader.sentence;
					status.sentenceCount = reader.sentenceCount;
					status.part = reader.part;
					status.partCount = reader.partCount;
					status.repeat = reader.repeat;
					status.repeats = reader.repeats;
					status.finished = reader.finished;
					status.error = reader.error;

					const app::SResourceStatus synthesizer = m_context->GetStatus().synthesizer;
					if (synthesizer.state == app::EResourceState::NotInstalled)
						status.notices.push_back("The voice model is not installed: the text cannot be read.");
					else if (synthesizer.state == app::EResourceState::Failed)
						status.notices.push_back("The voice model could not be loaded: " + synthesizer.error);
					return status;
				}

			private:
				bool Start(const std::string& text, dictation::EReadMode mode)
				{
					if (text != m_text)
					{
						// losing the saved text is not worth failing the reading: errors are ignored
						m_text = text;
						std::ofstream file(m_textFile, std::ios::binary | std::ios::trunc);
						file.write(m_text.data(), std::streamsize(m_text.size()));
					}
					return m_reader->Start(text, mode);
				}

			private:
				app::IAppContextPtr m_context;
				std::filesystem::path m_textFile;
				std::string m_text;
				dictation::IDictationReaderPtr m_reader;
			};
		}

		std::unique_ptr<IDictation> CreateDictation(const app::IAppContextPtr& context)
		{
			return std::unique_ptr<IDictation>(new CDictation(context));
		}
	}
}
