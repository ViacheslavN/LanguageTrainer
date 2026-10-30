#include "ProcessRunner.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"

#include <algorithm>
#include <cctype>
#include <deque>

#ifdef _WIN32
#include "CommonLib/exception/WinExc.h"
#include "CommonLib/str/StringEncoding.h"
#include <windows.h>
#include <cwctype>
#else
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
extern char** environ;
#endif

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace
			{
				const size_t KeptLines = 40;

				// Splits the merged output into lines; '\r' ends a line too (tqdm progress).
				class CLineSplitter
				{
				public:
					CLineSplitter(const std::function<void(const std::string&)>& onLine, std::deque<std::string>& tail)
						: m_onLine(onLine), m_tail(tail)
					{
					}

					void Feed(const char* data, size_t size)
					{
						for (size_t i = 0; i < size; ++i)
						{
							const char c = data[i];
							if (c == '\n' || c == '\r')
								Flush();
							else
								m_line.push_back(c);
						}
					}

					void Flush()
					{
						if (m_line.empty())
							return;
						m_tail.push_back(m_line);
						if (m_tail.size() > KeptLines)
							m_tail.pop_front();
						if (m_onLine)
							m_onLine(m_line);
						m_line.clear();
					}

				private:
					const std::function<void(const std::string&)>& m_onLine;
					std::deque<std::string>& m_tail;
					std::string m_line;
				};

#ifdef _WIN32
				std::wstring Widen(const std::string& text)
				{
					return CommonLib::StringEncoding::str_utf82w_safe(text);
				}

				// One argument quoted so that CommandLineToArgvW (and the C runtime) give it back unchanged.
				std::wstring QuoteArgument(const std::wstring& argument)
				{
					if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
						return argument;
					std::wstring out = L"\"";
					for (auto it = argument.begin();; ++it)
					{
						size_t backslashes = 0;
						while (it != argument.end() && *it == L'\\')
						{
							++it;
							++backslashes;
						}
						if (it == argument.end())
						{
							out.append(backslashes * 2, L'\\');
							break;
						}
						if (*it == L'"')
						{
							out.append(backslashes * 2 + 1, L'\\');
							out.push_back(L'"');
						}
						else
						{
							out.append(backslashes, L'\\');
							out.push_back(*it);
						}
					}
					out.push_back(L'"');
					return out;
				}

				bool SameName(const std::wstring& a, const std::wstring& b)
				{
					return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
						[](wchar_t x, wchar_t y) { return ::towupper(x) == ::towupper(y); });
				}

				// The current environment with the overrides applied (names are case-insensitive).
				std::wstring BuildEnvironment(const std::vector<std::pair<std::string, std::string>>& overrides)
				{
					std::vector<std::wstring> entries;
					wchar_t* block = ::GetEnvironmentStringsW();
					if (block != nullptr)
					{
						for (const wchar_t* p = block; *p != L'\0'; p += wcslen(p) + 1)
							entries.emplace_back(p);
						::FreeEnvironmentStringsW(block);
					}
					for (const auto& item : overrides)
					{
						const std::wstring name = Widen(item.first);
						auto found = std::find_if(entries.begin(), entries.end(), [&](const std::wstring& entry)
						{
							const size_t eq = entry.find(L'=', 1);   // "=C:=C:\\" entries start with '='
							return eq != std::wstring::npos && SameName(entry.substr(0, eq), name);
						});
						const std::wstring entry = name + L"=" + Widen(item.second);
						if (found != entries.end())
							*found = entry;
						else
							entries.push_back(entry);
					}
					std::wstring result;
					for (const std::wstring& entry : entries)
					{
						result += entry;
						result.push_back(L'\0');
					}
					result.push_back(L'\0');
					return result;
				}

				class CHandle
				{
				public:
					explicit CHandle(HANDLE handle = nullptr) : m_handle(handle) {}
					~CHandle() { Close(); }
					CHandle(const CHandle&) = delete;
					CHandle& operator=(const CHandle&) = delete;
					HANDLE Get() const { return m_handle; }
					HANDLE* Address() { return &m_handle; }
					void Close()
					{
						if (m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE)
							::CloseHandle(m_handle);
						m_handle = nullptr;
					}
				private:
					HANDLE m_handle;
				};
#else
				[[noreturn]] void ThrowErrno(const std::string& what, int error)
				{
					throw CommonLib::CExcBase("RunProcess: {0}: {1}", what, std::string(std::strerror(error)));
				}
