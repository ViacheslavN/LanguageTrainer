#include "FileDownloader.h"
#include "Sha256.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				namespace fs = std::filesystem;

				uint64_t FileSize(const fs::path& path)
				{
					std::error_code ec;
					const uintmax_t size = fs::file_size(path, ec);
					return ec ? 0 : uint64_t(size);
				}

				bool Exists(const fs::path& path)
				{
					std::error_code ec;
					return fs::is_regular_file(path, ec);
				}

				// Total size from "Content-Range: bytes 100-999/1000" (0 if absent or "*")
				uint64_t TotalFromContentRange(const std::string& value)
				{
					const size_t slash = value.rfind('/');
					if (slash == std::string::npos || value.compare(slash + 1, std::string::npos, "*") == 0)
						return 0;
					try
					{
						return std::stoull(value.substr(slash + 1));
					}
					catch (const std::exception&)
					{
						return 0;
					}
				}

				// Writes the body into the .part file: appends after a 206, starts over after a
				// 200 (the server ignored the range). Opens nothing for other statuses.
				class CPartFileSink final : public IHttpBodySink
				{
				public:
					CPartFileSink(const fs::path& path, uint64_t have, uint64_t expectedTotal, const TDownloadProgress& progress)
						: m_path(path), m_have(have), m_total(expectedTotal), m_progress(progress)
					{
					}

					bool OnResponse(const SHttpResponse& response) override
					{
						m_status = response.status;
						if (!response.IsSuccess())
							return true;   // nothing to write; the caller looks at the status

						const bool partial = response.status == 206;
						if (m_total == 0)
						{
							const uint64_t fromRange = TotalFromContentRange(response.Header("content-range"));
							if (fromRange > 0)
								m_total = fromRange;
							else if (response.hasContentLength)
								m_total = (partial ? m_have : 0) + response.contentLength;
						}
						m_done = partial ? m_have : 0;
						m_stream.open(m_path, std::ios::binary | (partial ? std::ios::app : std::ios::trunc));
						if (!m_stream)
						{
							m_writeFailed = true;
							return false;
						}
						Report(true);
						return true;
					}

					bool OnBody(const void* data, size_t size) override
					{
						if (!m_stream.is_open())
							return true;
						m_stream.write(static_cast<const char*>(data), std::streamsize(size));
						if (!m_stream)
						{
							m_writeFailed = true;   // disk full, file locked...
							return false;
						}
						m_done += size;
						Report(false);
						return true;
					}

					void Close()
					{
						if (m_stream.is_open())
						{
							m_stream.flush();
							if (!m_stream)
								m_writeFailed = true;
							m_stream.close();
						}
					}

					int Status() const { return m_status; }
					bool WriteFailed() const { return m_writeFailed; }
					uint64_t Total() const { return m_total; }

				private:
					void Report(bool force)
					{
						const auto now = std::chrono::steady_clock::now();
						if (m_progress && (force || now - m_lastReport >= std::chrono::milliseconds(100)))
						{
							m_lastReport = now;
							m_progress(m_done, m_total);
						}
					}

				private:
					fs::path m_path;
					uint64_t m_have;
					uint64_t m_total;
					const TDownloadProgress& m_progress;
					std::ofstream m_stream;
					uint64_t m_done = 0;
					int m_status = 0;
					bool m_writeFailed = false;
					std::chrono::steady_clock::time_point m_lastReport;
				};
			}

			CFileDownloader::CFileDownloader(IHttpClientPtr http, uint32_t attempts)
				: m_http(std::move(http))
				, m_attempts((std::max)(attempts, 1u))
			{
				if (!m_http)
					throw CommonLib::CExcBase("FileDownloader: no HTTP client");
			}

			bool CFileDownloader::Download(const SDownloadItem& item, const TDownloadProgress& progress, const common::ICancelToken* cancel)
			{
				const fs::path target = fs::u8path(item.path);
				fs::path part = target;
				part += ".part";

				std::error_code ec;
				if (target.has_parent_path())
					fs::create_directories(target.parent_path(), ec);

				// Already complete?
				if (Exists(target) && (item.size == 0 || FileSize(target) == item.size)
					&& (item.sha256.empty() || CSha256::OfFile(item.path) == item.sha256))
				{
					if (progress)
						progress(FileSize(target), FileSize(target));
					return true;
				}

				uint64_t total = item.size;
				if (total > 0 && FileSize(part) > total)
					fs::remove(part, ec);   // longer than the file can be: start over

				std::string lastError;
				bool complete = false;
				for (uint32_t attempt = 1; attempt <= m_attempts && !complete; ++attempt)
				{
					if (attempt > 1)
					{
						// 1 s, 2 s, 4 s, ... while watching the cancel token
						const uint32_t delay = m_retryDelayMs << (std::min)(attempt - 2, 5u);
						for (uint32_t waited = 0; waited < delay; waited += 50)
						{
							if (common::IsCancelled(cancel))
								return false;
							std::this_thread::sleep_for(std::chrono::milliseconds((std::min)(50u, delay - waited)));
						}
					}

					const uint64_t have = Exists(part) ? FileSize(part) : 0;
					if (total > 0 && have == total)
					{
						complete = true;   // an earlier run got everything; verified below
						break;
					}

					CPartFileSink sink(part, have, total, progress);
					SHttpResponse response;
					try
					{
						response = m_http->Get(item.url, have, &sink, cancel);
					}
					catch (const std::exception& exc)
					{
						// network failure: keep what arrived and retry
						sink.Close();
						lastError = exc.what();
						continue;
					}
					sink.Close();

					if (response.cancelled)
						return false;
					if (sink.WriteFailed())
						throw CommonLib::CExcBase("Download: cannot write '{0}' (disk full?)", part.u8string());

					if (response.status == 416)
					{
						// Our resume position does not fit the server's file: start over once.
						fs::remove(part, ec);
						lastError = "the server rejected the resume position (HTTP 416)";
						continue;
					}
					if (!response.IsSuccess())
					{
						const std::string message = "HTTP " + std::to_string(response.status) + " for " + item.url;
						if (response.status >= 500 || response.status == 429 || response.status == 408)
						{
							lastError = message;   // server trouble: retry
							continue;
						}
						throw CommonLib::CExcBase("Download failed: {0}", message);
					}

					if (total == 0)
						total = sink.Total();
					const uint64_t now = FileSize(part);
					if (total > 0 && now < total)
					{
						lastError = "the connection closed early (" + std::to_string(now) + " of " + std::to_string(total) + " bytes)";
						continue;   // resume from here
					}
					complete = true;
				}

				const uint64_t size = FileSize(part);
				if (!complete || !Exists(part))
					throw CommonLib::CExcBase("Download of '{0}' failed after {1} attempts: {2}", item.url, m_attempts,
						lastError.empty() ? std::string("no data") : lastError);
				if (item.size > 0 && size != item.size)
				{
					fs::remove(part, ec);
					throw CommonLib::CExcBase("Download: '{0}' has {1} bytes, the catalogue says {2}", item.url, size, item.size);
				}

				if (!item.sha256.empty())
				{
					const std::string actual = CSha256::OfFile(part.u8string());
					if (actual != item.sha256)
					{
						fs::remove(part, ec);
						throw CommonLib::CExcBase("Download: SHA-256 of '{0}' is {1}, expected {2}", item.url, actual, item.sha256);
					}
				}

				fs::remove(target, ec);
				fs::rename(part, target, ec);
				if (ec)
					throw CommonLib::CExcBase("Download: cannot rename '{0}' to '{1}': {2}", part.u8string(), item.path, ec.message());
				if (progress)
					progress(size, size);
				return true;
			}
		}
	}
}
