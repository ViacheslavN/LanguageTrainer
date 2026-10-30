#pragma once

#include "Core/Asr/PhonemeRecognizer.h"
#include "Core/Audio/Recorder.h"

#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace LanguageTrainer
{
	namespace testapp
	{
		// The speech-recognition part of the settings dialog, free of UI code like
		// CAudioTestController: loads the wav2vec2 model and recognizes recorded phrases,
		// both on a background thread (a load takes seconds, a phrase about a second on
		// the CPU). The dialog starts jobs and polls GetStatus() from its timer.
		// Methods are called from the UI thread.
		class CRecognitionController final
		{
		public:
			enum class EState
			{
				NoModel,        // nothing loaded (or the last load failed, see SStatus::error)
				Loading,
				Ready,
				Recognizing
			};

			struct SStatus
			{
				EState state = EState::NoModel;
				std::string modelName;          // of the loaded model
				std::string error;              // last load or recognition error
				double loadSeconds = 0.0;       // load + warm-up

				// The last recognition (resultId increases with each one).
				uint32_t resultId = 0;
				uint32_t phraseId = 0;          // which phrase it was (CAudioTestController::SPhraseResult::id)
				std::string heard;              // IPA phones separated by spaces
				core::asr::TRecognizedPhones phones;   // the same with confidences, for scoring
				size_t phoneCount = 0;
				float meanConfidence = 0.0f;
				double audioSeconds = 0.0;
				double processingSeconds = 0.0;
				std::string savedWav;           // where the phrase was saved (16 kHz float WAV), or empty
			};

			explicit CRecognitionController(core::asr::IPhonemeRecognizerFactoryPtr factory);
			~CRecognitionController();

			CRecognitionController(const CRecognitionController&) = delete;
			CRecognitionController& operator=(const CRecognitionController&) = delete;

			// The export folder of tools/export_wav2vec2.py. Returns false while a job runs.
			bool LoadModel(const std::string& path);

			// Recognizes a 16 kHz utterance. Returns false without a model or while busy.
			// The utterance is also saved to <model folder>/recordings/phrase-<time>.wav, with
			// the phrase text (UTF-8) in phrase-<time>.txt beside it: input for
			// 'export_wav2vec2.py --golden-only --wav ...' and Tests/PipelineCheck.
			bool Recognize(core::audio::SUtterancePtr utterance, uint32_t phraseId, const std::string& phraseText);

			SStatus GetStatus();

			// The loaded recognizer (nullptr without one), for others to share: it serializes
			// its runs itself (TtsController recognizes the TTS take with it).
			core::asr::IPhonemeRecognizerPtr GetRecognizer();

			// False when the build has no recognizer (no ONNX Runtime).
			bool IsAvailable() const { return m_factory != nullptr; }

			// The phones' IPA joined with spaces, for display.
			static std::string JoinPhones(const core::asr::TRecognizedPhones& phones);

		private:
			void StartJob(std::function<void()> job);
			// Saves each utterance once: recognizing the same take again ("Recognize last phrase")
			// only rewrites its .txt. Worker thread.
			std::string SavePhrase(const core::audio::SUtterancePtr& utterance, const std::string& phraseText);
			void JoinWorker();

		private:
			core::asr::IPhonemeRecognizerFactoryPtr m_factory;
			std::thread m_worker;

			std::mutex m_mutex;                     // guards everything below
			SStatus m_status;
			core::asr::IPhonemeRecognizerPtr m_recognizer;
			std::string m_recordingsFolder;         // UTF-8, of the loaded model
			uint32_t m_savedCount = 0;              // worker thread only
			core::audio::SUtterancePtr m_savedUtterance;   // the last take saved, and where (worker thread only)
			std::string m_savedPath;
		};
	}
}
