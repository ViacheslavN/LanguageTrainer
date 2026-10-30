cmake_minimum_required(VERSION 3.17)

# Proves the C++ scorer gives the reference scorer's numbers exactly:
#   ScoringParityTest [folder with golden_features.json and golden_scoring.json]
# The golden files (made by make_golden.py with the reference scorer and panphon 0.22.2)
# are copied next to the executable. Pure computation: no models, no espeak-ng.
set(BIN_NAME ScoringParityTest)

add_executable(${BIN_NAME} ScoringParityTest.cpp)
target_include_directories(${BIN_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)
target_link_libraries(${BIN_NAME} PRIVATE ScoringLib)
if(WIN32)
	target_link_libraries(${BIN_NAME} PRIVATE shell32)
endif()
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /utf-8)
endif()
add_custom_command(TARGET ${BIN_NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_features.json"
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_scoring.json"
		"$<TARGET_FILE_DIR:${BIN_NAME}>"
	VERBATIM)
