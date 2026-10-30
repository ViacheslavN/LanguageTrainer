cmake_minimum_required(VERSION 3.17)

# Proves the C++ phonemizer gives the calibrated reference phones:
#   PhonemizerParityTest [golden.json] [--espeak <dir>]
# The golden_*.json files (made by make_golden.py with the phonemizer package and
# espeak-ng 1.52.0) are copied next to the executable together with espeak-ng.
set(BIN_NAME PhonemizerParityTest)

set(SOURCE_FILES
		PhonemizerParityTest.cpp
)

add_executable(${BIN_NAME} ${SOURCE_FILES})
target_include_directories(${BIN_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)
target_link_libraries(${BIN_NAME} PRIVATE PhoneticsLib)
if(WIN32)
	target_link_libraries(${BIN_NAME} PRIVATE shell32)
endif()
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /utf-8)
endif()
add_custom_command(TARGET ${BIN_NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_en-us.json"
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_stress_en-us.json"
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_es.json"
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_de.json"
		"$<TARGET_FILE_DIR:${BIN_NAME}>"
	VERBATIM)
languagetrainer_deploy_espeak(${BIN_NAME})
