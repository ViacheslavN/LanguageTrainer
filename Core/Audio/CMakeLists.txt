cmake_minimum_required(VERSION 3.17)

# AudioLib: audio interfaces of the Core and their platform implementations
# (Windows: WASAPI). Player, recorder, their factories and the resamplers are portable.
set(LIB_NAME AudioLib)

set(SOURCE_FILES
		AudioTypes.h
		AudioTypes.cpp
		WavFile.h
		WavFile.cpp
		AudioDevice.h
		AudioDeviceFactory.h
		Resampler.h
		ResamplerFactory.h
		ResamplerFactory.cpp
		LinearResampler.h
		LinearResampler.cpp
		SpscRingBuffer.h
		Recorder.h
		AudioRecorder.h
		AudioRecorder.cpp
		RecorderFactory.h
		RecorderFactory.cpp
		Player.h
		AudioPlayer.h
		AudioPlayer.cpp
		AudioPlayerFactory.h
		AudioPlayerFactory.cpp
		AudioDeviceTester.h
		AudioDeviceTester.cpp
)

set(WINDOWS_SOURCE_FILES
		Windows/WasapiCommon.h
		Windows/WasapiCommon.cpp
		Windows/WasapiDeviceDescriptor.h
		Windows/WasapiDeviceDescriptor.cpp
		Windows/WasapiStream.h
		Windows/WasapiStream.cpp
		Windows/WasapiDevice.h
		Windows/WasapiCaptureDevice.h
		Windows/WasapiCaptureDevice.cpp
		Windows/WasapiPlaybackDevice.h
		Windows/WasapiPlaybackDevice.cpp
		Windows/WasapiDeviceFactory.h
		Windows/WasapiDeviceFactory.cpp
)

if(WIN32)
	list(APPEND SOURCE_FILES ${WINDOWS_SOURCE_FILES})
endif()

# libsoxr: the high-quality resampler the scoring path needs (librosa uses it).
# vcpkg: vcpkg install soxr. Without it the recorder falls back to linear
# resampling and SUtterance::resampler says so.
find_path(SOXR_INCLUDE_DIR soxr.h)
find_library(SOXR_LIBRARY NAMES soxr libsoxr)
if(SOXR_INCLUDE_DIR AND SOXR_LIBRARY)
	message(STATUS "AudioLib: soxr found - ${SOXR_LIBRARY}")
	list(APPEND SOURCE_FILES SoxrResampler.h SoxrResampler.cpp)
	set(AUDIOLIB_HAVE_SOXR ON)
else()
	message(WARNING "AudioLib: soxr not found - the recorder uses linear resampling. Install it with: vcpkg install soxr")
	set(AUDIOLIB_HAVE_SOXR OFF)
endif()

add_library(${LIB_NAME} STATIC ${SOURCE_FILES})

# Headers are included as "Core/Audio/xxx.h" relative to the repo root,
# the same way CommonLib is included as "CommonLib/xxx.h".
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)

target_link_libraries(${LIB_NAME} PUBLIC CommonLib)

if(AUDIOLIB_HAVE_SOXR)
	target_compile_definitions(${LIB_NAME} PUBLIC LANGUAGETRAINER_HAVE_SOXR)
	target_include_directories(${LIB_NAME} PRIVATE ${SOXR_INCLUDE_DIR})
	target_link_libraries(${LIB_NAME} PRIVATE ${SOXR_LIBRARY})
endif()

if(NOT WIN32)
	find_package(Threads REQUIRED)
	target_link_libraries(${LIB_NAME} PUBLIC Threads::Threads)
endif()

if(WIN32)
	# Same character set as CommonLib; ole32: COM, avrt: MMCSS thread priority.
	target_compile_definitions(${LIB_NAME} PUBLIC UNICODE _UNICODE)
	target_link_libraries(${LIB_NAME} PUBLIC ole32 avrt)
endif()

if(MSVC)
	# No /permissive-: these sources include CommonLib headers, which are not built with it.
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra -Wpedantic)
endif()

