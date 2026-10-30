#pragma once

#include "Core/Asr/PhonemeRecognizer.h"
#include "Core/Tts/SpeechSynthesizer.h"

#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace LanguageTrainer
{
	namespace testapp
	{
		// Text-to-speech for the settings dialog, free of UI code like CRecognitionController:
		// loads Kokoro for American and British English (one model, two text front ends) and
		// synthesizes the phrase on a background thread in the voice's accent; then
		// recognizes the TTS take once with the shared recognizer - its phones are the "ceiling"
		// anchor of the score (a read as good as the TTS voice scores 100). The dialog plays the
		// clip and polls GetStatus() from its timer. Methods are called from the UI thread.
		class CTtsController final
		{
		public:
			enum class EState
			{
				NoModel,        // nothing loaded (or the last load failed, see SStatus::error)
				Loading,
				Ready,
				Speaking        // synthesizing, then recognizing the take
			};

			struct SStatus
			{
				EState state = EState::NoModel;
				std::string backend;            // "Kokoro-82M v1.0 (ONNX)"
				std::string error;
				double loadSeconds = 0.0;
				std::vector<core::tts::SVoice> voices;   // American, then British

				// The last synthesis (clipId increases with each one).
				uint32_t clipId = 0;
				std::string text;               // what was said (UTF-8)
				std::string voice;
				core::audio::SAudioClipPtr clip;
				double synthesisSeconds = 0.0;
				bool ceilingReady = false;      // ceilingPhones below are for this clip
				core::asr::TRecognizedPhones ceilingPhones;
			};

			// Makes the synthesizer factory for a model folder; empty when the build has no
			// ONNX Runtime.
			typedef std::function<core::tts::ISpeechSynthesizerFactoryPtr(const std::string& modelDir)> TFactoryMaker;

			explicit CTtsController(TFactoryMaker makeFactory);
			~CTtsController();

			CTtsController(const CTtsController&) = delete;
			CTtsController& operator=(const CTtsController&) = delete;

			// The Kokoro folder (onnx\model.onnx, voices\*.bin) the dialog loads from: the
			// installed "kokoro-en" model, else models\kokoro of tools\download_kokoro.bat.
			void SetModelFolder(const std::string& modelDir);
			std::string GetModelFolder();

			// Loads 'modelDir' (also when another model is loaded). Returns false while a job runs.
			bool Load(const std::string& modelDir);

			// Synthesizes 'text', then recognizes the take with 'recognizer' (may be null: no
			// ceiling anchor). Returns false without a model or while busy.
			bool Speak(const std::string& text, const std::string& voice, core::asr::IPhonemeRecognizerPtr recognizer);

			// Kokoro's British voices are bf_* and bm_* (misaki's gb dictionaries, espeak en-gb).
			static bool IsBritishVoice(const std::string& voice) { return !voice.empty() && voice[0] == 'b'; }

			// The loaded synthesizer of an accent (null until loaded), for the Practice window to
			// share instead of loading Kokoro again.
			core::tts::ISpeechSynthesizerPtr GetSynthesizer(bool british);

			SStatus GetStatus();
			bool IsAvailable() const { return static_cast<bool>(m_makeFactory); }

		private:
			void StartJob(std::function<void()> job);
			void JoinWorker();

		private:
			TFactoryMaker m_makeFactory;
			std::thread m_worker;

			std::mutex m_mutex;                     // guards everything below
			SStatus m_status;
			core::tts::ISpeechSynthesizerPtr m_american;
			core::tts::ISpeechSynthesizerPtr m_british;    // null when it failed to load
			std::string m_modelFolder;
		};
	}
}
