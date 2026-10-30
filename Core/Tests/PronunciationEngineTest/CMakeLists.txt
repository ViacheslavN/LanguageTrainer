cmake_minimum_required(VERSION 3.17)

# The pronunciation engine's own logic with a fake recognizer and phonemizer: no models,
# no espeak-ng. (ScoringParityTest checks the numbers, PipelineCheck the real models.)
set(BIN_NAME PronunciationEngineTest)

add_executable(${BIN_NAME} PronunciationEngineTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE ScoringLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
