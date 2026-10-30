#include "CurlHttpClient.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <mutex>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				std::string Lower(std::string text)
				{
					std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
					return text;
				}

				std::string Trim(const std::string& text)
				{
					const size_t first = text.find_first_not_of(" \t");
					if (first == std::string::npos)
						return std::string();
					const size_t last = text.find_last_not_of(" \t\r\n");
					return text.substr(first, last - first + 1);
				}

				// What the C callbacks see.
				struct STransfer
				{
					CURL* curl = nullptr;
					SHttpResponse* response = nullptr;
					IHttpBodySink* sink = nullptr;
					const common::ICancelToken* cancel = nullptr;
					bool announced = false;        // OnResponse called
				};

				void FillLength(SHttpResponse& response)
				{
					const std::string length = response.Header("content-length");
					response.hasContentLength = !length.empty();
					response.contentLength = length.empty() ? 0 : std::stoull(length);
				}

				size_t OnHeader(char* data, size_t size, size_t count, void* user)
				{
					STransfer& transfer = *static_cast<STransfer*>(user);
					const std::string line(data, size * count);
					if (line.compare(0, 5, "HTTP/") == 0)
						transfer.response->headers.clear();   // a new response (after a redirect)
					const size_t colon = line.find(':');
					if (colon != std::string::npos)
						transfer.response->headers[Lower(Trim(line.substr(0, colon)))] = Trim(line.substr(colon + 1));
					return size * count;
				}

				size_t OnBody(char* data, size_t size, size_t count, void* user)
				{
					STransfer& transfer = *static_cast<STransfer*>(user);
					long status = 0;
					curl_easy_getinfo(transfer.curl, CURLINFO_RESPONSE_CODE, &status);
					if (transfer.sink == nullptr)
						return size * count;
					if (!transfer.announced)
					{
						transfer.announced = true;
						transfer.response->status = int(status);
						FillLength(*transfer.response);
						if (!transfer.sink->OnResponse(*transfer.response))
						{
							transfer.response->aborted = true;
							return 0;
						}
					}
					if (status < 200 || status >= 300)
						return size * count;   // an error page: discard
					if (!transfer.sink->OnBody(data, size * count))
					{
						transfer.response->aborted = true;
						return 0;               // makes curl stop with CURLE_WRITE_ERROR
					}
					return size * count;
				}

				int OnProgress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
				{
					STransfer& transfer = *static_cast<STransfer*>(user);
					if (common::IsCancelled(transfer.cancel))
					{
						transfer.response->cancelled = true;
						return 1;               // CURLE_ABORTED_BY_CALLBACK
					}
					return 0;
				}

				class CCurlHttpClient final : public IHttpClient
				{
				public:
					explicit CCurlHttpClient(const SHttpClientConfig& config)
						: m_config(config)
					{
						static std::once_flag once;
						std::call_once(once, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });
					}

					SHttpResponse Head(const std::string& url, bool followRedirects) override
					{
						return Request(url, true, followRedirects, 0, nullptr, nullptr);
					}

					SHttpResponse Get(const std::string& url, uint64_t rangeStart, IHttpBodySink* sink, const common::ICancelToken* cancel) override
					{
						return Request(url, false, true, rangeStart, sink, cancel);
					}

				private:
					SHttpResponse Request(const std::string& url, bool head, bool followRedirects, uint64_t rangeStart,
						IHttpBodySink* sink, const common::ICancelToken* cancel)
					{
						SHttpResponse response;
						if (common::IsCancelled(cancel))
						{
							response.cancelled = true;
							return response;
						}

						std::unique_ptr<CURL, void (*)(CURL*)> curl(curl_easy_init(), curl_easy_cleanup);
						if (!curl)
							throw CommonLib::CExcBase("HTTP: curl_easy_init failed");

						STransfer transfer;
						transfer.curl = curl.get();
						transfer.response = &response;
						transfer.sink = sink;
						transfer.cancel = cancel;

						char error[CURL_ERROR_SIZE] = {};
						curl_slist* headers = nullptr;
						if (!m_config.bearerToken.empty())
							headers = curl_slist_append(headers, ("Authorization: Bearer " + m_config.bearerToken).c_str());
						std::unique_ptr<curl_slist, void (*)(curl_slist*)> headerList(headers, curl_slist_free_all);
						const std::string range = std::to_string(rangeStart) + "-";

						CURL* h = curl.get();
						curl_easy_setopt(h, CURLOPT_URL, url.c_str());
						curl_easy_setopt(h, CURLOPT_ERRORBUFFER, error);
						curl_easy_setopt(h, CURLOPT_USERAGENT, m_config.userAgent.c_str());
						curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, followRedirects ? 1L : 0L);
						curl_easy_setopt(h, CURLOPT_MAXREDIRS, 10L);
						curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
						curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, long(m_config.connectTimeoutMs));
						// "no data for receiveTimeout" = slower than 1 byte/s for that long
						curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 1L);
						curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, long((std::max)(1u, m_config.receiveTimeoutMs / 1000)));
						curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, OnHeader);
						curl_easy_setopt(h, CURLOPT_HEADERDATA, &transfer);
						curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, OnBody);
						curl_easy_setopt(h, CURLOPT_WRITEDATA, &transfer);
						curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, OnProgress);
						curl_easy_setopt(h, CURLOPT_XFERINFODATA, &transfer);
						curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
						if (headers != nullptr)
							curl_easy_setopt(h, CURLOPT_HTTPHEADER, headers);
						if (head)
							curl_easy_setopt(h, CURLOPT_NOBODY, 1L);
						if (rangeStart > 0)
							curl_easy_setopt(h, CURLOPT_RANGE, range.c_str());

						const CURLcode code = curl_easy_perform(h);

						long status = 0;
						curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
						response.status = int(status);
						char* effective = nullptr;
						if (curl_easy_getinfo(h, CURLINFO_EFFECTIVE_URL, &effective) == CURLE_OK && effective != nullptr)
							response.finalUrl = effective;
						FillLength(response);
						// A response without a body (204, an empty file) never reached OnBody.
						if (sink != nullptr && !head && !transfer.announced && code == CURLE_OK)
						{
							transfer.announced = true;
							if (!sink->OnResponse(response))
								response.aborted = true;
						}

						if (code != CURLE_OK && !response.cancelled && !response.aborted)
							throw CommonLib::CExcBase("HTTP: request to '{0}' failed: {1}", url,
								std::string(error[0] != '\0' ? error : curl_easy_strerror(code)));
						return response;
					}

				private:
					SHttpClientConfig m_config;
				};
			}

			IHttpClientPtr CreateCurlHttpClient(const SHttpClientConfig& config)
			{
				return std::make_shared<CCurlHttpClient>(config);
			}
		}
	}
}
