#pragma once

#include "RetellingEvaluator.h"
#include "RetellingFeedback.h"

#include "Core/Audio/Player.h"
#include "Core/Audio/Recorder.h"
#include "Core/Common/Language.h"
#include "Core/Stt/SpeechToText.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace retelling
		{
			// How a retelling is judged.
			enum class ERetellingCheck
			{
				KeyWords,        // content coverage only: fast, needs no model
				LanguageModel    // content coverage, and a local language model's written feedback
			};

			struct SRetellingConfig
			{
				common::SLanguageProfilePtr language;   // required
				audio::SRecorderParams recorder;        // a retelling has pauses to think: a long silence timeout
				double minSeconds = 1.0;                // a shorter recording is not judged
				ERetellingCheck check = ERetellingCheck::KeyWords;
			};

			enum class ERetellingState
			{
				Idle,
				Recording,
				Transcribing    // the recording is turned into text and judged (stage, progress)
			};

			// One retelling that was judged.
			struct SRetellingAttempt
			{
				uint64_t id = 0;
				std::string sourceText;        // what was retold
				std::string transcript;        // what was heard
				double seconds = 0.0;          // the length of the recording
				SRetellingResult result;

				ERetellingCheck check = ERetellingCheck::KeyWords;   // how it was judged
				SRetellingFeedback feedback;   // the language model's; empty when it was not asked or failed
				std::string feedbackProblem;   // why there is no feedback though it was asked for
			};

			typedef std::shared_ptr<const SRetellingAttempt> SRetellingAttemptPtr;

			struct SRetellingStatus
			{
				ERetellingState state = ERetellingState::Idle;
				float inputLevel = 0.0f;           // microphone peak, 0..1, while Recording
				double recordingSeconds = 0.0;
				bool speechHeard = false;
				std::string stage;                 // while Transcribing: "Turning speech into text", "Writing feedback", ...
				double progress = 0.0;             // 0..1 of the stage; 0 when unknown
				double stageSeconds = 0.0;         // how long the stage has been running
				uint32_t step = 0;                 // while Transcribing: 1 the speech into text, 2 the feedback
				uint32_t steps = 0;                // 1, or 2 when the language model is asked too
				bool playingTake = false;

				std::string message;               // the last notice ("Nothing was heard") or error
				bool messageIsError = false;
				uint64_t messageId = 0;            // changes with each message

				SRetellingAttemptPtr attempt;      // the last judged retelling; null: none yet
				bool hasTake = false;              // a recording can be played back

				bool canRecord = false;
				bool canStop = false;              // the recording (it is judged), the judging, or the playback
				bool canPlayTake = false;
			};

			// Gives the shared speech-to-text engine, loading it first when needed (progress
			// then says how far). Throws CommonLib::CExcBase with a message for the user when
			// there is none (the model is not installed, the build has no engine).
			typedef std::function<stt::ISpeechToTextPtr(common::IProgressListener* progress)> TSpeechToTextProvider;

			// Gives the shared language model, loading it first when needed (seconds, gigabytes).
			// Throws CommonLib::CExcBase with a message for the user when there is none.
			typedef std::function<llm::ILanguageModelPtr()> TLanguageModelProvider;

			// The Retelling exercise. Commands return at once (false: not possible now) and run
			// in the background; poll GetStatus(). All methods may be called from any thread.
			// It sets itself as the recorder's listener: one user of a recorder at a time.
			class IRetellingSession
			{
			public:
				virtual ~IRetellingSession() = default;

				// The text being retold; a recording is judged against the text set when it ended.
				virtual void SetSourceText(const std::string& text) = 0;
				virtual std::string GetSourceText() const = 0;

				// How the next retelling is judged.
				virtual void SetCheck(ERetellingCheck check) = 0;
				virtual ERetellingCheck GetCheck() const = 0;

				virtual bool StartRecording() = 0;
				virtual bool Stop() = 0;
				virtual bool PlayTake() = 0;

				virtual SRetellingStatus GetStatus() = 0;
			};

			typedef std::shared_ptr<IRetellingSession> IRetellingSessionPtr;

			// 'languageModel' may be null: the LanguageModel check then says that there is none.
			// Throws CommonLib::CExcBase when something required is missing.
			IRetellingSessionPtr CreateRetellingSession(const audio::IRecorderPtr& recorder, const audio::IAudioPlayerPtr& player,
				const TSpeechToTextProvider& speechToText, const TLanguageModelProvider& languageModel, const SRetellingConfig& config);
		}
	}
}