#endif
			}

			SProcessResult RunProcess(const SProcessOptions& options, const std::function<void(const std::string& line)>& onLine,
				const common::ICancelToken* cancel)
			{
				SProcessResult result;
				std::deque<std::string> tail;
				CLineSplitter splitter(onLine, tail);
				char buffer[8192];

#ifdef _WIN32
				SECURITY_ATTRIBUTES inherit = {};
				inherit.nLength = sizeof(inherit);
				inherit.bInheritHandle = TRUE;

				// One pipe for stdout and stderr: a single reader cannot deadlock on it.
				CHandle readEnd, writeEnd;
				if (!::CreatePipe(readEnd.Address(), writeEnd.Address(), &inherit, 0))
					throw CommonLib::CWinExc("RunProcess: CreatePipe failed");
				::SetHandleInformation(readEnd.Get(), HANDLE_FLAG_INHERIT, 0);
				CHandle input(::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr));

				STARTUPINFOW startup = {};
				startup.cb = sizeof(startup);
				startup.dwFlags = STARTF_USESTDHANDLES;
				startup.hStdInput = input.Get();
				startup.hStdOutput = writeEnd.Get();
				startup.hStdError = writeEnd.Get();

				std::wstring commandLine = QuoteArgument(Widen(options.executable));
				for (const std::string& argument : options.arguments)
					commandLine += L" " + QuoteArgument(Widen(argument));
				std::wstring environment = BuildEnvironment(options.environment);

				PROCESS_INFORMATION process = {};
				// lpApplicationName = nullptr: the executable is searched in PATH like a shell would.
				if (!::CreateProcessW(nullptr, &commandLine[0], nullptr, nullptr, TRUE, CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW,
					&environment[0], nullptr, &startup, &process))
					throw CommonLib::CWinExc(std::string("RunProcess: cannot start '{0}'"), options.executable, ::GetLastError());
				CHandle processHandle(process.hProcess);
				::CloseHandle(process.hThread);
				writeEnd.Close();   // only the child writes now
				input.Close();

				auto drain = [&]() -> bool
				{
					DWORD available = 0;
					if (!::PeekNamedPipe(readEnd.Get(), nullptr, 0, nullptr, &available, nullptr) || available == 0)
						return false;
					DWORD got = 0;
					if (!::ReadFile(readEnd.Get(), buffer, (std::min)(available, DWORD(sizeof(buffer))), &got, nullptr) || got == 0)
						return false;
					splitter.Feed(buffer, got);
					return true;
				};

				for (;;)
				{
					if (drain())
						continue;
					if (common::IsCancelled(cancel))
					{
						::TerminateProcess(processHandle.Get(), 1);
						::WaitForSingleObject(processHandle.Get(), 5000);
						result.cancelled = true;
						break;
					}
					if (::WaitForSingleObject(processHandle.Get(), 50) == WAIT_OBJECT_0)
					{
						while (drain())
						{
						}
						break;
					}
				}
				DWORD exitCode = DWORD(-1);
				::GetExitCodeProcess(processHandle.Get(), &exitCode);
				result.exitCode = int(exitCode);
#else
				int fds[2];
				if (::pipe(fds) != 0)
					ThrowErrno("pipe", errno);
				const int readFd = fds[0];
				const int writeFd = fds[1];

				posix_spawn_file_actions_t actions;
				posix_spawn_file_actions_init(&actions);
				posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
				posix_spawn_file_actions_adddup2(&actions, writeFd, 1);
				posix_spawn_file_actions_adddup2(&actions, writeFd, 2);
				posix_spawn_file_actions_addclose(&actions, readFd);
				posix_spawn_file_actions_addclose(&actions, writeFd);

				// The current environment with the overrides applied.
				std::vector<std::string> environment;
				for (char** p = environ; p != nullptr && *p != nullptr; ++p)
					environment.emplace_back(*p);
				for (const auto& item : options.environment)
				{
					const std::string prefix = item.first + "=";
					auto found = std::find_if(environment.begin(), environment.end(),
						[&](const std::string& entry) { return entry.compare(0, prefix.size(), prefix) == 0; });
					if (found != environment.end())
						*found = prefix + item.second;
					else
						environment.push_back(prefix + item.second);
				}
				std::vector<char*> envp;
				for (std::string& entry : environment)
					envp.push_back(&entry[0]);
				envp.push_back(nullptr);

				std::vector<std::string> args{ options.executable };
				args.insert(args.end(), options.arguments.begin(), options.arguments.end());
				std::vector<char*> argv;
				for (std::string& arg : args)
					argv.push_back(&arg[0]);
				argv.push_back(nullptr);

				pid_t pid = 0;
				const int spawned = ::posix_spawnp(&pid, options.executable.c_str(), &actions, nullptr, argv.data(), envp.data());
				posix_spawn_file_actions_destroy(&actions);
				::close(writeFd);
				if (spawned != 0)
				{
					::close(readFd);
					throw CommonLib::CExcBase("RunProcess: cannot start '{0}': {1}", options.executable, std::string(std::strerror(spawned)));
				}

				int status = 0;
				bool exited = false;
				bool eof = false;
				while (!exited)
				{
					if (!eof)
					{
						pollfd pfd = { readFd, POLLIN, 0 };
						const int ready = ::poll(&pfd, 1, 50);
						if (ready > 0)
						{
							const ssize_t got = ::read(readFd, buffer, sizeof(buffer));
							if (got > 0)
							{
								splitter.Feed(buffer, size_t(got));
								continue;
							}
							if (got == 0 || (got < 0 && errno != EINTR))
								eof = true;
						}
					}
					else
						std::this_thread::sleep_for(std::chrono::milliseconds(50));

					if (common::IsCancelled(cancel) && !result.cancelled)
					{
						result.cancelled = true;
						::kill(pid, SIGTERM);
						for (int i = 0; i < 60 && ::waitpid(pid, &status, WNOHANG) == 0; ++i)
							std::this_thread::sleep_for(std::chrono::milliseconds(50));
						if (::waitpid(pid, &status, WNOHANG) == 0)
						{
							::kill(pid, SIGKILL);
							::waitpid(pid, &status, 0);
						}
						exited = true;
						break;
					}

					const pid_t done = ::waitpid(pid, &status, WNOHANG);
					if (done == pid)
					{
						exited = true;
						// what the child wrote just before exiting
						for (;;)
						{
							pollfd pfd = { readFd, POLLIN, 0 };
							if (eof || ::poll(&pfd, 1, 0) <= 0)
								break;
							const ssize_t got = ::read(readFd, buffer, sizeof(buffer));
							if (got <= 0)
								break;
							splitter.Feed(buffer, size_t(got));
						}
					}
				}
				::close(readFd);
				result.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : (WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1);
#endif
				splitter.Flush();
				result.lastLines.assign(tail.begin(), tail.end());
				return result;
			}
		}
	}
}
