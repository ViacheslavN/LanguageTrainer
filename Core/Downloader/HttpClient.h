#pragma once

#include "Core/Common/Cancel.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			struct SHttpClientConfig
			{
				std::string userAgent = "LanguageTrainer/0.1";
				std::string bearerToken;            // Hugging Face token for gated repositories, optional
				uint32_t connectTimeoutMs = 30000;
				uint32_t receiveTimeoutMs = 60000;  // no byte for this long: the transfer fails
			};

			struct SHttpResponse
			{
				int status = 0;                     // of the last response (after redirects, if followed)
				uint64_t contentLength = 0;         // of this response's body
				bool hasContentLength = false;
				std::map<std::string, std::string> headers;   // names in lower case
				std::string finalUrl;               // best effort: WinHTTP under Wine reports the original
				bool cancelled = false;             // the cancel token stopped the transfer
				bool aborted = false;               // the sink refused data

				std::string Header(const std::string& lowerName) const
				{
					auto it = headers.find(lowerName);
					return it == headers.end() ? std::string() : it->second;
				}
				bool IsSuccess() const { return status >= 200 && status < 300; }
			};

			// Receives a response as it arrives. Return false from either method to stop
			// the transfer (SHttpResponse::aborted). Must not throw: it may be called from
			// a C library.
			class IHttpBodySink
			{
			public:
				virtual ~IHttpBodySink() = default;

				// Once, for the final response (after redirects), before any body byte;
				// 'response' has the status and headers. Only 2xx bodies follow.
				virtual bool OnResponse(const SHttpResponse& response) { (void)response; return true; }
				virtual bool OnBody(const void* data, size_t size) = 0;
			};

			// Minimal blocking HTTPS client for downloads. Thread-safe: requests from several
			// threads may run at once. Network-level failures (DNS, TLS, timeouts, reset
			// connections) throw CommonLib::CExcBase; HTTP error statuses do not, they are
			// returned in SHttpResponse::status.
			class IHttpClient
			{
			public:
				virtual ~IHttpClient() = default;

				// HEAD. With followRedirects = false the 3xx itself is returned, with its
				// headers (Hugging Face puts the file size and hash on that redirect).
				virtual SHttpResponse Head(const std::string& url, bool followRedirects) = 0;

				// GET following redirects. rangeStart > 0 asks for "bytes=rangeStart-"; the
				// server may answer 206 (partial) or 200 (whole file). The body of a 2xx
				// response goes to 'sink'; other bodies are discarded.
				virtual SHttpResponse Get(const std::string& url, uint64_t rangeStart, IHttpBodySink* sink,
					const common::ICancelToken* cancel) = 0;
			};

			typedef std::shared_ptr<IHttpClient> IHttpClientPtr;

			// WinHTTP on Windows (system proxy and certificates), libcurl elsewhere.
			// Throws CommonLib::CExcBase when this build has no HTTP backend.
			IHttpClientPtr CreateHttpClient(const SHttpClientConfig& config = SHttpClientConfig());
		}
	}
}
