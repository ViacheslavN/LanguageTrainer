cmake_minimum_required(VERSION 3.17)

# LlmLib: phrase generation: local LLM (llama.cpp / llama-server, not ported yet) and
# text-based phrase sources.
add_library(LlmLib STATIC
	PhraseSource.h
	LanguageModel.h
	SourceTextPhraseSource.h
	SourceTextPhraseSource.cpp)
target_include_directories(LlmLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(LlmLib PUBLIC CoreCommonLib)
if(MSVC)
	target_compile_options(LlmLib PRIVATE /W4 /utf-8)
else()
	target_compile_options(LlmLib PRIVATE -Wall -Wextra)
endif()
