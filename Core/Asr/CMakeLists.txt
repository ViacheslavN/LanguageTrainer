cmake_minimum_required(VERSION 3.17)

# AsrLib: speech -> phones (wav2vec2 exported to ONNX by tools/export_wav2vec2.py,
# run on ONNX Runtime through OnnxLib). Without ONNX Runtime only the interfaces
# and the CTC decoder are built.
set(LIB_NAME AsrLib)

set(SOURCES
		PhonemeRecognizer.h
		CtcDecoder.h
		CtcDecoder.cpp
)
if(LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	list(APPEND SOURCES
			OnnxPhonemeRecognizer.h
			OnnxPhonemeRecognizer.cpp
			OnnxPhonemeRecognizerFactory.h
			OnnxPhonemeRecognizerFactory.cpp
	)
endif()

add_library(${LIB_NAME} STATIC ${SOURCES})
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_include_directories(${LIB_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)   # nlohmann/json.hpp
target_link_libraries(${LIB_NAME} PUBLIC CoreCommonLib)
if(LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	target_link_libraries(${LIB_NAME} PUBLIC OnnxLib)
endif()
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
