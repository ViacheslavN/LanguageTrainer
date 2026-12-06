cmake_minimum_required(VERSION 3.17)

# The dictation reader (Core/Dictation) with a fake synthesizer and a fake player: how a
# sentence is split into parts, what is said in which order, pauses, stopping, failures.
set(BIN_NAME DictationReaderTest)

add_executable(${BIN_NAME} DictationReaderTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE DictationLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
