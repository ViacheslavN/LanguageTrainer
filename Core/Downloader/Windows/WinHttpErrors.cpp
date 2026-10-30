#include "WinHttpErrors.h"

#include "CommonLib/CommonLib.h"
#include "CommonLib/exception/exc_base.h"
#include "CommonLib/exception/WinExc.h"

namespace LanguageTrainer
{
	namespace core
	{
		namespace downloader
		{
			namespace windows
			{
				namespace
				{
					// WINHTTP_ERROR_BASE .. WINHTTP_ERROR_LAST: messages live in winhttp.dll.
					std::string WinHttpMessage(DWORD error)
					{
						if (error < 12000 || error > 12200)
							return std::string();
						HMODULE module = ::GetModuleHandleW(L"winhttp.dll");
						if (module == nullptr)
							return std::string();
						wchar_t* text = nullptr;
						const DWORD length = ::FormatMessageW(FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS,
							module, error, 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
						std::string result;
						if (length > 0 && text != nullptr)
						{
							const int size = ::WideCharToMultiByte(CP_UTF8, 0, text, int(length), nullptr, 0, nullptr, nullptr);
							result.resize(size_t(size));
							::WideCharToMultiByte(CP_UTF8, 0, text, int(length), &result[0], size, nullptr, nullptr);
							while (!result.empty() && (result.back() == '\n' || result.back() == '\r' || result.back() == ' '))
								result.pop_back();
						}
						if (text != nullptr)
							::LocalFree(text);
						return result;
					}
				}

				void ThrowWinHttpError(const char* operation, const std::string& url, unsigned long error)
				{
					const std::string text = WinHttpMessage(DWORD(error));
					if (!text.empty())
						throw CommonLib::CExcBase("WinHTTP: {0} failed for '{1}': {2} (error {3})", std::string(operation), url, text, uint32_t(error));
					throw CommonLib::CWinExc(std::string("WinHTTP: {0} failed for '{1}'"), std::string(operation), url, DWORD(error));
				}
			}
		}
	}
}
