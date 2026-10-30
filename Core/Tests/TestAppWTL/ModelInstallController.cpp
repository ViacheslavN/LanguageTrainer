#include "ModelInstallController.h"

#include "Core/Downloader/LocalModelStore.h"
#include "Core/Downloader/PythonModelConverter.h"

#include <functional>

namespace LanguageTrainer
{
	namespace testapp
	{
		using namespace core;

		namespace
		{
			const size_t KeptLogLines = 300;
		}

		// Store progress -> status (worker thread).
		class CModelInstallController::CProgress final : public common::IProgressListener
		{
		public:
			explicit CProgress(CModelInstallController& owner) : m_owner(owner) {}

			void OnProgress(const std::string& stage, uint64_t done, uint64_t total) override
			{
				if (total == 0)
				{
					// converter output, one line each
					m_owner.AddLog(stage);
					std::lock_guard<std::mutex> lock(m_owner.m_mutex);
					m_owner.m_status.stage = stage;
					m_owner.m_status.done = 0;
					m_owner.m_status.total = 0;
					m_owner.m_status.bytesPerSecond = 0.0;
					return;
				}

				bool newStage = false;
				{
					std::lock_guard<std::mutex> lock(m_owner.m_mutex);
					SStatus& status = m_owner.m_status;
					const auto now = std::chrono::steady_clock::now();
					newStage = stage != status.stage;
					if (stage != m_owner.m_rateStage || done < m_owner.m_rateBytes)
					{
						m_owner.m_rateStage = stage;
						m_owner.m_rateTime = now;
						m_owner.m_rateBytes = done;
						status.bytesPerSecond = 0.0;
					}
					else
					{
						// Smoothed over windows of a second or more.
						const double seconds = std::chrono::duration<double>(now - m_owner.m_rateTime).count();
						if (seconds >= 1.0)
						{
							const double rate = double(done - m_owner.m_rateBytes) / seconds;
							status.bytesPerSecond = status.bytesPerSecond > 0.0 ? 0.6 * status.bytesPerSecond + 0.4 * rate : rate;
							m_owner.m_rateTime = now;
							m_owner.m_rateBytes = done;
						}
					}
					status.stage = stage;
					status.done = done;
					status.total = total;
				}
				if (newStage)
					m_owner.AddLog(stage);
			}

		private:
			CModelInstallController& m_owner;
		};

		CModelInstallController::CModelInstallController(std::vector<models::SModelInfo> catalog, downloader::IHttpClientPtr http)
			: m_catalog(std::move(catalog))
			, m_http(std::move(http))
		{
		}

		CModelInstallController::~CModelInstallController()
		{
			m_cancel.Cancel();   // a running download stops within a moment; the .part stays
			JoinWorker();
		}

		void CModelInstallController::JoinWorker()
		{
			if (m_worker.joinable())
				m_worker.join();
		}

		void CModelInstallController::StartJob(std::function<void()> job)
		{
			JoinWorker();   // the previous job has finished (the state said so)
			m_worker = std::thread(std::move(job));
		}

		void CModelInstallController::AddLog(const std::string& line)
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_log.push_back(line);
			if (m_log.size() > KeptLogLines)
				m_log.pop_front();
			++m_status.logCount;
		}

		models::IModelStorePtr CModelInstallController::CreateStore(const SModelInstallConfig& config)
		{
			if (!m_http)
				m_http = downloader::CreateHttpClient();   // worker thread only

			downloader::SPythonConverterConfig python;
			python.python = config.python.empty() ? std::string("python") : config.python;
			python.script = config.script;

			downloader::SModelStoreConfig store;
			store.root = config.root;
			store.catalog = m_catalog;
			store.http = m_http;
			store.converters.push_back(std::make_shared<downloader::CPythonModelConverter>(python));
			if (!config.seed.empty())
				store.seedDirectories.push_back(config.seed);
			return downloader::CreateLocalModelStore(store);
		}

		void CModelInstallController::Check(models::IModelStore& store)
		{
			std::vector<SModelRow> rows;
			for (const models::SModelInfo& info : store.GetCatalog())
			{
				SModelRow row;
				row.id = info.id;
				row.name = info.displayName;
				row.size = info.TotalSize();
				row.path = store.GetPath(info.id);
				row.installed = store.IsInstalled(info.id);
				if (!row.installed)
				{
					row.route = store.GetInstallRoute(info.id, row.reason);
					row.size = 0;
					for (const models::SModelFile& file : row.route == models::EInstallRoute::Convert ? info.conversion.sourceFiles : info.files)
						row.size += file.size;
				}
				rows.push_back(row);
			}
			std::lock_guard<std::mutex> lock(m_mutex);
			m_status.models = rows;
			m_status.checked = true;
		}

		bool CModelInstallController::Refresh(const SModelInstallConfig& config)
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (m_status.state != EState::Idle)
					return false;
				m_status.state = EState::Checking;
			}
			StartJob([this, config]()
			{
				std::string error;
				try
				{
					models::IModelStorePtr store = CreateStore(config);
					Check(*store);
				}
				catch (const std::exception& exc)
				{
					error = exc.what();
				}
				std::lock_guard<std::mutex> lock(m_mutex);
				m_status.state = EState::Idle;
				if (!error.empty())
					m_status.error = error;
			});
			return true;
		}

		bool CModelInstallController::Install(const SModelInstallConfig& config, const std::vector<std::string>& ids)
		{
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				if (m_status.state != EState::Idle)
					return false;
				m_status.state = EState::Installing;
				m_status.lastResult = EResult::None;
				m_status.error.clear();
				m_status.stage.clear();
				m_status.done = m_status.total = 0;
				m_status.bytesPerSecond = 0.0;
				m_started = std::chrono::steady_clock::now();
				m_rateStage.clear();
			}
			m_cancel.Reset();

			StartJob([this, config, ids]()
			{
				EResult result = EResult::Failed;
				std::string error;
				try
				{
					models::IModelStorePtr store = CreateStore(config);
					std::vector<std::string> todo = ids;
					if (todo.empty())
					{
						for (const models::SModelInfo& info : store->GetCatalog())
						{
							if (!store->IsInstalled(info.id))
								todo.push_back(info.id);
						}
					}
					AddLog("Installing into " + store->GetRoot());
					CProgress progress(*this);
					result = store->Install(todo, &progress, &m_cancel) ? EResult::Succeeded : EResult::Cancelled;
					AddLog(result == EResult::Succeeded ? "Installed." : "Stopped. Downloaded data is kept; Install continues from there.");
					Check(*store);
				}
				catch (const std::exception& exc)
				{
					error = exc.what();
					AddLog("Error: " + error);
				}

				std::lock_guard<std::mutex> lock(m_mutex);
				m_status.state = EState::Idle;
				m_status.lastResult = result;
				m_status.error = error;
			});
			return true;
		}

		void CModelInstallController::Cancel()
		{
			m_cancel.Cancel();
		}

		CModelInstallController::SStatus CModelInstallController::GetStatus()
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			SStatus status = m_status;
			status.log.assign(m_log.begin(), m_log.end());
			if (m_status.state == EState::Installing)
				status.elapsedSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_started).count();
			return status;
		}
	}
}
