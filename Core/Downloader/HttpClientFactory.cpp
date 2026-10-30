#include "HttpClient.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#if defined(_WIN32)
#include "Windows/WinHttpClient.h"
#elif defined(LANGUAGETRAINER_HAVE_CURL)
#include "CurlHttpClient.h"
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			IHttpClientPtr CreateHttpClient(const SHttpClientConfig& config)
			{
#if defined(_WIN32)
				return windows::CreateWinHttpClient(config);
#elif defined(LANGUAGETRAINER_HAVE_CURL)
				return CreateCurlHttpClient(config);
#else
				(void)config;
				throw CommonLib::CExcBase("HTTP: this build has no HTTP backend (libcurl was not found)");
#endif
			}
		}
	}
}
