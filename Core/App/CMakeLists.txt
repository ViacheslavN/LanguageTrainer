cmake_minimum_required(VERSION 3.17)

# AppLib: the application context - what the whole app shares (settings, paths, audio
# devices, the model store, the loaded models) and the sessions built from it. The
# frontends create one context and talk to Core through it. Checked with fakes by
# Tests/AppContextTest.
set(LIB_NAME AppLib)

add_library(${LIB_NAME} STATIC
		AppContext.h
		AppContext.cpp
		AppPaths.cpp
		AppSettings.h
		AppSettings.cpp
		BuiltinLanguages.h
		BuiltinLanguages.cpp
		ModelInstaller.h
		ModelInstaller.cpp
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_include_directories(${LIB_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)   # nlohmann/json.hpp
target_link_libraries(${LIB_NAME} PUBLIC SessionLib DictationLib RetellingLib DownloaderLib ScoringLib TtsLib AsrLib PhoneticsLib AudioLib LlmLib ModelsLib CoreCommonLib CommonLib)
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
