#pragma once

#include "Core/Downloader/HttpClient.h"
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
	namespace testapp
	{
		// Where models go and how they are built; the dialog edits it (SModelSettings).
		struct SModelInstallConfig
		{
			std::string root;      // models folder, UTF-8
			std::string python;    // Python for converting ("python" = from PATH)
			std::string script;    // tools/export_wav2vec2.py
			std::string seed;      // optional folder with original files (a Hugging Face snapshot)
		};

		// The model part of the Models dialog, free of UI code like CAudioTestController:
		// checks the catalogue (installed? how would it be installed?) and installs models,
		// both on a background thread, because checking runs Python once and installing
		// downloads a gigabyte. The dialog starts jobs and polls GetStatus() from a timer.
		// Methods are called from the UI thread.
		class CModelInstallController final
		{
		public:
			enum class EState
			{
				Idle,
				Checking,       // Refresh(): building the store, asking each model for its route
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
				uint64_t size = 0;                     // download size of the route
				bool installed = false;
				core::models::EInstallRoute route = core::models::EInstallRoute::None;
				std::string reason;                    // why route is None
				std::string path;                      // the model's folder
			};

			struct SStatus
			{
				EState state = EState::Idle;
				std::vector<SModelRow> models;         // after the last check
				bool checked = false;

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
				std::string error;
			};

			// catalog: usually downloader::GetDefaultCatalog(); http: nullptr = the platform client.
			CModelInstallController(std::vector<core::models::SModelInfo> catalog, core::downloader::IHttpClientPtr http = nullptr);
			~CModelInstallController();

			CModelInstallController(const CModelInstallController&) = delete;
			CModelInstallController& operator=(const CModelInstallController&) = delete;

			// Re-reads what is installed and how the rest would be installed with 'config'.
			// Returns false while a job runs.
			bool Refresh(const SModelInstallConfig& config);

			// Installs 'ids' (empty: every model not installed yet). Re-checks afterwards.
			// Returns false while a job runs.
			bool Install(const SModelInstallConfig& config, const std::vector<std::string>& ids);

			// Stops an installation; downloaded data is kept and resumed next time.
			void Cancel();

			SStatus GetStatus();

		private:
			class CProgress;

			core::models::IModelStorePtr CreateStore(const SModelInstallConfig& config);
			void Check(core::models::IModelStore& store);   // worker thread
			void AddLog(const std::string& line);           // any thread
			void StartJob(std::function<void()> job);
			void JoinWorker();

		private:
			std::vector<core::models::SModelInfo> m_catalog;
			core::downloader::IHttpClientPtr m_http;
			std::thread m_worker;
			core::common::CCancelFlag m_cancel;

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
