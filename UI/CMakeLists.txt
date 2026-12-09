cmake_minimum_required(VERSION 3.21)

# UI: the Qt 6 desktop application (Widgets), linked statically.
#
# Qt comes from the same vcpkg as the rest of the project (triplet x64-windows-static:
# static libraries, static CRT):
#     vcpkg install qtbase:x64-windows-static qtsvg:x64-windows-static
# Without Qt the UI is skipped and Core builds as before.
#
#   UiCoreLib        the Qt-free side of the UI: everything that includes Core headers
#   LanguageTrainer  the application (Qt only; talks to Core through UiCoreLib)
#
# The split keeps Qt's compile options (/permissive-, NOMINMAX, UNICODE) away from the
# Core and CommonLib headers, which rely on the <windows.h> min/max macros.

find_package(Qt6 6.4 QUIET COMPONENTS Widgets)
if(NOT Qt6_FOUND)
	message(WARNING "UI: Qt 6 was not found - the application is skipped. Install it into the vcpkg "
		"this build uses (CMAKE_TOOLCHAIN_FILE): vcpkg install qtbase:x64-windows-static qtsvg:x64-windows-static")
	return()
endif()
message(STATUS "UI: Qt ${Qt6_VERSION} from ${Qt6_DIR}")

# ---- the Qt-free bridge to Core (created before Qt's project setup: no moc here) ----
add_library(UiCoreLib STATIC
		CoreBridge.h
		CoreBridge.cpp
		PracticeBridge.h
		PracticeBridge.cpp
		DictationBridge.cpp
		RetellingBridge.cpp
)
target_include_directories(UiCoreLib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(UiCoreLib PRIVATE AppLib)
# Models that are converted from their originals need tools/export_wav2vec2.py: a build from
# the source tree uses the scripts where they are.
target_compile_definitions(UiCoreLib PRIVATE LANGUAGETRAINER_TOOLS_DIR="${PROJECT_SOURCE_DIR}/tools")
if(MSVC)
	target_compile_options(UiCoreLib PRIVATE /W4 /utf-8)
else()
	target_compile_options(UiCoreLib PRIVATE -Wall -Wextra)
endif()

# ---- the application ---------------------------------------------------------------
qt_standard_project_setup()   # AUTOMOC, AUTOUIC, install directories

set(BIN_NAME LanguageTrainerApp)

qt_add_executable(${BIN_NAME} WIN32
		main.cpp
		MainWindow.h
		MainWindow.cpp
		DeviceSettingsDialog.h
		DeviceSettingsDialog.cpp
		ModelSettingsDialog.h
		ModelSettingsDialog.cpp
		ListenRepeatView.h
		ListenRepeatView.cpp
		DictationView.h
		DictationView.cpp
		RetellingView.h
		RetellingView.cpp
)
set_target_properties(${BIN_NAME} PROPERTIES OUTPUT_NAME LanguageTrainer)
target_link_libraries(${BIN_NAME} PRIVATE Qt6::Widgets UiCoreLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${BIN_NAME} PRIVATE -Wall -Wextra)
endif()

# What Core needs next to the exe at run time (the same helpers the test apps use):
# onnxruntime.dll, espeak-ng with its data, misaki's dictionaries.
if(COMMAND languagetrainer_deploy_onnxruntime)
	languagetrainer_deploy_onnxruntime(${BIN_NAME})
endif()
if(COMMAND languagetrainer_deploy_espeak)
	languagetrainer_deploy_espeak(${BIN_NAME})
endif()
if(COMMAND languagetrainer_deploy_misaki)
	languagetrainer_deploy_misaki(${BIN_NAME})
endif()
