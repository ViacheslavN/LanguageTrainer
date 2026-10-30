cmake_minimum_required(VERSION 3.17)

# ScoringLib: expected vs heard phones -> score and grade (PronunciationScorer, a port of the
# reference scorer, checked number for number by Tests/ScoringParityTest);
# PronunciationEngine (phoneme and none engines) ties ASR, phonetics and scoring together.
# calibration_en.json holds the English constants (EnglishCalibration() has the same values).
set(LIB_NAME ScoringLib)

add_library(${LIB_NAME} STATIC
		ScoringTypes.h
		PronunciationScorer.h
		PronunciationScorer.cpp
		PronunciationEngine.h
		PronunciationEngine.cpp
		calibration_en.json
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_include_directories(${LIB_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)   # nlohmann/json.hpp
target_link_libraries(${LIB_NAME} PUBLIC AsrLib PhoneticsLib AudioLib CoreCommonLib CommonLib)
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
