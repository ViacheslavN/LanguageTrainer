cmake_minimum_required(VERSION 3.17)

# SessionLib: the practice loop the frontends drive (reference app.py and session.py):
# TrainingSession runs the steps on a worker thread, SessionTally keeps the score tally and
# the attempt history. Checked with fakes by Tests/TrainingSessionTest.
set(LIB_NAME SessionLib)

add_library(${LIB_NAME} STATIC
		SessionTally.h
		SessionTally.cpp
		TrainingSession.h
		TrainingSession.cpp
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(${LIB_NAME} PUBLIC AudioLib AsrLib PhoneticsLib ScoringLib ProsodyLib TtsLib LlmLib TranslationLib CoreCommonLib CommonLib)
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
