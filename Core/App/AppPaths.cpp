#include "AppContext.h"

#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace app
		{
			namespace
			{
				namespace fs = std::filesystem;

				fs::path ExecutableDir()
				{
#ifdef _WIN32
					std::wstring buffer(MAX_PATH, L'\0');
					for (;;)
					{
						const DWORD length = ::GetModuleFileNameW(nullptr, &buffer[0], DWORD(buffer.size()));
						if (length == 0)
							return fs::current_path();
						if (length < buffer.size())
						{
							buffer.resize(length);
							break;
						}
						buffer.resize(buffer.size() * 2);   // a long path: try again
					}
					return fs::path(buffer).parent_path();
#else
					std::error_code ec;
					const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
					return ec ? fs::current_path() : exe.parent_path();
#endif
				}

				std::string Environment(const char* name)
				{
#ifdef _WIN32
					const std::wstring wideName(name, name + std::char_traits<char>::length(name));   // ASCII names
					const DWORD size = ::GetEnvironmentVariableW(wideName.c_str(), nullptr, 0);
					if (size == 0)
						return std::string();
					std::wstring value(size, L'\0');
					value.resize(::GetEnvironmentVariableW(wideName.c_str(), &value[0], size));
					return fs::path(value).u8string();
#else
					const char* value = std::getenv(name);
					return value != nullptr ? std::string(value) : std::string();
#endif
				}

				// %LOCALAPPDATA%\LanguageTrainer, $XDG_DATA_HOME/languagetrainer, ~/.local/share/languagetrainer
				fs::path UserDataDir()
				{
					const std::string moved = Environment("LANGUAGETRAINER_DATA");
					if (!moved.empty())
						return fs::u8path(moved);
#ifdef _WIN32
					const std::string local = Environment("LOCALAPPDATA");
					if (!local.empty())
						return fs::u8path(local) / "LanguageTrainer";
					return ExecutableDir() / "data";
#else
					const std::string xdg = Environment("XDG_DATA_HOME");
					if (!xdg.empty())
						return fs::u8path(xdg) / "languagetrainer";
					const std::string home = Environment("HOME");
					if (!home.empty())
						return fs::u8path(home) / ".local" / "share" / "languagetrainer";
					return ExecutableDir() / "data";
#endif
				}
			}

			SAppPaths GetDefaultAppPaths()
			{
				const fs::path exeDir = ExecutableDir();

				// Installed on Linux: <prefix>/bin/languagetrainer with the data in
				// <prefix>/share/languagetrainer. Everywhere else: next to the executable.
				fs::path resources = exeDir;
				std::error_code ec;
				const fs::path shared = exeDir.parent_path() / "share" / "languagetrainer";
				if (fs::is_directory(shared, ec))
					resources = shared;

#ifdef _WIN32
				const char* const espeakLibrary = "espeak-ng.dll";
#else
				const char* const espeakLibrary = "libespeak-ng.so";
#endif
				const fs::path data = UserDataDir();

				SAppPaths paths;
				paths.resourceDir = resources.u8string();
				paths.espeakLibrary = (resources / espeakLibrary).u8string();
				if (fs::is_directory(resources / "tools", ec))
					paths.toolsDir = (resources / "tools").u8string();
				paths.dataDir = data.u8string();
				paths.settingsFile = (data / "settings.json").u8string();
				paths.modelsDir = (data / "models").u8string();
				paths.databaseFile = (data / "progress.db").u8string();
				paths.recordingsDir = (data / "recordings").u8string();
				return paths;
			}
		}
	}
}
