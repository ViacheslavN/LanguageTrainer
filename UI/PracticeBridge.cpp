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
			typedef session::ESessionState ESessionState;

			std::string Join(const std::vector<std::string>& parts)
			{
				std::string text;
				for (const std::string& part : parts)
				{
					if (!text.empty())
						text += ' ';
					text += part;
				}
				return text;
			}

			ETone Tone(session::EVerdictTone tone)
			{
				switch (tone)
				{
				case session::EVerdictTone::Good: return ETone::Good;
				case session::EVerdictTone::Warning: return ETone::Warning;
				case session::EVerdictTone::Bad: return ETone::Bad;
				default: return ETone::Neutral;
				}
			}

			class CPracticeSession final : public IPracticeSession
			{
			public:
				explicit CPracticeSession(const app::IAppContextPtr& context)
					: m_context(context)
					, m_textFile(std::filesystem::u8path(context->GetPaths().dataDir) / "practice-text.txt")
				{
					m_text = ReadText();
					m_session = m_context->CreateTrainingSession();
					// A take is scored as soon as it is recorded; it is played back on request
					// (PlayTake), not by itself first.
					session::SSessionConfig config = m_session->GetConfig();
					config.playBackTake = false;
					m_session->Configure(config);
					ApplyText();
				}

				// ---- the text ----------------------------------------------------------------

				std::string GetText() const override { return m_text; }

				bool SetText(const std::string& text) override
				{
					if (text == m_text)
						return true;
					const std::string previous = m_text;
					m_text = text;
					if (!ApplyText())
					{
						m_text = previous;
						return false;
					}
					WriteText();
					return true;
				}

				// ---- the voice ---------------------------------------------------------------

				std::vector<SVoiceChoice> GetVoices() override
				{
					std::vector<SVoiceChoice> voices;
					for (const tts::SVoice& voice : m_context->GetVoices())
						voices.push_back({ voice.id, voice.name.empty() ? voice.id : voice.name });
					return voices;
				}

				std::string GetVoiceId() const override
				{
					const session::SSessionConfig config = m_session->GetConfig();
					return config.voice.empty() ? config.language->ttsVoice : config.voice;
				}

				void SetVoice(const std::string& id) override
				{
					session::SSessionConfig config = m_session->GetConfig();
					Save(config.language->id, [&](app::SLanguageSettings& language) { language.voice = id; });
					config.voice = id;
					m_session->Configure(config);
				}

				double GetSpeed() const override { return m_session->GetConfig().promptSpeed; }

				void SetSpeed(double speed) override
				{
					session::SSessionConfig config = m_session->GetConfig();
					Save(config.language->id, [&](app::SLanguageSettings& language) { language.promptSpeed = speed; });
					config.promptSpeed = speed;
					m_session->Configure(config);
				}

				// ---- commands ----------------------------------------------------------------

				bool NextPhrase() override { return m_session->NextPhrase(); }
				bool PracticePhrase(const std::string& phrase) override { return m_session->SetPhrase(phrase); }
				bool Listen(bool slowly) override { return m_session->PlayPrompt(slowly); }
				bool SpeakWord(const std::string& word) override { return m_session->SpeakWord(word, true); }
				bool Record() override { return m_session->StartAttempt(); }
				bool PlayTake() override { return m_session->PlayTake(); }

				bool PlayWord(size_t index) override
				{
					const session::SAttemptPtr attempt = m_shown;
					if (!attempt || index >= attempt->result.words.size())
						return false;
					const scoring::SWordScore& word = attempt->result.words[index];
					if (word.startSeconds < 0.0 || word.endSeconds <= word.startSeconds)
						return false;
					return m_session->PlayTakePart(attempt, word.startSeconds, word.endSeconds);
				}
				bool Reload() override { return m_session->Reload(); }

				bool Stop() override
				{
					const ESessionState state = m_session->GetStatus().state;
					if (state == ESessionState::Recording)
						return m_session->StopAttempt();
					if (state == ESessionState::Playing)
						return m_session->StopPlayback();
					return false;
				}

				// ---- what the view draws -----------------------------------------------------

				SPracticeStatus GetStatus() override
				{
					const session::SSessionStatus session = m_session->GetStatus();
					SPracticeStatus status;
					switch (session.state)
					{
					case ESessionState::Loading: status.state = SPracticeStatus::EState::Loading; break;
					case ESessionState::Idle: status.state = SPracticeStatus::EState::NoPhrase; break;
					case ESessionState::Preparing: status.state = SPracticeStatus::EState::Preparing; break;
					case ESessionState::Ready: status.state = SPracticeStatus::EState::Ready; break;
					case ESessionState::Playing:
						status.state = session.playback == session::EPlayback::Take ? SPracticeStatus::EState::PlayingTake
							: SPracticeStatus::EState::PlayingPrompt;
						break;
					case ESessionState::Recording: status.state = SPracticeStatus::EState::Recording; break;
					case ESessionState::Analyzing: status.state = SPracticeStatus::EState::Analyzing; break;
					case ESessionState::Error: status.state = SPracticeStatus::EState::Error; break;
					}
					status.phraseId = session.phrase.empty() ? 0 : session.phraseId;
					status.phrase = session.phrase;
					status.level = session.inputLevel.peak;
					status.recordingSeconds = session.recordingSeconds;
					status.speechHeard = session.speechHeard;
					status.stage = session.progressStage;
					status.progress = session.progress;
					status.message = session.message;
					status.messageId = session.messageId;
					status.error = session.error;
					status.canNext = session.canNextPhrase;
					status.canListen = session.canPlayPrompt;
					status.canRecord = session.canRecord;
					status.canStop = session.canStop;
					status.canPlayTake = session.canPlayTake;
					status.scoring = session.scoring;
					status.historyRevision = session.historyRevision;
					status.phrases = session.stats.phrases;
					status.average = session.stats.average;
					status.maximum = session.stats.maximum;

					m_shown = session.lastAttempt;
					status.resultId = m_shown ? m_shown->id : 0;

					// what is missing, in the user's words
					const app::SContextStatus context = m_context->GetStatus();
					if (context.recognizer.state == app::EResourceState::NotInstalled)
						status.notices.push_back("The speech recognition model is not installed: your recordings are not scored.");
					else if (context.recognizer.state == app::EResourceState::Failed)
						status.notices.push_back("The speech recognition model could not be loaded: " + context.recognizer.error);
					status.speaking = context.synthesizer.state != app::EResourceState::NotInstalled
						&& context.synthesizer.state != app::EResourceState::Failed;
					if (context.synthesizer.state == app::EResourceState::NotInstalled)
						status.notices.push_back("The voice model is not installed: the phrases are not spoken.");
					else if (context.synthesizer.state == app::EResourceState::Failed)
						status.notices.push_back("The voice model could not be loaded: " + context.synthesizer.error);
					return status;
				}

				SPracticeResult GetResult() override
				{
					SPracticeResult result;
					const session::SAttemptPtr attempt = m_shown;
					if (!attempt)
						return result;
					result.id = attempt->id;
					result.phrase = attempt->phrase;
					result.scored = attempt->mark.scored;
					if (!result.scored)
						return result;
					result.mark = attempt->mark.text;
					result.verdict = session::ToString(attempt->mark.quality);
					result.tone = Tone(session::ToneOf(attempt->mark.quality));
					result.passed = attempt->result.passed;
					for (const scoring::SWordScore& score : attempt->result.words)
					{
						SPracticeWord word;
						word.word = score.word;
						word.tone = score.level == scoring::EWordLevel::Good ? ETone::Good
							: score.level == scoring::EWordLevel::Ok ? ETone::Warning : ETone::Bad;
						word.expected = Join(score.expected);
						word.heard = Join(score.heard);
						word.canPlay = attempt->recording && score.startSeconds >= 0.0 && score.endSeconds > score.startSeconds;
						result.words.push_back(word);
					}
					result.expected = Join(attempt->result.expectedPhones);
					result.heard = Join(attempt->result.heardPhones);
					for (const scoring::SWeakPhone& weak : attempt->result.weakPhones)
						result.workOn.push_back({ weak.phone, weak.exampleWord });
					return result;
				}

				std::vector<SPracticeHistoryRow> GetHistory() override
				{
					std::vector<SPracticeHistoryRow> rows;
					for (const session::SHistoryEntry& entry : m_session->GetHistory())
					{
						SPracticeHistoryRow row;
						row.phrase = entry.phrase;
						if (entry.kind == session::SHistoryEntry::EKind::Error)
							row.note = entry.text;
						else if (entry.attempt && entry.attempt->mark.scored)
						{
							row.mark = entry.attempt->mark.text;
							row.tone = Tone(session::ToneOf(entry.attempt->mark.quality));
						}
						row.trend = entry.trend == session::ETrend::Up ? SPracticeHistoryRow::ETrend::Up
							: entry.trend == session::ETrend::Down ? SPracticeHistoryRow::ETrend::Down
							: entry.trend == session::ETrend::Same ? SPracticeHistoryRow::ETrend::Same : SPracticeHistoryRow::ETrend::None;
						rows.push_back(row);
					}
					return rows;
				}

			private:
				// Changes the saved settings of the session's language (validated: may throw).
				template <class TChange>
				void Save(const std::string& languageId, TChange change)
				{
					app::SLearningSettings learning = m_context->GetLearningSettings();
					app::SLanguageSettings language = m_context->GetLanguageSettings();
					const auto found = learning.languages.find(languageId);
					if (found != learning.languages.end())
						language = found->second;
					change(language);
					learning.languages[languageId] = language;
					m_context->SetLearningSettings(learning);
				}

				// Gives the text to the session's phrase source.
				bool ApplyText()
				{
					session::SSessionConfig config = m_session->GetConfig();
					config.sourceText = m_text;
					return m_session->Configure(config);
				}

				std::string ReadText() const
				{
					std::ifstream file(m_textFile, std::ios::binary);
					if (!file)
						return std::string();
					return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
				}

				// Losing the saved text is not worth failing the exercise: errors are ignored.
				void WriteText() const
				{
					std::ofstream file(m_textFile, std::ios::binary | std::ios::trunc);
					file.write(m_text.data(), std::streamsize(m_text.size()));
				}

			private:
				app::IAppContextPtr m_context;
				std::filesystem::path m_textFile;
				std::string m_text;
				session::ITrainingSessionPtr m_session;
				session::SAttemptPtr m_shown;      // the take of the last GetStatus()
			};
		}

		std::unique_ptr<IPracticeSession> CreatePracticeSession(const app::IAppContextPtr& context)
		{
			return std::unique_ptr<IPracticeSession>(new CPracticeSession(context));
		}
	}
}
