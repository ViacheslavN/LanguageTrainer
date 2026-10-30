cmake_minimum_required(VERSION 3.18)

# Needs ONNX Runtime (ThirdParty/onnxruntime)
if(NOT LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	return()
endif()

# The Kokoro synthesizer's plumbing with a stand-in model of Kokoro's interface
# (fake_kokoro/onnx/model.onnx, 375 bytes, made by make_fake_model.py): token ids, voice
# style row, speed, chunks, voices, errors. No real model needed.
set(BIN_NAME KokoroSynthesizerTest)

add_executable(${BIN_NAME} KokoroSynthesizerTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE TtsLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
add_custom_command(TARGET ${BIN_NAME} POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/fake_kokoro" "$<TARGET_FILE_DIR:${BIN_NAME}>/fake_kokoro"
	VERBATIM)
languagetrainer_deploy_onnxruntime(${BIN_NAME})
languagetrainer_deploy_espeak(${BIN_NAME})
languagetrainer_deploy_misaki(${BIN_NAME})
