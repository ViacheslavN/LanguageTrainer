cmake_minimum_required(VERSION 3.17)

# SttLib: speech -> text (words), for the exercises that judge what was said rather than
# how it was pronounced (Retelling). The engine is whisper.cpp (MIT) with a ggml model:
#   vcpkg install whisper-cpp:x64-windows-static        (Windows, the project's triplet)
# Without it only the interface is built and CreateWhisperFactory() returns null.
set(LIB_NAME SttLib)

find_package(whisper CONFIG QUIET)

set(SOURCES
		SpeechToText.h
		WhisperSpeechToText.cpp
)

add_library(${LIB_NAME} STATIC ${SOURCES})
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(${LIB_NAME} PUBLIC AudioLib CoreCommonLib CommonLib)
if(TARGET whisper)
	message(STATUS "Speech to text: whisper.cpp found")
	target_link_libraries(${LIB_NAME} PRIVATE whisper)
	target_compile_definitions(${LIB_NAME} PRIVATE LANGUAGETRAINER_HAVE_WHISPER)
	set(LANGUAGETRAINER_HAVE_WHISPER ON PARENT_SCOPE)
else()
	message(WARNING "Speech to text: whisper.cpp was not found, the Retelling exercise will not transcribe. "
		"Install it (vcpkg install whisper-cpp:x64-windows-static) and reload CMake.")
	set(LANGUAGETRAINER_HAVE_WHISPER OFF PARENT_SCOPE)
endif()
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
