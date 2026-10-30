cmake_minimum_required(VERSION 3.18)

# Needs ONNX Runtime (ThirdParty/onnxruntime)
if(NOT LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	return()
endif()

# The whole C++ pipeline (recognizer -> espeak-ng -> scorer) on recorded WAV files, compared
# with the reference Python pipeline by pipeline_check.py / pipeline_check.bat in this folder.
set(BIN_NAME PipelineCheck)

add_executable(${BIN_NAME} PipelineCheck.cpp)
target_include_directories(${BIN_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)
target_link_libraries(${BIN_NAME} PRIVATE AsrLib PhoneticsLib ScoringLib)
# default model folder when run without arguments: <source>/models/wav2vec2-phoneme
target_compile_definitions(${BIN_NAME} PRIVATE LANGUAGETRAINER_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(WIN32)
	target_link_libraries(${BIN_NAME} PRIVATE shell32)
endif()
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
languagetrainer_deploy_onnxruntime(${BIN_NAME})
languagetrainer_deploy_espeak(${BIN_NAME})
