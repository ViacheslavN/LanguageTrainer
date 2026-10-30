cmake_minimum_required(VERSION 3.17)

# OnnxLib: thin C++ wrapper over ONNX Runtime (one process-wide environment, sessions
# with explicit threading, errors as CommonLib::CExcBase). Used by AsrLib (wav2vec2)
# and later TtsLib (Kokoro).
#
# ONNX Runtime is the official prebuilt package from
# https://github.com/microsoft/onnxruntime/releases (include/ and lib/), by default in
# ThirdParty/onnxruntime/<platform>. It is a DLL with a C API, so the static CRT of
# this project does not matter.
if(WIN32)
	set(_ORT_DEFAULT_ROOT "${PROJECT_SOURCE_DIR}/ThirdParty/onnxruntime/win-x64")
else()
	set(_ORT_DEFAULT_ROOT "${PROJECT_SOURCE_DIR}/ThirdParty/onnxruntime/linux-x64")
endif()
set(ONNXRUNTIME_ROOT "${_ORT_DEFAULT_ROOT}" CACHE PATH "ONNX Runtime prebuilt package (include/, lib/)")

find_path(ONNXRUNTIME_INCLUDE_DIR onnxruntime_cxx_api.h PATHS "${ONNXRUNTIME_ROOT}/include" NO_DEFAULT_PATH)
find_library(ONNXRUNTIME_LIBRARY onnxruntime PATHS "${ONNXRUNTIME_ROOT}/lib" NO_DEFAULT_PATH)

if(NOT ONNXRUNTIME_INCLUDE_DIR OR NOT ONNXRUNTIME_LIBRARY)
	message(WARNING "OnnxLib: ONNX Runtime not found in ${ONNXRUNTIME_ROOT} - speech recognition is disabled. "
		"Unpack onnxruntime-<platform>-<version> there or set ONNXRUNTIME_ROOT.")
	set(LANGUAGETRAINER_HAVE_ONNXRUNTIME OFF PARENT_SCOPE)
	# Keeps languagetrainer_deploy_onnxruntime() callable when ONNX Runtime is missing.
	function(languagetrainer_deploy_onnxruntime target)
	endfunction()
	return()
endif()

message(STATUS "OnnxLib: ONNX Runtime from ${ONNXRUNTIME_ROOT}")
set(LANGUAGETRAINER_HAVE_ONNXRUNTIME ON PARENT_SCOPE)

add_library(onnxruntime_imported SHARED IMPORTED GLOBAL)
if(WIN32)
	set_target_properties(onnxruntime_imported PROPERTIES
		IMPORTED_IMPLIB "${ONNXRUNTIME_LIBRARY}"
		IMPORTED_LOCATION "${ONNXRUNTIME_ROOT}/lib/onnxruntime.dll")
else()
	set_target_properties(onnxruntime_imported PROPERTIES IMPORTED_LOCATION "${ONNXRUNTIME_LIBRARY}")
endif()
set_target_properties(onnxruntime_imported PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${ONNXRUNTIME_INCLUDE_DIR}")

set(LIB_NAME OnnxLib)
add_library(${LIB_NAME} STATIC
		OnnxSession.h
		OnnxSession.cpp
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(${LIB_NAME} PUBLIC onnxruntime_imported CommonLib)
target_compile_definitions(${LIB_NAME} PUBLIC LANGUAGETRAINER_HAVE_ONNXRUNTIME)
if(WIN32)
	target_compile_definitions(${LIB_NAME} PUBLIC UNICODE _UNICODE)
endif()
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()

# Copies onnxruntime.dll next to an executable after each build (Windows); the exe
# directory is searched before System32, which has an older onnxruntime.dll of its own.
function(languagetrainer_deploy_onnxruntime target)
	if(WIN32)
		add_custom_command(TARGET ${target} POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
				"${ONNXRUNTIME_ROOT}/lib/onnxruntime.dll"
				"${ONNXRUNTIME_ROOT}/lib/onnxruntime_providers_shared.dll"
				"$<TARGET_FILE_DIR:${target}>"
			VERBATIM)
	endif()
endfunction()
