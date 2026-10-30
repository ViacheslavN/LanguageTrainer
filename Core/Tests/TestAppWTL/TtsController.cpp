#include "TtsController.h"

#include "Core/Common/Language.h"
#include "Core/Scoring/PronunciationEngine.h"

#include <chrono>

namespace LanguageTrainer
{
	namespace testapp
	{
		using namespace core;

		namespace
		{
			common::SLanguageProfile English(bool british)
			{
				common::SLanguageProfile language;
				language.id = british ? "en-british" : "en-american";
				language.languageCode = "en";
				language.espeakVoice = british ? "en-gb" : "en-us";
				language.ttsBackend = "kokoro";
				language.ttsVoice = british ? "bf_emma" : "af_heart";
				return language;
			}
		}

		CTtsController::CTtsController(TFactoryMaker makeFactory)
			: m_makeFactory(std::move(makeFactory))
		{
		}

		CTtsController::~CTtsController()
		{
			JoinWorker();
		}

		void CTtsController::JoinWorker()
		{
			if (m_worker.joinable())
				m_worker.join();
		}

		void CTtsController::StartJob(std::function<void()> job)
		{
			JoinWorker();   // the previous job has finished (state was not busy)
			m_worker = std::thread(std::move(job));
		}

		void CTtsController::SetModelFolder(const std::string& modelDir)
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_modelFolder = modelDir;
		}

		std::string CTtsController::GetModelFolder()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_modelFolder;
		}

		bool CTtsController::Load(const std::string& modelDir)
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_makeFactory || m_status.state == EState::Loading || m_status.state == EState::Speaking)
					return false;
				m_status.state = EState::Loading;
				m_status.error.clear();
			}
			StartJob([this, modelDir]()
			{
				const auto started = std::chrono::steady_clock::now();
				tts::ISpeechSynthesizerPtr american;
				tts::ISpeechSynthesizerPtr british;
				std::string error;
				try
				{
					// one factory: the British synthesizer reuses the loaded model
					const tts::ISpeechSynthesizerFactoryPtr factory = m_makeFactory(modelDir);
					american = factory->CreateSynthesizer(English(false), nullptr);
					try
					{
						british = factory->CreateSynthesizer(English(true), nullptr);
					}
					catch (const std::exception& exc)
					{
						error = std::string("British English: ") + exc.what();
					}
				}
				catch (const std::exception& exc)
				{
					error = exc.what();
				}
				std::lock_guard<std::mutex> lock(m_mutex);
				m_american = american;
				m_british = british;
				m_status.state = american ? EState::Ready : EState::NoModel;
				m_status.error = error;
				m_status.loadSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
				m_status.voices.clear();
				if (american)
				{
					m_status.backend = american->GetBackendName();
					m_status.voices = american->GetVoices();
				}
				if (british)
				{
					for (const tts::SVoice& voice : british->GetVoices())
						m_status.voices.push_back(voice);
				}
			});
			return true;
		}

		bool CTtsController::Speak(const std::string& text, const std::string& voice, asr::IPhonemeRecognizerPtr recognizer)
		{
			tts::ISpeechSynthesizerPtr synthesizer;
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				synthesizer = IsBritishVoice(voice) ? m_british : m_american;
				if (m_status.state != EState::Ready || !synthesizer)
					return false;
				m_status.state = EState::Speaking;
				m_status.error.clear();
			}
			StartJob([this, synthesizer, text, voice, recognizer]()
			{
				audio::SAudioClipPtr clip;
				std::string error;
				const auto started = std::chrono::steady_clock::now();
				try
				{
					tts::SSynthesisOptions options;
					options.voiceId = voice;
					clip = synthesizer->Synthesize(text, options, nullptr);
				}
				catch (const std::exception& exc)
				{
					error = exc.what();
				}
				const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
				{
					// publish the clip first so the dialog can play it while the take is recognized
					std::lock_guard<std::mutex> lock(m_mutex);
					m_status.clipId += 1;
					m_status.text = text;
					m_status.voice = voice;
					m_status.clip = clip;
					m_status.synthesisSeconds = seconds;
					m_status.ceilingReady = false;
					m_status.ceilingPhones.clear();
					m_status.error = error;
					if (!clip)
						m_status.state = EState::Ready;
				}
				if (!clip)
					return;

				asr::TRecognizedPhones phones;
				bool ready = false;
				if (recognizer && !clip->samples.empty())
				{
					try
					{
						const std::vector<float> wav = scoring::PrepareWaveform(clip->samples, clip->format);
						phones = recognizer->Recognize(wav.data(), wav.size()).phones;
						ready = true;
					}
					catch (const std::exception& exc)
					{
						error = std::string("recognizing the TTS take: ") + exc.what();
					}
				}
				std::lock_guard<std::mutex> lock(m_mutex);
				m_status.ceilingReady = ready;
				m_status.ceilingPhones = phones;
				m_status.error = error;
				m_status.state = EState::Ready;
			});
			return true;
		}

		tts::ISpeechSynthesizerPtr CTtsController::GetSynthesizer(bool british)
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (m_status.state != EState::Ready)
				return nullptr;   // a job may be using it
			return british ? m_british : m_american;
		}

		CTtsController::SStatus CTtsController::GetStatus()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_status;
		}
	}
}
