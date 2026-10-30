#include "RecognitionController.h"

#include "Core/Audio/WavFile.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>

namespace LanguageTrainer
{
	namespace testapp
	{
		using namespace core;

		CRecognitionController::CRecognitionController(asr::IPhonemeRecognizerFactoryPtr factory)
			: m_factory(std::move(factory))
		{
		}

		CRecognitionController::~CRecognitionController()
		{
			// A running load or recognition finishes first (seconds at most).
			JoinWorker();
		}

		void CRecognitionController::JoinWorker()
		{
			if (m_worker.joinable())
				m_worker.join();
		}

		void CRecognitionController::StartJob(std::function<void()> job)
		{
			JoinWorker();   // the previous job has finished (the state said so), reap its thread
			m_worker = std::thread(std::move(job));
		}

		bool CRecognitionController::LoadModel(const std::string& path)
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!m_factory || m_status.state == EState::Loading || m_status.state == EState::Recognizing)
					return false;
				m_status.state = EState::Loading;
				m_status.error.clear();
				m_status.modelName.clear();
				m_recognizer.reset();   // frees the old model before the new one is loaded
			}

			StartJob([this, path]()
			{
				const auto started = std::chrono::steady_clock::now();
				asr::IPhonemeRecognizerPtr recognizer;
				std::string error;
				try
				{
					asr::SRecognizerConfig config;
					config.modelPath = path;
					recognizer = m_factory->CreateRecognizer(config);
					recognizer->WarmUp();
				}
				catch (const std::exception& exc)
				{
					error = exc.what();
					recognizer.reset();
				}

				std::string recordings;
				if (recognizer)
				{
					std::error_code ec;
					std::filesystem::path folder = std::filesystem::u8path(path);
					if (!std::filesystem::is_directory(folder, ec))
						folder = folder.parent_path();
					recordings = (folder / "recordings").u8string();
				}

				std::lock_guard<std::mutex> lock(m_mutex);
				m_recognizer = recognizer;
				m_recordingsFolder = recordings;
				m_status.state = recognizer ? EState::Ready : EState::NoModel;
				m_status.error = error;
				m_status.modelName = recognizer ? recognizer->GetModelName() : std::string();
				m_status.loadSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
			});
			return true;
		}

		bool CRecognitionController::Recognize(audio::SUtterancePtr utterance, uint32_t phraseId, const std::string& phraseText)
		{
			asr::IPhonemeRecognizerPtr recognizer;
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (!utterance || m_status.state != EState::Ready || !m_recognizer)
					return false;
				m_status.state = EState::Recognizing;
				m_status.error.clear();
				recognizer = m_recognizer;
			}

			StartJob([this, recognizer, utterance, phraseId, phraseText]()
			{
				asr::SRecognitionResult result;
				std::string error;
				std::string saved;
				try
				{
					saved = SavePhrase(utterance, phraseText);
					result = recognizer->Recognize(utterance->samples.data(), utterance->samples.size());
				}
				catch (const std::exception& exc)
				{
					error = exc.what();
				}

				float sum = 0.0f;
				for (const asr::SRecognizedPhone& phone : result.phones)
					sum += phone.confidence;

				std::lock_guard<std::mutex> lock(m_mutex);
				m_status.state = EState::Ready;
				m_status.error = error;
				m_status.resultId += 1;
				m_status.phraseId = phraseId;
				m_status.heard = JoinPhones(result.phones);
				m_status.phones = result.phones;
				m_status.phoneCount = result.phones.size();
				m_status.meanConfidence = result.phones.empty() ? 0.0f : sum / float(result.phones.size());
				m_status.audioSeconds = result.durationSeconds;
				m_status.processingSeconds = result.processingSeconds;
				m_status.savedWav = saved;
			});
			return true;
		}

		std::string CRecognitionController::SavePhrase(const audio::SUtterancePtr& utterancePtr, const std::string& phraseText)
		{
			std::string folderUtf8;
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				folderUtf8 = m_recordingsFolder;
			}
			if (folderUtf8.empty() || !utterancePtr || utterancePtr->samples.empty())
				return std::string();
			const audio::SUtterance& utterance = *utterancePtr;
			const std::filesystem::path folder = std::filesystem::u8path(folderUtf8);

			std::string path;
			if (utterancePtr == m_savedUtterance && std::filesystem::u8path(m_savedPath).parent_path() == folder)
				path = m_savedPath;   // the same take recognized again: keep the one WAV
			else
			{
				std::error_code ec;
				std::filesystem::create_directories(folder, ec);

				// phrase-20261023-214501-3.wav (local time, plus a counter for the same second)
				const std::time_t now = std::time(nullptr);
				std::tm local = {};
#ifdef _WIN32
				localtime_s(&local, &now);
#else
				localtime_r(&now, &local);
#endif
				char stamp[32] = {};
				std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
				const std::string name = std::string("phrase-") + stamp + "-" + std::to_string(++m_savedCount) + ".wav";

				path = (folder / name).u8string();
				audio::WriteWavFile(path, utterance.samples.data(), utterance.samples.size(), utterance.format);
				m_savedUtterance = utterancePtr;
				m_savedPath = path;
			}
			if (!phraseText.empty())   // (re)written: the phrase may have been corrected since
			{
				std::filesystem::path textPath = std::filesystem::u8path(path);
				textPath.replace_extension(".txt");
				std::ofstream text(textPath, std::ios::binary);
				text << phraseText << "\n";
			}
			return path;
		}

		asr::IPhonemeRecognizerPtr CRecognitionController::GetRecognizer()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_recognizer;
		}

		CRecognitionController::SStatus CRecognitionController::GetStatus()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			return m_status;
		}

		std::string CRecognitionController::JoinPhones(const asr::TRecognizedPhones& phones)
		{
			std::string text;
			for (const asr::SRecognizedPhone& phone : phones)
			{
				if (!text.empty())
					text += ' ';
				text += phone.ipa;
			}
			return text;
		}
	}
}
