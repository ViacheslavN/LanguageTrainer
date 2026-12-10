#pragma once

#include "SessionTally.h"

#include "Core/Audio/Player.h"
#include "Core/Audio/Recorder.h"
#include "Core/Common/Language.h"
#include "Core/Llm/PhraseSource.h"
#include "Core/Prosody/ProsodyAnalyzer.h"
#include "Core/Scoring/PronunciationEngine.h"
#include "Core/Translation/Translator.h"
#include "Core/Tts/SpeechSynthesizer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace session
		{
			// The practice loop (reference app.py): a phrase is prepared (from the practice text,
			// then spoken by TTS), the user repeats it as often as they like - record, hear the
			// take, get the score - and asks for the next one.
			//
			//   Loading -> Idle --NextPhrase--> Preparing -> Playing(prompt) -> Ready
			//   Ready --StartAttempt--> Recording -> [Playing(take)] -> Analyzing -> Ready
			//
			// Ready with lastAttempt set is "showing the result". Errors of one step (a take too
			// short, a failed synthesis) return to Ready/Idle with SSessionStatus::message; only a
			// failed model load ends in Error (Reload() retries).
			enum class ESessionState
			{
				Loading,      // models are loading (progressStage, progress)
				Idle,         // no phrase yet
				Preparing,    // the next phrase: generating its text, then synthesizing it
				Ready,        // a phrase is there; nothing runs
				Playing,      // see SSessionStatus::playback
				Recording,
				Analyzing,
				Error         // the models could not be loaded (error); Reload()
			};

			const char* ToString(ESessionState state);

			enum class EPlayback
			{
				None,
				Prompt,       // the phrase (PlayPrompt, also right after Preparing)
				Word,         // one word (SpeakWord)
				Take,         // a recorded take (PlayTake, or before the analysis)
				SelfTest      // the prompt, then analysed as if the user said it
			};

			enum class EPrepareStage
			{
				None,
				Phrase,       // asking the phrase source (the LLM, or the next sentence)
				Speech        // synthesizing the prompt
			};

			// Everything a UI draws, in one snapshot. Poll it (e.g. every 30-50 ms) or call it
			// from ISessionListener::OnSessionChanged.
			struct SSessionStatus
			{
				ESessionState state = ESessionState::Loading;
				EPlayback playback = EPlayback::None;
				EPrepareStage prepare = EPrepareStage::None;
				bool analyzeAfterPlayback = false;  // Playing(Take/SelfTest) leads to Analyzing

				// The current phrase.
				uint64_t phraseId = 0;              // increases with each new phrase
				std::string phrase;
				std::string translation;            // empty until it arrives (or without translation)
				std::string voice;                  // the prompt's voice
				audio::SAudioClipPtr prompt;        // the TTS take (null without TTS)

				SAttemptPtr lastAttempt;            // the newest take or self-test
				bool lastIsSelfTest = false;
				SSessionStats stats;
				uint64_t historyRevision = 0;       // GetHistory() changed when this did

				audio::SAudioLevel inputLevel;      // while recording
				double recordingSeconds = 0.0;
				bool speechHeard = false;           // the recorder detected speech in this take
				double playbackPosition = 0.0;      // seconds, while playing
				double playbackDuration = 0.0;

				std::string progressStage;          // while Loading
				double progress = 0.0;              // 0..1 of the stage
				std::string message;                // the last notice ("Audio is too short ...")
				uint64_t messageId = 0;             // increases with each notice
				std::string error;                  // state Error

				// What the UI may enable now.
				bool canNextPhrase = false;
				bool canRecord = false;
				bool canStop = false;               // StopAttempt (recording) / StopPlayback
				bool canPlayPrompt = false;
				bool canPlayTake = false;
				bool canSelfTest = false;
				bool scoring = true;                // false: the none engine (no marks)

				uint64_t revision = 0;              // changes whenever anything above changes
			};

			struct SSessionConfig
			{
				common::SLanguageProfilePtr language;
				scoring::EEngineType engine = scoring::EEngineType::Phoneme;

				// The phrase source's request.
				std::string sourceText;
				uint32_t level = 3;
				llm::EPhraseLength phraseLength = llm::EPhraseLength::Full;

				// The prompt (reference config voice / random_voice / reference_speed).
				std::string voice;                  // empty: language->ttsVoice
				bool randomVoice = false;           // a different voice of the accent per phrase
				bool autoPlayPrompt = true;         // speak each new phrase
				double promptSpeed = 1.0;           // playback speed 0.7..1.4 (by sample rate, as the reference)
				double slowDelta = 0.1;             // the slow replay: promptSpeed - slowDelta,
				double slowMinimum = 0.5;           // but not below this

				// Takes (reference max_record_seconds, silence_*, playback_own_recording).
				audio::SRecorderParams recorder;
				bool playBackTake = true;           // play the take back before analysing it
				double minTakeSeconds = 0.2;        // shorter takes are rejected

				std::string translationTarget;      // FLORES-200 code; empty: no translation
				std::string translationModelPath;
				bool analyzeProsody = false;        // needs SSessionDependencies::prosodyAnalyzer

				size_t historyLimit = 10;
			};

			// Called on a session thread (never the UI's) after the status changed; a UI posts
			// a message to its own thread and calls GetStatus() there. Must not block.
			class ISessionListener
			{
			public:
				virtual ~ISessionListener() = default;
				virtual void OnSessionChanged() = 0;
			};

			// The session the frontends drive. Commands return at once (false: not possible in
			// the current state, nothing happens) and run on the session's worker thread.
			// All methods may be called from any thread; the session owns the recorder and the
			// player while it lives.
			class ITrainingSession
			{
			public:
				virtual ~ITrainingSession() = default;

				virtual void SetListener(ISessionListener* listener) = 0;

				// A new language or engine reloads the models (false while a phrase is being
				// prepared, recorded or analysed). Other changes apply from the next step; a new
				// voice re-synthesizes the current phrase when the session is Ready.
				virtual bool Configure(const SSessionConfig& config) = 0;
				virtual SSessionConfig GetConfig() const = 0;
				virtual bool Reload() = 0;                         // after Error

				virtual bool NextPhrase() = 0;                     // from the phrase source
				virtual bool SetPhrase(const std::string& phrase) = 0;   // the user typed one

				virtual bool PlayPrompt(bool slow = false) = 0;
				virtual bool SpeakWord(const std::string& word, bool slow) = 0;   // a word of the phrase, an example word
				virtual bool PlayTake(const SAttemptPtr& attempt = nullptr) = 0;  // null: the last take
				// A stretch of a take, in seconds from its start (a word as it was said:
				// scoring::SWordScore::startSeconds / endSeconds). Shown as playback Take.
				virtual bool PlayTakePart(const SAttemptPtr& attempt, double startSeconds, double endSeconds) = 0;
				virtual bool StopPlayback() = 0;                   // a take played before analysis is still analysed

				virtual bool StartAttempt() = 0;
				virtual bool StopAttempt() = 0;                    // stop recording now and analyse
				virtual bool TestWithReference() = 0;              // play the prompt and score it (near 100)

				virtual bool Cancel() = 0;                         // abandon the running step

				virtual SSessionStatus GetStatus() const = 0;
				virtual std::vector<SHistoryEntry> GetHistory() const = 0;
			};

			typedef std::shared_ptr<ITrainingSession> ITrainingSessionPtr;

			// The modules a session is assembled from; a frontend or a test passes fakes.
			struct SSessionDependencies
			{
				audio::IRecorderPtr recorder;                            // required
				audio::IAudioPlayerPtr player;                           // required
				llm::IPhraseSourcePtr phraseSource;                      // required
				scoring::IPronunciationEngineFactoryPtr engineFactory;   // required

				tts::ISpeechSynthesizerFactoryPtr synthesizerFactory;    // optional: no prompts, global anchor
				translation::ITranslatorFactoryPtr translatorFactory;    // optional
				prosody::IProsodyAnalyzerPtr prosodyAnalyzer;            // optional
			};

			// Starts in Loading and loads the models for 'config' on its worker thread.
			// Throws CommonLib::CExcBase when a required dependency or the language is missing.
			ITrainingSessionPtr CreateTrainingSession(const SSessionDependencies& dependencies, const SSessionConfig& config);
		}
	}
}
