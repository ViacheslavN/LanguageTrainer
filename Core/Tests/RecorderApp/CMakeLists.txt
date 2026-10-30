cmake_minimum_required(VERSION 3.17)

# Uses the WASAPI backend: Windows only
if(NOT WIN32)
	return()
endif()

# Interactive console test of the audio layer: choose a microphone and a speaker,
# record up to 20 s, play it back.
set(BIN_NAME RecorderApp)

set(SOURCE_FILES
		RecorderApp.cpp
)

add_executable(${BIN_NAME} ${SOURCE_FILES})

target_link_libraries(${BIN_NAME} PRIVATE AudioLib)
