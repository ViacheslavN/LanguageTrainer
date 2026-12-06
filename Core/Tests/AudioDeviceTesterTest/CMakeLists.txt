cmake_minimum_required(VERSION 3.17)

# The device settings' audio tester (Core/Audio/AudioDeviceTester) with fake devices:
# the level meter, the test sound, the test recording and its playback, a vanishing microphone.
set(BIN_NAME AudioDeviceTesterTest)

add_executable(${BIN_NAME} AudioDeviceTesterTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE AudioLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
