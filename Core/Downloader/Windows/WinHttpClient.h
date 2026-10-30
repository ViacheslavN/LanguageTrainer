#pragma once

#include "Core/Downloader/HttpClient.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace windows
			{
				// IHttpClient over WinHTTP: the system proxy (automatic proxy on Windows 8.1+),
				// the system certificate store, HTTPS redirects followed by WinHTTP itself.
				IHttpClientPtr CreateWinHttpClient(const SHttpClientConfig& config);
			}
		}
	}
}
