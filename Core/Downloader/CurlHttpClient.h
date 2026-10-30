#pragma once

#include "HttpClient.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			// IHttpClient over libcurl (Linux, macOS). Built when CMake finds CURL.
			IHttpClientPtr CreateCurlHttpClient(const SHttpClientConfig& config);
		}
	}
}
