#include "ModelInstaller.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			namespace
			{
				const size_t KeptLogLines = 300;
			}

			// Store progress -> status (worker thread).
			class CModelInstaller::CProgress final : public common::IProgressListener
			{
			public:
				explicit CProgress(CModelInstaller& owner) : m_owner(owner) {}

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
				CModelInstaller& m_owner;
			};

			CModelInstaller::CModelInstaller(std::function<models::IModelStorePtr()> store)
				: m_store(std::move(store))
			{
				if (!m_store)
					throw CommonLib::CExcBase("ModelInstaller: no model store");
			}

			CModelInstaller::~CModelInstaller()
			{
				m_cancel.Cancel();   // a running download stops within a moment; the partial file stays
				JoinWorker();
			}

			void CModelInstaller::JoinWorker()
			{
				if (m_worker.joinable())
					m_worker.join();
			}

			void CModelInstaller::StartJob(std::function<void()> job)
			{
				JoinWorker();   // the previous job has finished (the state said so)
				m_worker = std::thread(std::move(job));
			}

			void CModelInstaller::AddLog(const std::string& line)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_log.push_back(line);
				if (m_log.size() > KeptLogLines)
					m_log.pop_front();
				++m_status.logCount;
			}

			void CModelInstaller::Check(models::IModelStore& store)
			{
				std::vector<SModelRow> rows;
				for (const models::SModelInfo& info : store.GetCatalog())
				{
					SModelRow row;
					row.id = info.id;
					row.name = info.displayName;
					row.usage = info.usage;
					row.requirement = info.requirement;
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
				m_status.root = store.GetRoot();
				m_status.checked = true;
				m_status.checkCount += 1;
			}

			bool CModelInstaller::Refresh()
			{
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					if (m_status.state != EState::Idle)
						return false;
					m_status.state = EState::Checking;
				}
				StartJob([this]()
				{
					std::string error;
					try
					{
						const models::IModelStorePtr store = m_store();
						if (!store)
							throw CommonLib::CExcBase("there is no model store");
						Check(*store);
					}
					catch (const std::exception& exc)
					{
						error = exc.what();
					}
					std::lock_guard<std::mutex> lock(m_mutex);
					m_status.state = EState::Idle;
					m_status.error = error;
				});
				return true;
			}

			bool CModelInstaller::Install(const std::vector<std::string>& ids)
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

				StartJob([this, ids]()
				{
					EResult result = EResult::Failed;
					std::string error;
					models::IModelStorePtr store;
					try
					{
						store = m_store();
						if (!store)
							throw CommonLib::CExcBase("there is no model store");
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
						AddLog(result == EResult::Succeeded ? "Installed." : "Stopped. Downloaded data is kept; installing continues from there.");
					}
					catch (const std::exception& exc)
					{
						error = exc.what();
						AddLog("Error: " + error);
					}
					// what is installed now, also after a failure (some models may have made it)
					try
					{
						if (store)
							Check(*store);
					}
					catch (const std::exception&)
					{
					}

					std::lock_guard<std::mutex> lock(m_mutex);
					m_status.state = EState::Idle;
					m_status.lastResult = result;
					m_status.error = error;
				});
				return true;
			}

			void CModelInstaller::Cancel()
			{
				m_cancel.Cancel();
			}

			CModelInstaller::SStatus CModelInstaller::GetStatus()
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
}
