cmake_minimum_required(VERSION 3.17)

# Where each word is in a take: the scorer carries the recognizer's frames to the words, and
# LocateWords turns them into the stretch to play ("hear the word as I said it").
set(BIN_NAME WordTimingTest)

add_executable(${BIN_NAME} WordTimingTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE ScoringLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
