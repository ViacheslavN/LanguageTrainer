cmake_minimum_required(VERSION 3.17)

# WASAPI backend: Windows only
if(NOT WIN32)
	return()
endif()

# Manual smoke test of the WASAPI backend: lists devices, records 3 s from the
# default microphone and plays it back on the default speaker.
set(BIN_NAME WasapiSmokeTest)

set(SOURCE_FILES
		WasapiSmokeTest.cpp
)

add_executable(${BIN_NAME} ${SOURCE_FILES})

target_link_libraries(${BIN_NAME} PRIVATE AudioLib)
