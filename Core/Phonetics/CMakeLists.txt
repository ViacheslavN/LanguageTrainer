cmake_minimum_required(VERSION 3.18)

# PhoneticsLib: text -> reference phones with espeak-ng, IPA tokenizing and normalization,
# and panphon's articulatory features (PanphonTables.inc, MIT, see PANPHON_LICENSE.txt).
#
# espeak-ng (GPL-3.0) is loaded at run time (LoadLibrary / dlopen), so building needs
# no espeak-ng files; running needs espeak-ng.dll + espeak-ng-data next to the exe.
# languagetrainer_deploy_espeak(<target>) copies them there after each build, from
#   ESPEAK_NG_ROOT     a folder with the library and espeak-ng-data/, or else
#   ESPEAK_NG_ARCHIVE  ThirdParty/espeak-ng/espeak-ng-1.52.0-<platform>.zip, unpacked
#                      into the build folder at configure time.
set(LIB_NAME PhoneticsLib)

add_library(${LIB_NAME} STATIC
		Phonemizer.h
		PhoneInventory.h
		IpaText.h
		IpaText.cpp
		EspeakLibrary.h
		EspeakLibrary.cpp
		EspeakPhonemizer.h
		EspeakPhonemizer.cpp
		FeatureTable.h
		FeatureTable.cpp
		PanphonTables.inc
		PanphonInventory.cpp
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(${LIB_NAME} PUBLIC CoreCommonLib CommonLib)
if(NOT WIN32)
	target_link_libraries(${LIB_NAME} PRIVATE ${CMAKE_DL_LIBS})
endif()
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()

# --- espeak-ng files for running -------------------------------------------
if(WIN32)
	set(_ESPEAK_PLATFORM win-x64)
	set(_ESPEAK_LIBRARY espeak-ng.dll)
else()
	set(_ESPEAK_PLATFORM linux-x64)
	set(_ESPEAK_LIBRARY libespeak-ng.so)
endif()
set(ESPEAK_NG_ROOT "" CACHE PATH "Folder with ${_ESPEAK_LIBRARY} and espeak-ng-data (empty: unpack ESPEAK_NG_ARCHIVE)")
set(ESPEAK_NG_ARCHIVE "${PROJECT_SOURCE_DIR}/ThirdParty/espeak-ng/espeak-ng-1.52.0-${_ESPEAK_PLATFORM}.zip"
	CACHE FILEPATH "espeak-ng archive (library + espeak-ng-data)")

set(_ESPEAK_DIR "")
if(ESPEAK_NG_ROOT AND EXISTS "${ESPEAK_NG_ROOT}/${_ESPEAK_LIBRARY}")
	set(_ESPEAK_DIR "${ESPEAK_NG_ROOT}")
elseif(EXISTS "${ESPEAK_NG_ARCHIVE}")
	get_filename_component(_ESPEAK_NAME "${ESPEAK_NG_ARCHIVE}" NAME_WE)
	set(_ESPEAK_DIR "${CMAKE_BINARY_DIR}/${_ESPEAK_NAME}")
	file(SHA256 "${ESPEAK_NG_ARCHIVE}" _ESPEAK_HASH)
	if(NOT EXISTS "${_ESPEAK_DIR}/.unpacked-${_ESPEAK_HASH}")
		file(REMOVE_RECURSE "${_ESPEAK_DIR}")
		file(ARCHIVE_EXTRACT INPUT "${ESPEAK_NG_ARCHIVE}" DESTINATION "${_ESPEAK_DIR}")
		file(WRITE "${_ESPEAK_DIR}/.unpacked-${_ESPEAK_HASH}" "")
	endif()
endif()

if(_ESPEAK_DIR AND EXISTS "${_ESPEAK_DIR}/${_ESPEAK_LIBRARY}" AND IS_DIRECTORY "${_ESPEAK_DIR}/espeak-ng-data")
	message(STATUS "PhoneticsLib: espeak-ng from ${_ESPEAK_DIR}")
	set(LANGUAGETRAINER_HAVE_ESPEAK ON PARENT_SCOPE)
	set(LANGUAGETRAINER_ESPEAK_DIR "${_ESPEAK_DIR}" CACHE INTERNAL "")
else()
	message(WARNING "PhoneticsLib: no espeak-ng files (${ESPEAK_NG_ARCHIVE} or ESPEAK_NG_ROOT) - "
		"executables will not find espeak-ng at run time")
	set(LANGUAGETRAINER_HAVE_ESPEAK OFF PARENT_SCOPE)
	set(LANGUAGETRAINER_ESPEAK_DIR "" CACHE INTERNAL "")
endif()

# Copies the espeak-ng library and espeak-ng-data next to an executable after each build
# (skipping files that did not change).
function(languagetrainer_deploy_espeak target)
	if(NOT LANGUAGETRAINER_ESPEAK_DIR)
		return()
	endif()
	if(WIN32)
		set(_library espeak-ng.dll)
	else()
		set(_library libespeak-ng.so)
	endif()
	if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.26)
		set(_copy_dir copy_directory_if_different)
	else()
		set(_copy_dir copy_directory)
	endif()
	add_custom_command(TARGET ${target} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${LANGUAGETRAINER_ESPEAK_DIR}/${_library}" "$<TARGET_FILE_DIR:${target}>"
		COMMAND ${CMAKE_COMMAND} -E ${_copy_dir} "${LANGUAGETRAINER_ESPEAK_DIR}/espeak-ng-data" "$<TARGET_FILE_DIR:${target}>/espeak-ng-data"
		VERBATIM)
endfunction()
