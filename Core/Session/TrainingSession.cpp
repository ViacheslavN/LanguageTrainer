// The practice loop of the reference app.py (on_generate_phrase, trigger_recording_*,
// analyze_recording, on_test_reference, the playback buttons) without the UI: one worker
// thread runs every step and is the only thread that touches the recorder and the player;
// commands check the state, move it on at once (so a double click is refused) and queue
// the work. The UI reads snapshots.

#include "TrainingSession.h"

#include "Core/Common/Text.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <chrono>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace session
		{
			const char* ToString(ESessionState state)
			{
				switch (state)
				{
				case ESessionState::Loading: return "loading";
				case ESessionState::Idle: return "idle";
				case ESessionState::Preparing: return "preparing";
				case ESessionState::Ready: return "ready";
				case ESessionState::Playing: return "playing";
				case ESessionState::Recording: return "recording";
				case ESessionState::Analyzing: return "analyzing";
				case ESessionState::Error: return "error";
				}
				return "";
			}

			namespace
			{
				// The reference's user-facing messages.
				const char* const NoTextMessage = "Please enter some practice text first.";
				const char* const NoPhraseMessage = "The model returned no phrase. Try again.";
				const char* const NoSpeechMessage = "Could not synthesize the reference audio.";
				const char* const TooShortMessage = "Audio is too short. Speak a little longer and try again.";
				const char* const MaxLengthMessage = "Reached maximum record limit - take cut off.";

				typedef std::chrono::steady_clock TClock;
				const std::chrono::milliseconds PollInterval(20);

				// Slowing or speeding by the sample rate (reference _play_reference_at): 24 kHz audio
				// played as 21.6 kHz is 0.9x - a lower pitch, and no backend-specific code.
				audio::SAudioClipPtr AtSpeed(const audio::SAudioClipPtr& clip, double speed)
				{
					if (!clip || speed <= 0.0 || speed == 1.0)
						return clip;
					audio::SAudioFormat format = clip->format;
					format.sampleRate = uint32_t(double(format.sampleRate) * speed);   // Python int()
					return std::make_shared<audio::SAudioClip>(clip->samples, format);
				}

				audio::SAudioClipPtr ClipOf(const audio::SUtterancePtr& utterance)
				{
					return std::make_shared<audio::SAudioClip>(utterance->samples, utterance->format);
				}

				class CProgressRelay final : public common::IProgressListener
				{
				public:
					explicit CProgressRelay(std::function<void(const std::string&, double)> report) : m_report(std::move(report)) {}

					void OnProgress(const std::string& stage, uint64_t done, uint64_t total) override
					{
						m_report(stage, total == 0 ? 0.0 : double(done) / double(total));
					}

				private:
					std::function<void(const std::string&, double)> m_report;
				};

				// A thread running queued jobs in order (the translations).
				class CJobThread
				{
				public:
					CJobThread() : m_thread([this]() { Run(); }) {}

					~CJobThread()
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_stopping = true;
							m_jobs.clear();
						}
						m_cv.notify_all();
						m_thread.join();
					}

					void Post(std::function<void()> job)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_stopping)
								return;
							m_jobs.push_back(std::move(job));
						}
						m_cv.notify_all();
					}

				private:
					void Run()
					{
						for (;;)
						{
							std::function<void()> job;
							{
								std::unique_lock<std::mutex> lock(m_mutex);
								m_cv.wait(lock, [this]() { return m_stopping || !m_jobs.empty(); });
								if (m_stopping)
									return;
								job = std::move(m_jobs.front());
								m_jobs.pop_front();
							}
							job();
						}
					}

				private:
					std::mutex m_mutex;
					std::condition_variable m_cv;
					std::deque<std::function<void()>> m_jobs;
					bool m_stopping = false;
					std::thread m_thread;
				};
			}

			class CTrainingSession final : public ITrainingSession, private audio::IRecorderListener
			{
			public:
				typedef std::function<void(const common::ICancelToken&)> TJob;

				CTrainingSession(const SSessionDependencies& dependencies, const SSessionConfig& config)
					: m_deps(dependencies)
					, m_config(config)
					, m_tally(config.historyLimit)
					, m_random(std::random_device()())
				{
					if (!m_deps.recorder || !m_deps.player || !m_deps.phraseSource || !m_deps.engineFactory)
						throw CommonLib::CExcBase("Training session: the recorder, player, phrase source and engine factory are required");
					if (!m_config.language)
						throw CommonLib::CExcBase("Training session: no language");
					m_status.state = ESessionState::Loading;
					m_status.scoring = m_config.engine != scoring::EEngineType::None;
					m_deps.recorder->SetListener(this);
					m_worker = std::thread([this]() { Run(); });
					Post([this](const common::ICancelToken& cancel) { Load(cancel); });
				}

				~CTrainingSession() override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_stopping = true;
						m_listener = nullptr;
						if (m_current)
							m_current->Cancel();
						m_jobs.clear();
					}
					m_skipPlayback = true;
					m_cv.notify_all();
					m_worker.join();
					m_side.reset();
					// The worker has ended: this thread owns the devices now.
					try
					{
						m_deps.recorder->Cancel();
					}
					catch (const std::exception&)
					{
					}
					m_deps.recorder->SetListener(nullptr);
					try
					{
						m_deps.player->Stop();
					}
					catch (const std::exception&)
					{
					}
				}

				void SetListener(ISessionListener* listener) override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					m_listener = listener;
				}

				// ---- configuration -------------------------------------------------------

				bool Configure(const SSessionConfig& config) override
				{
					if (!config.language)
						return false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const bool reload = config.language->id != m_config.language->id || config.engine != m_config.engine;
						if (reload)
						{
							if (Busy())
								return false;
							m_config = config;
							m_tally.SetHistoryLimit(config.historyLimit);
							// A new language starts over: its phrases, voices and models differ.
							ClearPhrase();
							m_status.state = ESessionState::Loading;
							m_status.scoring = config.engine != scoring::EEngineType::None;
							if (m_current)
								m_current->Cancel();
							m_skipPlayback = true;
							m_jobs.clear();
							PostLocked([this](const common::ICancelToken&) { StopDevices(); });
							PostLocked([this](const common::ICancelToken& cancel) { Load(cancel); });
							Touch();
						}
						else
						{
							const bool newVoice = EffectiveVoice(config) != EffectiveVoice(m_config) || config.randomVoice != m_config.randomVoice;
							m_config = config;
							m_tally.SetHistoryLimit(config.historyLimit);
							if (newVoice && !config.randomVoice && m_status.state == ESessionState::Ready && !m_status.phrase.empty() && m_synthesizer)
							{
								m_status.state = ESessionState::Preparing;
								m_status.prepare = EPrepareStage::Speech;
								const std::string phrase = m_status.phrase;
								PostLocked([this, phrase](const common::ICancelToken& cancel) { Prepare(phrase, true, cancel); });
							}
							Touch();
						}
					}
					Notify();
					return true;
				}

				SSessionConfig GetConfig() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_config;
				}

				bool Reload() override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state != ESessionState::Error)
							return false;
						m_status.state = ESessionState::Loading;
						m_status.error.clear();
						PostLocked([this](const common::ICancelToken& cancel) { Load(cancel); });
						Touch();
					}
					Notify();
					return true;
				}

				// ---- phrases ----------------------------------------------------------------

				bool NextPhrase() override
				{
					return StartPreparing(std::nullopt);
				}

				bool SetPhrase(const std::string& phrase) override
				{
					const std::string text = common::StripText(phrase);
					if (text.empty())
						return false;
					return StartPreparing(text);
				}

				// ---- playback ------------------------------------------------------------------

				bool PlayPrompt(bool slow) override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!Interruptible() || !m_status.prompt)
							return false;
						const double speed = slow ? SlowSpeed(m_config) : m_config.promptSpeed;
						const audio::SAudioClipPtr clip = AtSpeed(m_status.prompt, speed);
						const uint64_t token = BeginPlaying(EPlayback::Prompt);
						PostLocked([this, clip, token](const common::ICancelToken&) { PlayPlain(clip, token); });
					}
					Notify();
					return true;
				}

				bool SpeakWord(const std::string& word, bool slow) override
				{
					const std::string text = common::StripText(word);
					if (text.empty())
						return false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!Interruptible() || !m_synthesizer)
							return false;
						// A clicked phrase word plays slowly; an example word at normal speed.
						const double speed = slow ? SlowSpeed(m_config) : 1.0;
						const std::string voice = m_status.voice;
						const uint64_t token = BeginPlaying(EPlayback::Word);
						PostLocked([this, text, voice, speed, token](const common::ICancelToken& cancel)
						{
							tts::SSynthesisOptions options;
							options.voiceId = voice;
							audio::SAudioClipPtr clip = m_synthesizer->Synthesize(text, options, &cancel);
							if (cancel.IsCancelled() || !clip || clip->samples.empty())
							{
								SettleIfPlaying(token);
								return;
							}
							PlayPlain(AtSpeed(clip, speed), token);
						});
					}
					Notify();
					return true;
				}

				bool PlayTake(const SAttemptPtr& attempt) override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const SAttemptPtr take = attempt ? attempt : m_lastTake;
						if (!Interruptible() || !take || !take->recording || take->recording->samples.empty())
							return false;
						const audio::SAudioClipPtr clip = ClipOf(take->recording);
						const uint64_t token = BeginPlaying(EPlayback::Take);
						PostLocked([this, clip, token](const common::ICancelToken&) { PlayPlain(clip, token); });
					}
					Notify();
					return true;
				}

				bool PlayTakePart(const SAttemptPtr& attempt, double startSeconds, double endSeconds) override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const SAttemptPtr take = attempt ? attempt : m_lastTake;
						if (!Interruptible() || !take || !take->recording || take->recording->samples.empty())
							return false;
						const audio::SUtterance& recording = *take->recording;
						const double rate = double(recording.format.sampleRate) * double((std::max)(1u, uint32_t(recording.format.channels)));
						const size_t frame = (std::max)(size_t(1), size_t(recording.format.channels));
						size_t from = size_t((std::max)(0.0, startSeconds) * rate);
						size_t to = endSeconds <= startSeconds ? 0 : size_t(endSeconds * rate);
						from -= from % frame;
						to = (std::min)(to - to % frame, recording.samples.size());
						if (from >= to)
							return false;
						const audio::SAudioClipPtr clip = std::make_shared<audio::SAudioClip>(
							std::vector<float>(recording.samples.begin() + ptrdiff_t(from), recording.samples.begin() + ptrdiff_t(to)), recording.format);
						const uint64_t token = BeginPlaying(EPlayback::Take);
						PostLocked([this, clip, token](const common::ICancelToken&) { PlayPlain(clip, token); });
					}
					Notify();
					return true;
				}

				bool StopPlayback() override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					if (m_status.state != ESessionState::Playing)
						return false;
					if (m_status.analyzeAfterPlayback)
					{
						m_skipPlayback = true;   // the waiting job stops it and analyses
						return true;
					}
					// Done at once; a playback job still queued sees the new token and skips.
					++m_playToken;
					Settle();
					PostLocked([this](const common::ICancelToken&) { m_deps.player->Stop(); });
					return true;
				}

				// ---- takes -----------------------------------------------------------------------

				bool StartAttempt() override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!Interruptible() || m_status.phrase.empty())
							return false;
						m_status.state = ESessionState::Recording;
						m_status.playback = EPlayback::None;
						m_status.inputLevel = audio::SAudioLevel();
						m_status.speechHeard = false;
						m_recordStart = TClock::now();
						const audio::SRecorderParams params = m_config.recorder;
						PostLocked([this, params](const common::ICancelToken&)
						{
							// never record the prompt: silence the speaker first
							m_deps.player->Stop();
							try
							{
								m_deps.recorder->Start(params);
							}
							catch (const std::exception& exc)
							{
								std::lock_guard<std::mutex> lock(m_mutex);
								if (m_status.state == ESessionState::Recording)
									Settle();
								NoticeLocked(std::string("Cannot start recording: ") + exc.what(), true);
							}
						});
						Touch();
					}
					Notify();
					return true;
				}

				bool StopAttempt() override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					if (m_status.state != ESessionState::Recording)
						return false;
					PostLocked([this](const common::ICancelToken&) { m_deps.recorder->Stop(); });
					return true;
				}

				bool TestWithReference() override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!Interruptible() || !m_status.prompt || !m_engine)
							return false;
						const audio::SAudioClipPtr prompt = m_status.prompt;
						BeginPlaying(EPlayback::SelfTest);
						m_status.analyzeAfterPlayback = true;
						m_skipPlayback = false;
						PostLocked([this, prompt](const common::ICancelToken& cancel)
						{
							if (!PlayAndWait(prompt, cancel))
								return;
							// the prompt analysed as if the user had said it
							auto utterance = std::make_shared<audio::SUtterance>();
							utterance->samples = prompt->samples;
							utterance->format = prompt->format;
							utterance->speechDetected = true;
							Analyze(utterance, true, cancel);
						});
					}
					Notify();
					return true;
				}

				bool Cancel() override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						const ESessionState state = m_status.state;
						if (state == ESessionState::Loading || state == ESessionState::Error
							|| state == ESessionState::Idle || state == ESessionState::Ready)
							return false;
						if (m_current)
							m_current->Cancel();
						m_skipPlayback = true;
						m_jobs.clear();
						const bool recording = state == ESessionState::Recording;
						PostLocked([this, recording](const common::ICancelToken&)
						{
							if (recording)
								m_deps.recorder->Cancel();
							m_deps.player->Stop();
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_status.state != ESessionState::Loading && m_status.state != ESessionState::Error)
								Settle();
						});
					}
					Notify();
					return true;
				}

				// ---- status ------------------------------------------------------------------------

				SSessionStatus GetStatus() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					SSessionStatus status = m_status;
					status.stats = m_tally.GetStats();
					status.historyRevision = m_tally.GetRevision();
					if (status.state == ESessionState::Recording)
						status.recordingSeconds = std::chrono::duration<double>(TClock::now() - m_recordStart).count();
					const bool free = Interruptible();
					status.canNextPhrase = status.state == ESessionState::Idle || free;
					status.canRecord = free && !status.phrase.empty();
					status.canStop = status.state == ESessionState::Recording || status.state == ESessionState::Playing;
					status.canPlayPrompt = free && status.prompt != nullptr;
					status.canPlayTake = free && m_lastTake != nullptr;
					status.canSelfTest = free && status.prompt != nullptr && m_engine != nullptr;
					return status;
				}

				std::vector<SHistoryEntry> GetHistory() const override
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					return m_tally.GetHistory();
				}

			private:
				// ---- recorder events (its worker thread) ------------------------------------

				void OnRecordStarted() override
				{
				}

				void OnLevel(const audio::SAudioLevel& level) override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state != ESessionState::Recording)
							return;
						m_status.inputLevel = level;
						Touch();
					}
					Notify();
				}

				void OnSpeechDetected() override
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state != ESessionState::Recording)
							return;
						m_status.speechHeard = true;
						Touch();
					}
					Notify();
				}

				void OnRecordFinished(audio::SUtterancePtr utterance) override
				{
					Post([this, utterance](const common::ICancelToken& cancel) { FinishTake(utterance, cancel); });
				}

				void OnRecordError(const std::string& message) override
				{
					Post([this, message](const common::ICancelToken&)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_status.state == ESessionState::Recording)
								Settle();
							NoticeLocked("Recording failed: " + message, true);
						}
						Notify();
					});
				}

				// ---- the worker --------------------------------------------------------------------

				void Run()
				{
					for (;;)
					{
						TJob job;
						std::shared_ptr<common::CCancelFlag> flag;
						bool poll = false;
						{
							std::unique_lock<std::mutex> lock(m_mutex);
							if (m_jobs.empty() && !m_stopping)
							{
								if (PlainPlaying())
									m_cv.wait_for(lock, PollInterval);
								else
									m_cv.wait(lock, [this]() { return m_stopping || !m_jobs.empty() || PlainPlaying(); });
							}
							if (m_stopping)
								return;
							if (!m_jobs.empty())
							{
								job = std::move(m_jobs.front());
								m_jobs.pop_front();
								m_current = std::make_shared<common::CCancelFlag>();
								flag = m_current;
							}
							else
								poll = PlainPlaying();
						}
						if (job)
						{
							RunJob(job, *flag);
							std::lock_guard<std::mutex> lock(m_mutex);
							m_current.reset();
						}
						else if (poll)
							PollPlayback();
					}
				}

				void RunJob(const TJob& job, const common::ICancelToken& cancel)
				{
					try
					{
						job(cancel);
					}
					catch (const std::exception& exc)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (m_status.state != ESessionState::Loading && m_status.state != ESessionState::Error)
								Settle();
							NoticeLocked(exc.what(), true);
						}
						Notify();
					}
				}

				void Post(TJob job)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						PostLocked(std::move(job));
					}
				}

				void PostLocked(TJob job)
				{
					if (m_stopping)
						return;
					m_jobs.push_back(std::move(job));
					m_cv.notify_all();
				}

				void PostFrontLocked(TJob job)
				{
					if (m_stopping)
						return;
					m_jobs.push_front(std::move(job));
					m_cv.notify_all();
				}

				void StopDevices()
				{
					try
					{
						m_deps.recorder->Cancel();
					}
					catch (const std::exception&)
					{
					}
					m_deps.player->Stop();
				}

				// ---- loading -----------------------------------------------------------------------

				void Load(const common::ICancelToken& cancel)
				{
					SSessionConfig config;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						config = m_config;
						m_engine.reset();          // free the old models before loading new ones
						m_synthesizer.reset();
						m_status.progressStage = "Pronunciation engine";
						m_status.progress = 0.0;
						Touch();
					}
					Notify();
					CProgressRelay progress([this](const std::string& stage, double fraction)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_status.progressStage = stage;
							m_status.progress = fraction;
							Touch();
						}
						Notify();
					});
					try
					{
						m_deps.phraseSource->Reset();
						scoring::IPronunciationEnginePtr engine = m_deps.engineFactory->CreateEngine(config.engine, config.language);
						engine->Load(&progress, &cancel);
						if (cancel.IsCancelled() || !engine->IsLoaded())
							return;   // a newer Configure() or the destructor; the next job takes over
						tts::ISpeechSynthesizerPtr synthesizer;
						if (m_deps.synthesizerFactory)
							synthesizer = m_deps.synthesizerFactory->CreateSynthesizer(*config.language, &progress);
						if (cancel.IsCancelled())
							return;
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_engine = engine;
							m_synthesizer = synthesizer;
							m_status.progressStage.clear();
							m_status.progress = 1.0;
							Settle();
						}
					}
					catch (const std::exception& exc)
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_status.state = ESessionState::Error;
						m_status.error = exc.what();
						m_status.progressStage.clear();
						Touch();
					}
					Notify();
				}

				// ---- preparing a phrase ------------------------------------------------------------

				bool StartPreparing(std::optional<std::string> phrase)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!(m_status.state == ESessionState::Idle || Interruptible()))
							return false;
						m_status.state = ESessionState::Preparing;
						m_status.prepare = phrase ? EPrepareStage::Speech : EPrepareStage::Phrase;
						m_status.playback = EPlayback::None;
						PostLocked([this, phrase](const common::ICancelToken& cancel) { Prepare(phrase, false, cancel); });
						Touch();
					}
					Notify();
					return true;
				}

				// reference _generate_and_prompt; revoice: the same phrase in a new voice
				void Prepare(std::optional<std::string> text, bool revoice, const common::ICancelToken& cancel)
				{
					m_deps.player->Stop();
					SSessionConfig config;
					std::string currentVoice;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						config = m_config;
						currentVoice = m_status.voice;
					}

					std::string phrase;
					if (text)
						phrase = *text;
					else
					{
						if (common::StripText(config.sourceText).empty())
						{
							Fail(NoTextMessage);
							return;
						}
						llm::SPhraseRequest request;
						request.language = config.language;
						request.level = config.level;
						request.length = config.phraseLength;
						request.sourceText = config.sourceText;
						try
						{
							phrase = common::StripText(m_deps.phraseSource->NextPhrase(request, &cancel));
						}
						catch (const std::exception& exc)
						{
							Fail(std::string("Could not get a phrase: ") + exc.what());
							return;
						}
						if (cancel.IsCancelled())
							return;
						if (phrase.empty())
						{
							Fail(NoPhraseMessage);
							return;
						}
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_status.prepare = EPrepareStage::Speech;
							Touch();
						}
						Notify();
					}

					const std::string voice = revoice ? EffectiveVoice(config) : ChooseVoice(config, currentVoice);
					audio::SAudioClipPtr prompt;
					if (m_synthesizer)
					{
						tts::SSynthesisOptions options;
						options.voiceId = voice;
						try
						{
							prompt = m_synthesizer->Synthesize(phrase, options, &cancel);
						}
						catch (const std::exception& exc)
						{
							Fail(std::string(NoSpeechMessage) + " " + exc.what());
							return;
						}
						if (cancel.IsCancelled())
							return;
						if (!prompt || prompt->samples.empty())
						{
							Fail(NoSpeechMessage);
							return;
						}
					}

					uint64_t phraseId = 0;
					bool play = false;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state != ESessionState::Preparing)
							return;
						if (!revoice)
						{
							m_status.phraseId += 1;
							m_status.translation.clear();
							m_status.lastAttempt.reset();
							m_status.lastIsSelfTest = false;
							m_lastTake.reset();
							m_phraseTakes = 0;
						}
						phraseId = m_status.phraseId;
						m_status.phrase = phrase;
						m_status.voice = m_synthesizer ? voice : std::string();
						m_status.prompt = prompt;
						m_status.prepare = EPrepareStage::None;
						play = prompt && config.autoPlayPrompt;
						if (play)
						{
							const uint64_t token = BeginPlaying(EPlayback::Prompt);
							PostFrontLocked([this, prompt, token, speed = config.promptSpeed](const common::ICancelToken&)
							{
								PlayPlain(AtSpeed(prompt, speed), token);
							});
						}
						else
							Settle();
						Touch();
					}
					Notify();
					if (!revoice)
						Translate(phraseId, phrase, config);
				}

				// reference _next_reference_voice: the chosen voice, or with randomVoice another
				// voice of the accent than the last phrase's, so every phrase changes voice.
				std::string ChooseVoice(const SSessionConfig& config, const std::string& current)
				{
					if (!config.randomVoice || !m_synthesizer)
						return EffectiveVoice(config);
					std::vector<std::string> candidates;
					for (const tts::SVoice& voice : m_synthesizer->GetVoices())
					{
						if (voice.id != current)
							candidates.push_back(voice.id);
					}
					if (candidates.empty())
						return EffectiveVoice(config);
					std::uniform_int_distribution<size_t> pick(0, candidates.size() - 1);
					return candidates[pick(m_random)];
				}

				static std::string EffectiveVoice(const SSessionConfig& config)
				{
					return !config.voice.empty() ? config.voice : (config.language ? config.language->ttsVoice : std::string());
				}

				static double SlowSpeed(const SSessionConfig& config)
				{
					const double slow = config.promptSpeed - config.slowDelta;
					return slow > config.slowMinimum ? slow : config.slowMinimum;
				}

				void Fail(const std::string& message)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state == ESessionState::Preparing)
							Settle();
						NoticeLocked(message, true);
					}
					Notify();
				}

				// reference _translate_into_panel: off the worker (a first call loads the model),
				// dropped when a newer phrase replaced this one meanwhile.
				void Translate(uint64_t phraseId, const std::string& phrase, const SSessionConfig& config)
				{
					if (config.translationTarget.empty() || !m_deps.translatorFactory || config.language->translationCode.empty())
						return;
					if (!m_side)
						m_side.reset(new CJobThread());
					m_side->Post([this, phraseId, phrase, config]()
					{
						std::string translation;
						try
						{
							if (!m_translator || m_translatorPath != config.translationModelPath)
							{
								m_translator = m_deps.translatorFactory->CreateTranslator(config.translationModelPath, nullptr);
								m_translatorPath = config.translationModelPath;
							}
							translation = m_translator->Translate(phrase, config.language->translationCode, config.translationTarget, nullptr);
						}
						catch (const std::exception& exc)
						{
							{
								std::lock_guard<std::mutex> lock(m_mutex);
								if (!m_translationFailed)
									NoticeLocked(std::string("Translation unavailable: ") + exc.what(), false);
								m_translationFailed = true;
							}
							Notify();
							return;
						}
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							if (translation.empty() || m_status.phraseId != phraseId)
								return;
							m_status.translation = translation;
							Touch();
						}
						Notify();
					});
				}

				// ---- playback ----------------------------------------------------------------------

				// Under the lock: the state for a playback the UI asked for. The token tells a job
				// whether its playback is still the current one when it gets to play.
				uint64_t BeginPlaying(EPlayback what)
				{
					m_status.state = ESessionState::Playing;
					m_status.playback = what;
					m_status.analyzeAfterPlayback = false;
					m_status.playbackPosition = 0.0;
					m_status.playbackDuration = 0.0;
					Touch();
					return ++m_playToken;
				}

				bool PlainPlaying() const
				{
					return m_status.state == ESessionState::Playing && !m_status.analyzeAfterPlayback;
				}

				void PlayPlain(const audio::SAudioClipPtr& clip, uint64_t token)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!PlainPlaying() || token != m_playToken)
							return;   // something else was asked for meanwhile
					}
					try
					{
						m_deps.player->Play(clip);
					}
					catch (const std::exception& exc)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							SettleIfPlayingLocked(token);
							NoticeLocked(std::string("Cannot play: ") + exc.what(), false);
						}
						Notify();
						return;
					}
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (token == m_playToken)
						{
							m_status.playbackDuration = clip->DurationSeconds();
							Touch();
						}
					}
					Notify();
				}

				// The worker between jobs while a plain playback runs.
				void PollPlayback()
				{
					const bool playing = m_deps.player->IsPlaying();
					const double position = playing ? m_deps.player->GetPositionSeconds() : 0.0;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!PlainPlaying() || !m_jobs.empty())
							return;
						if (playing)
							m_status.playbackPosition = position;
						else
							Settle();
						Touch();
					}
					Notify();
				}

				void SettleIfPlaying(uint64_t token)
				{
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						SettleIfPlayingLocked(token);
					}
					Notify();
				}

				void SettleIfPlayingLocked(uint64_t token)
				{
					if (PlainPlaying() && token == m_playToken)
						Settle();
				}

				// Plays a clip that is analysed afterwards and waits for it on the worker.
				// Returns false when cancelled (Cancel() settles the state); StopPlayback() only
				// cuts the playback short (m_skipPlayback, reset where the playback was begun).
				bool PlayAndWait(const audio::SAudioClipPtr& clip, const common::ICancelToken& cancel)
				{
					m_deps.player->Play(clip);
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_status.playbackDuration = clip->DurationSeconds();
						Touch();
					}
					Notify();
					while (m_deps.player->IsPlaying())
					{
						if (cancel.IsCancelled())
						{
							m_deps.player->Stop();
							return false;
						}
						if (m_skipPlayback)
						{
							m_deps.player->Stop();
							break;
						}
						m_deps.player->WaitFinished(uint32_t(PollInterval.count()));
						const double position = m_deps.player->GetPositionSeconds();
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							m_status.playbackPosition = position;
							Touch();
						}
						Notify();
					}
					return !cancel.IsCancelled();
				}

				// ---- a take ------------------------------------------------------------------------

				// reference analyze_recording
				void FinishTake(const audio::SUtterancePtr& utterance, const common::ICancelToken& cancel)
				{
					SSessionConfig config;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state != ESessionState::Recording)
							return;   // cancelled meanwhile
						config = m_config;
						if (utterance && utterance->stopReason == audio::ERecordStopReason::MaxLength)
							NoticeLocked(MaxLengthMessage, true);
						if (!utterance || utterance->DurationSeconds() < config.minTakeSeconds)
						{
							Settle();
							NoticeLocked(TooShortMessage, true);
						}
						else if (config.playBackTake)
						{
							BeginPlaying(EPlayback::Take);
							m_status.analyzeAfterPlayback = true;
							m_skipPlayback = false;
						}
						Touch();
					}
					Notify();
					if (!utterance || utterance->DurationSeconds() < config.minTakeSeconds)
						return;
					if (config.playBackTake && !PlayAndWait(ClipOf(utterance), cancel))
						return;
					Analyze(utterance, false, cancel);
				}

				void Analyze(const audio::SUtterancePtr& utterance, bool selfTest, const common::ICancelToken& cancel)
				{
					scoring::SAnalysisRequest request;
					scoring::IPronunciationEnginePtr engine;
					SSessionConfig config;
					std::string voice;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						m_status.state = ESessionState::Analyzing;
						m_status.playback = EPlayback::None;
						m_status.analyzeAfterPlayback = false;
						request.utterance = utterance;
						request.referenceText = m_status.phrase;
						request.referenceAudio = m_status.prompt;
						engine = m_engine;
						config = m_config;
						voice = m_status.voice;
						Touch();
					}
					Notify();

					scoring::SPronunciationResult result;
					try
					{
						if (!engine)
							throw CommonLib::CExcBase("no pronunciation engine is loaded");
						result = engine->Analyze(request, &cancel);
					}
					catch (const std::exception& exc)
					{
						{
							std::lock_guard<std::mutex> lock(m_mutex);
							Settle();
							NoticeLocked(std::string("Analysis error. Please try again. (") + exc.what() + ")", true);
						}
						Notify();
						return;
					}
					if (cancel.IsCancelled())
						return;

					auto attempt = std::make_shared<SAttempt>();
					attempt->phrase = request.referenceText;
					attempt->voice = voice;
					attempt->result = std::move(result);
					attempt->mark = MarkOf(attempt->result);
					attempt->recording = utterance;
					attempt->reference = request.referenceAudio;
					attempt->time = std::chrono::system_clock::now();
					if (config.analyzeProsody && m_deps.prosodyAnalyzer && request.referenceAudio)
					{
						try
						{
							attempt->prosody = std::make_shared<prosody::SProsodyComparison>(
								m_deps.prosodyAnalyzer->Compare(*ClipOf(utterance), *request.referenceAudio));
						}
						catch (const std::exception&)
						{
							// prosody is a bonus; the score stands without it
						}
					}

					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (m_status.state != ESessionState::Analyzing)
							return;
						if (!selfTest)
						{
							attempt->id = ++m_attemptCount;
							attempt->repeatIndex = m_phraseTakes++;
							m_lastTake = attempt;
							// the self-test is a pipeline check, not practice: kept out of the tally
							m_tally.AddAttempt(attempt);
						}
						m_status.lastAttempt = attempt;
						m_status.lastIsSelfTest = selfTest;
						Settle();
					}
					Notify();
				}

				// ---- state helpers (under the lock) ---------------------------------------------

				// Nothing runs that a new step would have to wait for (a plain playback is stopped).
				bool Interruptible() const
				{
					return m_status.state == ESessionState::Ready || PlainPlaying();
				}

				bool Busy() const
				{
					const ESessionState state = m_status.state;
					return state == ESessionState::Preparing || state == ESessionState::Recording || state == ESessionState::Analyzing
						|| (state == ESessionState::Playing && m_status.analyzeAfterPlayback);
				}

				void Settle()
				{
					m_status.state = m_status.phrase.empty() ? ESessionState::Idle : ESessionState::Ready;
					m_status.playback = EPlayback::None;
					m_status.prepare = EPrepareStage::None;
					m_status.analyzeAfterPlayback = false;
					m_status.playbackPosition = 0.0;
					m_status.playbackDuration = 0.0;
					m_status.inputLevel = audio::SAudioLevel();
					Touch();
				}

				void ClearPhrase()
				{
					m_status.phrase.clear();
					m_status.translation.clear();
					m_status.voice.clear();
					m_status.prompt.reset();
					m_status.lastAttempt.reset();
					m_status.lastIsSelfTest = false;
					m_lastTake.reset();
					m_phraseTakes = 0;
					m_status.phraseId += 1;
				}

				// A notice for the UI; 'history' also adds it to the attempt history as an error
				// row (reference append_error_msg).
				void NoticeLocked(const std::string& message, bool history)
				{
					m_status.message = message;
					m_status.messageId += 1;
					if (history)
						m_tally.AddError(m_status.phrase, message);
					Touch();
				}

				void Touch()
				{
					m_status.revision += 1;
					m_notify = true;
				}

				// Outside the lock: tells the listener once per batch of changes.
				void Notify()
				{
					ISessionListener* listener = nullptr;
					{
						std::lock_guard<std::mutex> lock(m_mutex);
						if (!m_notify)
							return;
						m_notify = false;
						listener = m_listener;
					}
					if (listener != nullptr)
						listener->OnSessionChanged();
				}

			private:
				SSessionDependencies m_deps;

				mutable std::mutex m_mutex;              // guards everything below but the models' use
				std::condition_variable m_cv;
				std::deque<TJob> m_jobs;
				std::shared_ptr<common::CCancelFlag> m_current;   // the running job's
				bool m_stopping = false;
				ISessionListener* m_listener = nullptr;
				bool m_notify = false;

				SSessionConfig m_config;
				SSessionStatus m_status;
				CSessionTally m_tally;
				SAttemptPtr m_lastTake;                  // the newest real take of the current phrase
				uint32_t m_phraseTakes = 0;
				uint64_t m_attemptCount = 0;
				uint64_t m_playToken = 0;
				TClock::time_point m_recordStart;
				bool m_translationFailed = false;

				// Set on the worker (Load), read under the lock by the commands; used on the worker.
				scoring::IPronunciationEnginePtr m_engine;
				tts::ISpeechSynthesizerPtr m_synthesizer;
				// The translation thread's own.
				translation::ITranslatorPtr m_translator;
				std::string m_translatorPath;

				std::atomic<bool> m_skipPlayback{ false };
				std::mt19937 m_random;
				std::unique_ptr<CJobThread> m_side;      // translations; created on the worker
				std::thread m_worker;
			};

			ITrainingSessionPtr CreateTrainingSession(const SSessionDependencies& dependencies, const SSessionConfig& config)
			{
				return std::make_shared<CTrainingSession>(dependencies, config);
			}
		}
	}
}
