#include "RetellingSession.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace retelling
		{
			namespace
			{
				typedef std::chrono::steady_clock TClock;

				class CRetellingSession final : public IRetellingSession, private audio::IRecorderListener, private common::IProgressListener
				{
				public:
					CRetellingSession(audio::IRecorderPtr recorder, audio::IAudioPlayerPtr player, TSpeechToTextProvider speechToText,
						TLanguageModelProvider languageModel, const SRetellingConfig& config)
						: m_recorder(std::move(recorder))
						, m_player(std::move(player))
						, m_speechToText(std::move(speechToText))
						, m_languageModel(std::move(languageModel))
						, m_config(config)
						, m_check(config.check)
					{
						if (!m_recorder || !m_player || !m_speechToText)
							throw CommonLib::CExcBase("Retelling: the recorder, the player and the speech-to-text provider are required");
						if (!m_config.language)
							throw CommonLib::CExcBase("Retelling: the language is required");
						m_recorder->SetListener(this);
					}

					~CRetellingSession() override
					{
						m_cancel.Cancel();
						try
						{
							m_recorder->Cancel();
						}
						catch (const std::exception&)
						{
						}
						m_recorder->SetListener(nullptr);
						bool playing = false;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							playing = m_playingTake;
						}
						if (playing)
						{
							try
							{
								m_player->Stop();
							}
							catch (const std::exception&)
							{
							}
						}
						std::lock_guard<std::mutex> control(m_controlMutex);
						if (m_worker.joinable())
							m_worker.join();
					}

					void SetSourceText(const std::string& text) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_sourceText = text;
					}

					std::string GetSourceText() const override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						return m_sourceText;
					}

					void SetCheck(ERetellingCheck check) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_check = check;
					}

					ERetellingCheck GetCheck() const override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						return m_check;
					}

					bool StartRecording() override
					{
						std::lock_guard<std::mutex> control(m_controlMutex);
						bool playing = false;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_state != ERetellingState::Idle)
								return false;
							playing = m_playingTake;
							m_playingTake = false;
						}
						try
						{
							if (playing)
								m_player->Stop();
							{
								std::lock_guard<std::mutex> lock(m_mutex);
								m_state = ERetellingState::Recording;
								m_level = 0.0f;
								m_speechHeard = false;
								m_recordStart = TClock::now();
							}
							m_recorder->Start(m_config.recorder);
						}
						catch (const std::exception& exc)
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_state = ERetellingState::Idle;
							SetMessageLocked(exc.what(), true);
							return false;
						}
						return true;
					}

					bool Stop() override
					{
						ERetellingState state = ERetellingState::Idle;
						bool playing = false;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							state = m_state;
							playing = m_playingTake;
							if (state == ERetellingState::Idle)
								m_playingTake = false;
						}
						try
						{
							if (state == ERetellingState::Recording)
								m_recorder->Stop();          // the take arrives in OnRecordFinished
							else if (state == ERetellingState::Transcribing)
								m_cancel.Cancel();           // the worker ends with "Cancelled"
							else if (playing)
								m_player->Stop();
							else
								return false;
						}
						catch (const std::exception& exc)
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							SetMessageLocked(exc.what(), true);
							return false;
						}
						return true;
					}

					bool PlayTake() override
					{
						audio::SUtterancePtr take;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_state != ERetellingState::Idle || !m_take)
								return false;
							take = m_take;
						}
						try
						{
							m_player->Play(std::make_shared<audio::SAudioClip>(take->samples, take->format));
							std::lock_guard<std::mutex> lock(m_mutex);
							m_playingTake = true;
						}
						catch (const std::exception& exc)
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							SetMessageLocked(exc.what(), true);
							return false;
						}
						return true;
					}

					SRetellingStatus GetStatus() override
					{
						bool playing = false;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							playing = m_playingTake;
						}
						if (playing && !m_player->IsPlaying())
							playing = false;

						std::lock_guard<std::mutex> lock(m_mutex);
						if (!playing)
							m_playingTake = false;
						SRetellingStatus status;
						status.state = m_state;
						if (m_state == ERetellingState::Recording)
						{
							status.inputLevel = m_level;
							status.recordingSeconds = std::chrono::duration<double>(TClock::now() - m_recordStart).count();
							status.speechHeard = m_speechHeard;
						}
						status.stage = m_stage;
						status.progress = m_progress;
						if (m_state == ERetellingState::Transcribing)
						{
							status.stageSeconds = std::chrono::duration<double>(TClock::now() - m_stageStart).count();
							status.step = m_step;
							status.steps = m_steps;
						}
						status.playingTake = m_playingTake;
						status.message = m_message;
						status.messageIsError = m_messageIsError;
						status.messageId = m_messageId;
						status.attempt = m_attempt;
						status.hasTake = m_take != nullptr;
						status.canRecord = m_state == ERetellingState::Idle;
						status.canStop = m_state != ERetellingState::Idle || m_playingTake;
						status.canPlayTake = m_state == ERetellingState::Idle && m_take != nullptr && !m_playingTake;
						return status;
					}

				private:
					// m_mutex is held.
					void SetMessageLocked(const std::string& message, bool error)
					{
						m_message = message;
						m_messageIsError = error;
						++m_messageId;
					}

					// ---- the recorder (its worker thread) ----

					void OnRecordStarted() override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_recordStart = TClock::now();
					}

					void OnLevel(const audio::SAudioLevel& level) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_level = level.peak;
					}

					void OnSpeechDetected() override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_speechHeard = true;
					}

					void OnRecordFinished(audio::SUtterancePtr utterance) override
					{
						std::lock_guard<std::mutex> control(m_controlMutex);
						if (m_worker.joinable())
							m_worker.join();   // the previous judging ended before this recording began
						std::string sourceText;
						ERetellingCheck check = ERetellingCheck::KeyWords;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_state != ERetellingState::Recording)
								return;
							check = m_check;
							if (!utterance || !utterance->speechDetected || utterance->DurationSeconds() < m_config.minSeconds)
							{
								m_state = ERetellingState::Idle;
								SetMessageLocked("Nothing was heard. Check the microphone and try again.", false);
								return;
							}
							m_take = utterance;
							m_state = ERetellingState::Transcribing;
							m_stage = "Loading the speech-to-text model";
							m_progress = 0.0;
							m_stageStart = TClock::now();
							m_step = 1;
							m_steps = check == ERetellingCheck::LanguageModel ? 2 : 1;
							m_cancel.Reset();
							sourceText = m_sourceText;
						}
						m_worker = std::thread([this, utterance, sourceText, check]() { Judge(utterance, sourceText, check); });
					}

					void OnRecordError(const std::string& message) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_state == ERetellingState::Recording)
							m_state = ERetellingState::Idle;
						SetMessageLocked(message, true);
					}

					// ---- judging (the worker thread) ----

					void OnProgress(const std::string&, uint64_t done, uint64_t total) override
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_progress = total > 0 ? double(done) / double(total) : 0.0;
					}

					void SetStage(const char* stage, uint32_t step)
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_stage = stage;
						m_progress = 0.0;
						m_stageStart = TClock::now();
						m_step = step;
					}

					// The language model's feedback, into the attempt; a failure is told, the
					// key-word result stands.
					void AddFeedback(SRetellingAttempt& attempt)
					{
						try
						{
							if (!m_languageModel)
								throw CommonLib::CExcBase("There is no language model in this program");
							SetStage("Loading the language model", 2);
							const llm::ILanguageModelPtr model = m_languageModel();
							if (!model)
								throw CommonLib::CExcBase("The language model is not available");
							SetStage("Writing feedback", 2);
							attempt.feedback = WriteFeedback(*model, attempt.sourceText, attempt.transcript, *m_config.language, this, &m_cancel);
							if (m_cancel.IsCancelled())
								attempt.feedbackProblem = "The feedback was cancelled.";
						}
						catch (const std::exception& exc)
						{
							attempt.feedback = SRetellingFeedback();
							attempt.feedbackProblem = exc.what();
						}
					}

					void Judge(const audio::SUtterancePtr& utterance, const std::string& sourceText, ERetellingCheck check)
					{
						std::string message;
						bool error = false;
						SRetellingAttemptPtr judged;
						try
						{
							const stt::ISpeechToTextPtr engine = m_speechToText(this);
							if (!engine)
								throw CommonLib::CExcBase("Speech to text is not available");
							SetStage("Turning speech into text", 1);
							const stt::STranscript transcript = engine->Transcribe(utterance->samples, m_config.language->languageCode, this, &m_cancel);
							if (m_cancel.IsCancelled())
								message = "Cancelled.";
							else if (transcript.text.empty())
								message = "No words were recognized in the recording.";
							else
							{
								auto attempt = std::make_shared<SRetellingAttempt>();
								attempt->sourceText = sourceText;
								attempt->transcript = transcript.text;
								attempt->seconds = utterance->DurationSeconds();
								attempt->result = EvaluateRetelling(sourceText, transcript.text, attempt->seconds, *m_config.language);
								attempt->check = check;
								if (check == ERetellingCheck::LanguageModel)
									AddFeedback(*attempt);
								judged = attempt;
							}
						}
						catch (const std::exception& exc)
						{
							message = exc.what();
							error = true;
						}

						std::lock_guard<std::mutex> lock(m_mutex);
						m_state = ERetellingState::Idle;
						m_stage.clear();
						m_progress = 0.0;
						if (judged)
						{
							auto attempt = std::make_shared<SRetellingAttempt>(*judged);
							attempt->id = ++m_attemptId;
							m_attempt = attempt;
						}
						else
							SetMessageLocked(message, error);
					}

				private:
					const audio::IRecorderPtr m_recorder;
					const audio::IAudioPlayerPtr m_player;
					const TSpeechToTextProvider m_speechToText;
					const TLanguageModelProvider m_languageModel;   // may be null
					const SRetellingConfig m_config;

					std::mutex m_controlMutex;      // starting a recording, and the worker thread object
					std::thread m_worker;
					common::CCancelFlag m_cancel;

					mutable std::mutex m_mutex;     // guards everything below
					ERetellingState m_state = ERetellingState::Idle;
					ERetellingCheck m_check = ERetellingCheck::KeyWords;
					std::string m_sourceText;
					float m_level = 0.0f;
					bool m_speechHeard = false;
					TClock::time_point m_recordStart;
					std::string m_stage;
					double m_progress = 0.0;
					TClock::time_point m_stageStart;
					uint32_t m_step = 0;
					uint32_t m_steps = 0;
					bool m_playingTake = false;
					std::string m_message;
					bool m_messageIsError = false;
					uint64_t m_messageId = 0;
					audio::SUtterancePtr m_take;
					SRetellingAttemptPtr m_attempt;
					uint64_t m_attemptId = 0;
				};
			}

			IRetellingSessionPtr CreateRetellingSession(const audio::IRecorderPtr& recorder, const audio::IAudioPlayerPtr& player,
				const TSpeechToTextProvider& speechToText, const TLanguageModelProvider& languageModel, const SRetellingConfig& config)
			{
				return std::make_shared<CRetellingSession>(recorder, player, speechToText, languageModel, config);
			}
		}
	}
}
