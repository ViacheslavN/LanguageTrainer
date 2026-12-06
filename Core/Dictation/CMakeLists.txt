cmake_minimum_required(VERSION 3.17)

# DictationLib: reads a text aloud - straight through, or as a dictation (each sentence,
# then its parts slowly, repeated, with pauses to write). Synthesis runs ahead of the
# playback on its own thread. Checked with fakes by Tests/DictationReaderTest.
set(LIB_NAME DictationLib)

add_library(${LIB_NAME} STATIC
		DictationReader.h
		DictationReader.cpp
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(${LIB_NAME} PUBLIC AudioLib TtsLib CoreCommonLib CommonLib)
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
