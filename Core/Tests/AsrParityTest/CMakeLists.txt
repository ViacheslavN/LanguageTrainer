cmake_minimum_required(VERSION 3.17)

# Needs ONNX Runtime (ThirdParty/onnxruntime)
if(NOT LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	return()
endif()

# Proves the C++ recognizer hears what the Python reference hears:
#   AsrParityTest <export dir from tools/export_wav2vec2.py --wav ...>
set(BIN_NAME AsrParityTest)

set(SOURCE_FILES
		AsrParityTest.cpp
)

add_executable(${BIN_NAME} ${SOURCE_FILES})
target_include_directories(${BIN_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)
target_link_libraries(${BIN_NAME} PRIVATE AsrLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /utf-8)
endif()
languagetrainer_deploy_onnxruntime(${BIN_NAME})
