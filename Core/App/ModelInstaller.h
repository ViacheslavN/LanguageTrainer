#pragma once

#include "Core/Common/Cancel.h"
#include "Core/Models/ModelStore.h"

#include <chrono>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			// The model side of a "models" settings page, free of UI code: checks the catalogue
			// (installed? how would it be installed?) and installs models, both on a background
			// thread - checking may run Python once, installing downloads a gigabyte. The page
			// starts jobs and polls GetStatus() from a timer. Methods are called from one thread
			// (the UI's).
			class CModelInstaller final
			{
			public:
				enum class EState
				{
					Idle,
					Checking,       // Refresh(): asking the store about each model
					Installing
				};

				enum class EResult
				{
					None,
					Succeeded,
					Failed,         // SStatus::error
					Cancelled
				};

				struct SModelRow
				{
					std::string id;
					std::string name;
					std::string usage;                     // "asr", "tts", ...
					models::EModelRequirement requirement = models::EModelRequirement::Required;
					uint64_t size = 0;                     // download size of the route
					bool installed = false;
					models::EInstallRoute route = models::EInstallRoute::None;   // when not installed
					std::string reason;                    // why the route is None
					std::string path;                      // the model's folder
				};

				struct SStatus
				{
					EState state = EState::Idle;
					std::vector<SModelRow> models;         // after the last check
					bool checked = false;
					uint64_t checkCount = 0;               // increases with every finished check
					std::string root;                      // the models folder that was checked

					// Installing
					std::string stage;                     // "wav2vec2 phoneme recognizer: pytorch_model.bin"
					uint64_t done = 0;
					uint64_t total = 0;                    // 0 while converting (no byte count)
					double bytesPerSecond = 0.0;
					double elapsedSeconds = 0.0;

					// Converter output and other messages: the last lines; logCount counts all
					// lines ever added, so the UI appends only what is new.
					std::vector<std::string> log;
					uint64_t logCount = 0;

					EResult lastResult = EResult::None;    // of the last Install()
					std::string error;                     // of the last check or install
				};

				// 'store' gives the store to work on; it is asked at the start of every job, so
				// a store re-opened for new settings is picked up.
				explicit CModelInstaller(std::function<models::IModelStorePtr()> store);
				~CModelInstaller();   // stops a running installation (downloaded data is kept)

				CModelInstaller(const CModelInstaller&) = delete;
				CModelInstaller& operator=(const CModelInstaller&) = delete;

				// Re-reads what is installed and how the rest would be installed.
				// Returns false while a job runs.
				bool Refresh();

				// Installs 'ids' (empty: every model not installed yet), then checks again.
				// Returns false while a job runs.
				bool Install(const std::vector<std::string>& ids);

				// Stops an installation; downloaded data is kept and resumed next time.
				void Cancel();

				SStatus GetStatus();

			private:
				class CProgress;

				void Check(models::IModelStore& store);   // worker thread
				void AddLog(const std::string& line);     // any thread
				void StartJob(std::function<void()> job);
				void JoinWorker();

			private:
				std::function<models::IModelStorePtr()> m_store;
				std::thread m_worker;
				common::CCancelFlag m_cancel;

				std::mutex m_mutex;                        // guards everything below
				SStatus m_status;
				std::deque<std::string> m_log;
				std::chrono::steady_clock::time_point m_started;
				std::string m_rateStage;                   // for the speed estimate
				std::chrono::steady_clock::time_point m_rateTime;
				uint64_t m_rateBytes = 0;
			};
		}
	}
}
