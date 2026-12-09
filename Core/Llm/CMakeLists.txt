cmake_minimum_required(VERSION 3.17)

# LlmLib: local language models and text-based phrase sources. The engine is llama.cpp (MIT)
# with a GGUF model, in-process:
#   vcpkg install llama-cpp:x64-windows-static        (Windows, the project's triplet)
# Without it only the interfaces are built and CreateLlamaFactory() returns null.
find_package(llama CONFIG QUIET)

add_library(LlmLib STATIC
	PhraseSource.h
	LanguageModel.h
	LlamaLanguageModel.h
	LlamaLanguageModel.cpp
	SourceTextPhraseSource.h
	SourceTextPhraseSource.cpp)
target_include_directories(LlmLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(LlmLib PUBLIC CoreCommonLib CommonLib)
if(TARGET llama)
	message(STATUS "Language model: llama.cpp found")
	target_link_libraries(LlmLib PRIVATE llama)
	target_compile_definitions(LlmLib PRIVATE LANGUAGETRAINER_HAVE_LLAMA)
else()
	message(WARNING "Language model: llama.cpp was not found, written feedback (Retelling) will not be available. "
		"Install it (vcpkg install llama-cpp:x64-windows-static) and reload CMake.")
endif()
if(MSVC)
	target_compile_options(LlmLib PRIVATE /W4 /utf-8)
else()
	target_compile_options(LlmLib PRIVATE -Wall -Wextra)
endif()
