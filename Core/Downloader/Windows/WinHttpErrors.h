#pragma once

#include <string>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace windows
			{
				// Throws CommonLib::CWinExc for a failed WinHTTP call, with WinHTTP's own text
				// for its 12xxx codes ("The server name or address could not be resolved").
				[[noreturn]] void ThrowWinHttpError(const char* operation, const std::string& url, unsigned long error);
			}
		}
	}
}
