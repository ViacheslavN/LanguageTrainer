#include "PracticeBridge.h"

#include <cmath>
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
			class CRetelling final : public IRetelling
			{
			public:
				explicit CRetelling(const app::IAppContextPtr& context)
					: m_context(context)
					, m_textFile(std::filesystem::u8path(context->GetPaths().dataDir) / "retelling-text.txt")
					, m_session(context->CreateRetellingSession())
					, m_reader(context->CreateDictationReader())
				{
					std::ifstream file(m_textFile, std::ios::binary);
					if (file)
						m_text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
					m_session->SetSourceText(m_text);
				}

				std::string GetText() const override { return m_text; }

				void SetText(const std::string& text) override
				{
					if (text == m_text)
						return;
					m_text = text;
					m_session->SetSourceText(text);
					// losing the saved text is not worth failing the exercise: errors are ignored
					std::ofstream file(m_textFile, std::ios::binary | std::ios::trunc);
					file.write(m_text.data(), std::streamsize(m_text.size()));
				}

				ERetellingCheck GetCheck() const override
				{
					return m_session->GetCheck() == retelling::ERetellingCheck::LanguageModel ? ERetellingCheck::LanguageModel : ERetellingCheck::KeyWords;
				}

				void SetCheck(ERetellingCheck check) override
				{
					const retelling::ERetellingCheck value = check == ERetellingCheck::LanguageModel ? retelling::ERetellingCheck::LanguageModel
						: retelling::ERetellingCheck::KeyWords;
					app::SLearningSettings learning = m_context->GetLearningSettings();
					learning.retellingCheck = value;
					m_context->SetLearningSettings(learning);
					m_session->SetCheck(value);
				}

				// ---- commands ----------------------------------------------------------------

				bool Listen() override
				{
					if (m_session->GetStatus().state != retelling::ERetellingState::Idle)
						return false;
					m_session->Stop();   // a recording being played back
					m_readerError.clear();
					return m_reader->Start(m_text, dictation::EReadMode::Listen);
				}

				bool Record() override
				{
					m_reader->Stop();
					return m_session->StartRecording();
				}

				bool Stop() override
				{
					if (IsReading())
					{
						m_reader->Stop();
						return true;
					}
					return m_session->Stop();
				}

				bool PlayTake() override
				{
					m_reader->Stop();
					return m_session->PlayTake();
				}

				// ---- what the view draws -----------------------------------------------------

				SRetellingStatus GetStatus() override
				{
					const retelling::SRetellingStatus session = m_session->GetStatus();
					const dictation::SReaderStatus reader = m_reader->GetStatus();
					const bool reading = reader.state != dictation::EReaderState::Idle;

					SRetellingStatus status;
					if (session.state == retelling::ERetellingState::Recording)
						status.state = SRetellingStatus::EState::Recording;
					else if (session.state == retelling::ERetellingState::Transcribing)
						status.state = SRetellingStatus::EState::Judging;
					else if (reading)
						status.state = SRetellingStatus::EState::ReadingText;
					else if (session.playingTake)
						status.state = SRetellingStatus::EState::PlayingTake;
					status.level = session.inputLevel;
					status.recordingSeconds = session.recordingSeconds;
					status.speechHeard = session.speechHeard;
					status.stage = session.stage;
					status.progress = session.progress;
					status.stageSeconds = session.stageSeconds;
					status.step = session.step;
					status.steps = session.steps;

					// the session's messages, and a reading that failed, as one stream
					if (!reader.error.empty() && reader.error != m_readerError)
					{
						m_readerError = reader.error;
						++m_readerMessages;
						m_readerLast = true;
					}
					if (session.messageId != m_sessionMessageId)
					{
						m_sessionMessageId = session.messageId;
						m_readerLast = false;
					}
					status.message = m_readerLast ? m_readerError : session.message;
					status.messageIsError = m_readerLast || session.messageIsError;
					status.messageId = session.messageId + m_readerMessages;

					const bool idle = session.state == retelling::ERetellingState::Idle;
					status.canListen = idle && !reading;
					status.canRecord = session.canRecord;
					status.canStop = session.canStop || reading;
					status.canPlayTake = session.canPlayTake && !reading;

					m_shown = session.attempt;
					status.resultId = m_shown ? m_shown->id : 0;

					const std::string problem = m_context->GetSpeechToTextProblem();
					if (!problem.empty())
						status.notices.push_back(problem + " Your retelling is recorded, but it cannot be judged.");
					if (problem.empty() && m_session->GetCheck() == retelling::ERetellingCheck::LanguageModel)
					{
						const std::string modelProblem = m_context->GetLanguageModelProblem();
						if (!modelProblem.empty())
							status.notices.push_back(modelProblem + " Your retelling is judged by key words only.");
					}
					const app::SResourceStatus synthesizer = m_context->GetStatus().synthesizer;
					if (synthesizer.state == app::EResourceState::NotInstalled)
						status.notices.push_back("The voice model is not installed: the text cannot be read aloud.");
					else if (synthesizer.state == app::EResourceState::Failed)
						status.notices.push_back("The voice model could not be loaded: " + synthesizer.error);
					return status;
				}

				SRetellingResult GetResult() override
				{
					SRetellingResult result;
					const retelling::SRetellingAttemptPtr attempt = m_shown;
					if (!attempt)
						return result;
					const retelling::SRetellingResult& judged = attempt->result;
					result.id = attempt->id;
					result.score = unsigned(std::lround(judged.score));
					if (result.score >= 80)
					{
						result.verdict = "Excellent";
						result.tone = ETone::Good;
					}
					else if (result.score >= 60)
					{
						result.verdict = "Good";
						result.tone = ETone::Good;
					}
					else if (result.score >= 35)
					{
						result.verdict = "Partly told";
						result.tone = ETone::Warning;
					}
					else
					{
						result.verdict = "Much is missing";
						result.tone = ETone::Bad;
					}
					result.transcript = attempt->transcript;
					for (const retelling::SSentenceCoverage& coverage : judged.sentences)
					{
						SRetellingSentence sentence;
						sentence.text = coverage.text;
						sentence.state = coverage.coverage == retelling::ECoverage::Covered ? SRetellingSentence::EState::Covered
							: coverage.coverage == retelling::ECoverage::Partly ? SRetellingSentence::EState::Partly : SRetellingSentence::EState::Missed;
						sentence.percent = unsigned(std::lround(coverage.share * 100.0));
						sentence.missedWords = coverage.missedWords;
						result.sentences.push_back(sentence);
					}
					result.covered = judged.covered;
					result.partly = judged.partly;
					result.missed = judged.missed;
					result.seconds = attempt->seconds;
					result.wordsSpoken = judged.wordsSpoken;
					result.wordsPerMinute = unsigned(std::lround(judged.wordsPerMinute));
					result.ownWordsPercent = unsigned(std::lround(judged.ownWordsShare * 100.0));
					result.feedbackAsked = attempt->check == retelling::ERetellingCheck::LanguageModel;
					result.feedbackProblem = attempt->feedbackProblem;
					result.feedbackScore = attempt->feedback.score;
					result.feedbackSummary = attempt->feedback.summary;
					result.feedbackMissing = attempt->feedback.missing;
					result.feedbackWrong = attempt->feedback.wrong;
					result.feedbackLanguage = attempt->feedback.language;
					result.order = judged.order < 0.0 ? SRetellingResult::EOrder::Unknown
						: judged.order >= 0.999 ? SRetellingResult::EOrder::InOrder : SRetellingResult::EOrder::Mixed;
					return result;
				}

			private:
				bool IsReading() const
				{
					return m_reader->GetStatus().state != dictation::EReaderState::Idle;
				}

			private:
				app::IAppContextPtr m_context;
				std::filesystem::path m_textFile;
				std::string m_text;
				retelling::IRetellingSessionPtr m_session;
				dictation::IDictationReaderPtr m_reader;        // reads the text aloud
				retelling::SRetellingAttemptPtr m_shown;        // the result of the last GetStatus()

				std::string m_readerError;                      // the reading's last error that was reported
				uint64_t m_readerMessages = 0;
				uint64_t m_sessionMessageId = 0;
				bool m_readerLast = false;                      // the newest message is the reading's
			};
		}

		std::unique_ptr<IRetelling> CreateRetelling(const app::IAppContextPtr& context)
		{
			return std::unique_ptr<IRetelling>(new CRetelling(context));
		}
	}
}
