#pragma once

#include "HttpClient.h"

#include <functional>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			struct SDownloadItem
			{
				std::string url;
				std::string path;            // destination, UTF-8
				uint64_t size = 0;           // expected size; 0 = take the server's
				std::string sha256;          // expected hash (lower-case hex); empty = size check only
			};

			// done / total bytes of the current file (total 0 while unknown)
			typedef std::function<void(uint64_t done, uint64_t total)> TDownloadProgress;

			// Downloads one file robustly:
			//   - into <path>.part, renamed to <path> only after the size and SHA-256 match,
			//     so a file at <path> is always complete;
			//   - resumes an existing .part with a Range request (after a crash, a cancel,
			//     or a dropped connection), restarting if the server ignores the range;
			//   - retries network failures and 5xx answers with a growing pause, keeping
			//     what has arrived;
			//   - a wrong hash deletes the .part and throws (a resumed corrupt file would
			//     otherwise never recover).
			class CFileDownloader
			{
			public:
				explicit CFileDownloader(IHttpClientPtr http, uint32_t attempts = 4);

				// Returns false when cancelled (the .part stays for the next call). A file
				// already at 'path' with the right size (and hash) is not downloaded again.
				// Throws CommonLib::CExcBase on HTTP errors, verification errors or when all
				// attempts failed.
				bool Download(const SDownloadItem& item, const TDownloadProgress& progress, const common::ICancelToken* cancel);

				// Pause before attempt n (1-based, n >= 2); tests shorten it.
				void SetRetryDelayMs(uint32_t ms) { m_retryDelayMs = ms; }

			private:
				IHttpClientPtr m_http;
				uint32_t m_attempts;
				uint32_t m_retryDelayMs = 1000;
			};
		}
	}
}
