// No CommonLib headers here: CommonLib.h includes <wininet.h>, which cannot be
// combined with <winhttp.h> in one translation unit. Errors are thrown by
// WinHttpErrors.cpp, which has CommonLib but not WinHTTP.
#include "WinHttpClient.h"
#include "WinHttpErrors.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cwchar>
#include <memory>
#include <string>
#include <vector>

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
					// WinHTTP handle owner
					class CInternetHandle
					{
					public:
						explicit CInternetHandle(HINTERNET handle = nullptr) : m_handle(handle) {}
						~CInternetHandle()
						{
							if (m_handle != nullptr)
								::WinHttpCloseHandle(m_handle);
						}
						CInternetHandle(const CInternetHandle&) = delete;
						CInternetHandle& operator=(const CInternetHandle&) = delete;

						HINTERNET Get() const { return m_handle; }
						explicit operator bool() const { return m_handle != nullptr; }

					private:
						HINTERNET m_handle;
					};

					std::wstring Widen(const std::string& text)
					{
						if (text.empty())
							return std::wstring();
						const int length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
						std::wstring result(size_t(length), L'\0');
						::MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), &result[0], length);
						return result;
					}

					std::string Narrow(const std::wstring& text)
					{
						if (text.empty())
							return std::string();
						const int length = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
						std::string result(size_t(length), '\0');
						::WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), &result[0], length, nullptr, nullptr);
						return result;
					}

					std::string Lower(std::string text)
					{
						std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
						return text;
					}

					std::string Trim(const std::string& text)
					{
						const size_t first = text.find_first_not_of(" \t");
						if (first == std::string::npos)
							return std::string();
						const size_t last = text.find_last_not_of(" \t\r\n");
						return text.substr(first, last - first + 1);
					}

					[[noreturn]] void ThrowLastError(const char* operation, const std::string& url)
					{
						ThrowWinHttpError(operation, url, ::GetLastError());
					}

					class CWinHttpClient final : public IHttpClient
					{
					public:
						explicit CWinHttpClient(const SHttpClientConfig& config)
							: m_config(config)
						{
							const std::wstring agent = Widen(config.userAgent);
							// Automatic proxy (WPAD / system settings) needs Windows 8.1; fall back to the default.
#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
							m_session.reset(new CInternetHandle(::WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
								WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)));
#else
							m_session.reset(new CInternetHandle());
#endif
							if (!*m_session)
								m_session.reset(new CInternetHandle(::WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
									WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)));
							if (!*m_session)
								ThrowLastError("WinHttpOpen", std::string());

							::WinHttpSetTimeouts(m_session->Get(), 0, int(config.connectTimeoutMs), int(config.receiveTimeoutMs), int(config.receiveTimeoutMs));

							// TLS 1.2 / 1.3 explicitly: older Windows 10 builds default to less.
							DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
							protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
							if (!::WinHttpSetOption(m_session->Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols)))
							{
								protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
								::WinHttpSetOption(m_session->Get(), WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
							}
						}

						SHttpResponse Head(const std::string& url, bool followRedirects) override
						{
							return Request(L"HEAD", url, 0, followRedirects, nullptr, nullptr);
						}

						SHttpResponse Get(const std::string& url, uint64_t rangeStart, IHttpBodySink* sink, const common::ICancelToken* cancel) override
						{
							return Request(L"GET", url, rangeStart, true, sink, cancel);
						}

					private:
						SHttpResponse Request(const wchar_t* verb, const std::string& url, uint64_t rangeStart, bool followRedirects,
							IHttpBodySink* sink, const common::ICancelToken* cancel)
						{
							SHttpResponse response;
							if (common::IsCancelled(cancel))
							{
								response.cancelled = true;
								return response;
							}

							const std::wstring wideUrl = Widen(url);
							URL_COMPONENTS parts = {};
							parts.dwStructSize = sizeof(parts);
							parts.dwHostNameLength = DWORD(-1);
							parts.dwUrlPathLength = DWORD(-1);
							parts.dwExtraInfoLength = DWORD(-1);
							if (!::WinHttpCrackUrl(wideUrl.c_str(), DWORD(wideUrl.size()), 0, &parts))
								ThrowLastError("WinHttpCrackUrl", url);

							const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
							std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
							if (parts.lpszExtraInfo != nullptr)
								path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
							if (path.empty())
								path = L"/";

							CInternetHandle connection(::WinHttpConnect(m_session->Get(), host.c_str(), parts.nPort, 0));
							if (!connection)
								ThrowLastError("WinHttpConnect", url);

							const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
							CInternetHandle request(::WinHttpOpenRequest(connection.Get(), verb, path.c_str(), nullptr,
								WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
							if (!request)
								ThrowLastError("WinHttpOpenRequest", url);

							if (!followRedirects)
							{
								DWORD feature = WINHTTP_DISABLE_REDIRECTS;
								::WinHttpSetOption(request.Get(), WINHTTP_OPTION_DISABLE_FEATURE, &feature, sizeof(feature));
							}

							std::wstring headers;
							if (rangeStart > 0)
								headers += L"Range: bytes=" + std::to_wstring(rangeStart) + L"-\r\n";
							if (!m_config.bearerToken.empty())
								headers += L"Authorization: Bearer " + Widen(m_config.bearerToken) + L"\r\n";

							if (!::WinHttpSendRequest(request.Get(), headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
								headers.empty() ? 0 : DWORD(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
								ThrowLastError("WinHttpSendRequest", url);
							if (!::WinHttpReceiveResponse(request.Get(), nullptr))
								ThrowLastError("WinHttpReceiveResponse", url);

							ReadHeaders(request.Get(), response);
							response.finalUrl = url;
							DWORD urlSize = 0;
							::WinHttpQueryOption(request.Get(), WINHTTP_OPTION_URL, nullptr, &urlSize);
							if (urlSize > 0)
							{
								std::wstring finalUrl(urlSize / sizeof(wchar_t), L'\0');
								if (::WinHttpQueryOption(request.Get(), WINHTTP_OPTION_URL, &finalUrl[0], &urlSize))
								{
									finalUrl.resize(wcsnlen(finalUrl.c_str(), finalUrl.size()));
									response.finalUrl = Narrow(finalUrl);
								}
							}

							if (sink == nullptr || wcscmp(verb, L"HEAD") == 0)
								return response;
							if (!sink->OnResponse(response))
							{
								response.aborted = true;
								return response;
							}
							if (!response.IsSuccess())
								return response;

							std::vector<char> buffer(256 * 1024);
							for (;;)
							{
								if (common::IsCancelled(cancel))
								{
									response.cancelled = true;
									break;
								}
								DWORD read = 0;
								if (!::WinHttpReadData(request.Get(), buffer.data(), DWORD(buffer.size()), &read))
									ThrowLastError("WinHttpReadData", url);
								if (read == 0)
									break;   // end of the body
								if (!sink->OnBody(buffer.data(), read))
								{
									response.aborted = true;
									break;
								}
							}
							return response;
						}

						static void ReadHeaders(HINTERNET request, SHttpResponse& response)
						{
							DWORD status = 0;
							DWORD size = sizeof(status);
							::WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
								WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
							response.status = int(status);

							size = 0;
							::WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
								WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
							if (size == 0)
								return;
							std::wstring raw(size / sizeof(wchar_t), L'\0');
							if (!::WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
								&raw[0], &size, WINHTTP_NO_HEADER_INDEX))
								return;

							const std::string text = Narrow(raw);
							size_t start = 0;
							while (start < text.size())
							{
								size_t end = text.find("\r\n", start);
								if (end == std::string::npos)
									end = text.size();
								const std::string line = text.substr(start, end - start);
								const size_t colon = line.find(':');
								if (colon != std::string::npos)
									response.headers[Lower(Trim(line.substr(0, colon)))] = Trim(line.substr(colon + 1));
								start = end + 2;
							}

							// The 64-bit length as text: WINHTTP_QUERY_FLAG_NUMBER is 32-bit.
							const std::string length = response.Header("content-length");
							if (!length.empty())
							{
								response.contentLength = std::stoull(length);
								response.hasContentLength = true;
							}
						}

					private:
						SHttpClientConfig m_config;
						std::unique_ptr<CInternetHandle> m_session;
					};
				}

				IHttpClientPtr CreateWinHttpClient(const SHttpClientConfig& config)
				{
					return std::make_shared<CWinHttpClient>(config);
				}
			}
		}
	}
}
