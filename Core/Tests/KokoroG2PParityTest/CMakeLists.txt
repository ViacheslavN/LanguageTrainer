cmake_minimum_required(VERSION 3.18)

# Proves the C++ port of misaki's English G2P (Core/Tts/English) gives misaki's phonemes:
#   KokoroG2PParityTest [golden.json ...]
# golden_g2p*.json (corpus, and fuzz + prose) are made by make_golden.py with misaki 0.7.4; espeak-ng and misaki's
# dictionaries are copied next to the executable.
set(BIN_NAME KokoroG2PParityTest)

add_executable(${BIN_NAME} KokoroG2PParityTest.cpp)
target_include_directories(${BIN_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)
target_link_libraries(${BIN_NAME} PRIVATE TtsLib)
if(WIN32)
	target_link_libraries(${BIN_NAME} PRIVATE shell32)
endif()
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
add_custom_command(TARGET ${BIN_NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/golden_g2p.json"
		"${CMAKE_CURRENT_SOURCE_DIR}/golden_g2p_fuzz.json" "$<TARGET_FILE_DIR:${BIN_NAME}>"
	VERBATIM)
languagetrainer_deploy_espeak(${BIN_NAME})
languagetrainer_deploy_misaki(${BIN_NAME})
