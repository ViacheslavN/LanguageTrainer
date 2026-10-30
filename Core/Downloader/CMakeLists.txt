cmake_minimum_required(VERSION 3.17)

# DownloaderLib: getting models onto the machine.
#   HttpClient          HTTPS GET/HEAD (WinHTTP on Windows, libcurl elsewhere)
#   FileDownloader      one file: .part + resume, retries, size and SHA-256 check
#   HuggingFace         resolve URLs, size/hash of a file from the Hub
#   ProcessRunner       child process with merged output and cancellation
#   PythonModelConverter  runs an export script (tools/export_wav2vec2.py)
#   LocalModelStore     models::IModelStore: ready files first, else originals + converter
#   ModelCatalog        the pinned model list
set(LIB_NAME DownloaderLib)

set(SOURCE_FILES
		HttpClient.h
		HttpClientFactory.cpp
		Sha256.h
		Sha256.cpp
		FileDownloader.h
		FileDownloader.cpp
		HuggingFace.h
		HuggingFace.cpp
		ProcessRunner.h
		ProcessRunner.cpp
		ModelConverter.h
		PythonModelConverter.h
		PythonModelConverter.cpp
		ModelCatalog.h
		ModelCatalog.cpp
		LocalModelStore.h
		LocalModelStore.cpp
)

if(WIN32)
	list(APPEND SOURCE_FILES
			Windows/WinHttpClient.h
			Windows/WinHttpClient.cpp
			Windows/WinHttpErrors.h
			Windows/WinHttpErrors.cpp
	)
else()
	find_package(CURL QUIET)
	if(CURL_FOUND)
		list(APPEND SOURCE_FILES CurlHttpClient.h CurlHttpClient.cpp)
	else()
		message(WARNING "DownloaderLib: libcurl not found - no HTTP backend, model downloads are disabled")
	endif()
endif()

add_library(${LIB_NAME} STATIC ${SOURCE_FILES})
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_include_directories(${LIB_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)   # nlohmann/json.hpp
target_link_libraries(${LIB_NAME} PUBLIC ModelsLib CoreCommonLib CommonLib)

if(WIN32)
	target_compile_definitions(${LIB_NAME} PRIVATE UNICODE _UNICODE)
	target_link_libraries(${LIB_NAME} PRIVATE winhttp)
elseif(CURL_FOUND)
	target_compile_definitions(${LIB_NAME} PRIVATE LANGUAGETRAINER_HAVE_CURL)
	target_link_libraries(${LIB_NAME} PRIVATE CURL::libcurl)
endif()

if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
