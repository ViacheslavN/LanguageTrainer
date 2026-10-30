#pragma once

#include "Core/Common/Cancel.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			struct SProcessOptions
			{
				std::string executable;                 // path, or a name looked up in PATH
				std::vector<std::string> arguments;     // quoted for the platform here
				// Added to (or replacing in) the current environment; the rest is inherited.
				std::vector<std::pair<std::string, std::string>> environment;
			};

			struct SProcessResult
			{
				int exitCode = -1;
				bool cancelled = false;                 // killed because the token fired
				std::vector<std::string> lastLines;     // the end of the output, for error messages
			};

			// Runs a child process to completion, its stdout and stderr merged and delivered
			// line by line (UTF-8; '\r' also ends a line, for progress bars). The cancel
			// token kills it. Throws CommonLib::CExcBase when it cannot be started.
			// (A dedicated runner rather than CommonLib::system::IProcess: it needs the
			// inherited environment plus overrides, one merged pipe that cannot deadlock,
			// and cancellation while reading.)
			SProcessResult RunProcess(const SProcessOptions& options, const std::function<void(const std::string& line)>& onLine,
				const common::ICancelToken* cancel);
		}
	}
}
