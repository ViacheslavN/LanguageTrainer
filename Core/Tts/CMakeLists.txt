cmake_minimum_required(VERSION 3.18)

# TtsLib: text -> speech.
#   English/   Kokoro's English text front end: a C++ port of misaki's G2P (Apache-2.0) with
#              spaCy's tokenizer data (MIT) and our espeak-ng as its fallback
#   Kokoro*    Kokoro-82M on ONNX Runtime (only when OnnxLib found ONNX Runtime)
#
# Running needs misaki's dictionaries next to the exe: languagetrainer_deploy_misaki(<target>)
# copies ThirdParty/misaki (us_/gb_ gold and silver JSON, 12 MB) to <exe dir>/misaki-data.
set(LIB_NAME TtsLib)

set(SOURCES
		SpeechSynthesizer.h
		English/EnglishText.h
		English/EnglishText.cpp
		English/EnglishTables.h
		English/EnglishTextTables.inc
		English/SpacyTokenizer.h
		English/SpacyTokenizer.cpp
		English/NumberWords.h
		English/NumberWords.cpp
		English/MisakiG2P.h
		English/MisakiG2P.cpp
		English/MisakiTokens.cpp
		English/EspeakFallback.h
		English/EspeakFallback.cpp
		English/KokoroText.h
		English/KokoroText.cpp
)
if(LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	list(APPEND SOURCES
			KokoroSynthesizer.h
			KokoroSynthesizer.cpp
	)
endif()

add_library(${LIB_NAME} STATIC ${SOURCES})
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_include_directories(${LIB_NAME} PRIVATE ${PROJECT_SOURCE_DIR}/ThirdParty)   # nlohmann/json.hpp
target_link_libraries(${LIB_NAME} PUBLIC PhoneticsLib AudioLib CoreCommonLib CommonLib)
if(LANGUAGETRAINER_HAVE_ONNXRUNTIME)
	target_link_libraries(${LIB_NAME} PUBLIC OnnxLib)
endif()
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8 /bigobj)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()

set(LANGUAGETRAINER_MISAKI_DIR "${PROJECT_SOURCE_DIR}/ThirdParty/misaki" CACHE INTERNAL "")

# Copies misaki's dictionaries to <exe dir>/misaki-data after each build.
function(languagetrainer_deploy_misaki target)
	if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.26)
		set(_copy_dir copy_directory_if_different)
	else()
		set(_copy_dir copy_directory)
	endif()
	add_custom_command(TARGET ${target} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E ${_copy_dir} "${LANGUAGETRAINER_MISAKI_DIR}" "$<TARGET_FILE_DIR:${target}>/misaki-data"
		VERBATIM)
endfunction()
