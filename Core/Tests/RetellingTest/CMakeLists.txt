cmake_minimum_required(VERSION 3.17)

# The Retelling exercise (Core/Retelling, Core/Stt): how a retelling is judged against its
# text, and the session with a fake recorder, player and speech-to-text engine.
# With LANGUAGETRAINER_WHISPER_TEST_MODEL set in the environment to a ggml model file, the
# real whisper.cpp engine is also loaded and run once.
set(BIN_NAME RetellingTest)

add_executable(${BIN_NAME} RetellingTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE RetellingLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
