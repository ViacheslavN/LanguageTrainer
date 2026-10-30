cmake_minimum_required(VERSION 3.17)

# The practice loop with fake devices, engine, synthesizer and translator: the state machine,
# the tally and history, cancellation, reloads. No models, no audio hardware.
set(BIN_NAME TrainingSessionTest)

add_executable(${BIN_NAME} TrainingSessionTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE SessionLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
