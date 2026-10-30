cmake_minimum_required(VERSION 3.17)

# WTL/ATL GUI: Windows with MSVC only (ATL comes with Visual Studio's "C++ ATL" component).
if(NOT MSVC)
	return()
endif()

# WTL test application: main window + Tools > Settings (audio devices, level meter,
# test sound, test recording, phrase recording + speech recognition),
# Practice > Practice... (the practice loop of Core/Session) and
# Models > Download models... (install / convert models).
set(BIN_NAME TestAppWTL)

set(SOURCE_FILES
		stdafx.h
		resource.h
		TestAppWTL.cpp
		TestAppWTL.rc
		MainFrame.h
		AudioSettingsDlg.h
		AudioSettings.h
		AudioSettings.cpp
		AudioTestController.h
		AudioTestController.cpp
		RecognitionController.h
		RecognitionController.cpp
		TtsController.h
		TtsController.cpp
		PracticeDlg.h
		ModelsDlg.h
		ModelInstallController.h
		ModelInstallController.cpp
)

add_executable(${BIN_NAME} WIN32 ${SOURCE_FILES})

# WTL 9.0 headers from ThirdParty/WTL (also used by the .rc for atlres.h)
target_include_directories(${BIN_NAME} PRIVATE
		${CMAKE_CURRENT_SOURCE_DIR}
		${PROJECT_SOURCE_DIR}/ThirdParty/WTL
)

target_link_libraries(${BIN_NAME} PRIVATE AudioLib AsrLib DownloaderLib PhoneticsLib ScoringLib TtsLib LlmLib SessionLib comctl32)
# defaults of the Models dialog: <source>/models, <source>/tools/export_wav2vec2.py
target_compile_definitions(${BIN_NAME} PRIVATE
		LANGUAGETRAINER_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
		LANGUAGETRAINER_TOOLS_DIR="${PROJECT_SOURCE_DIR}/tools")
target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)

# onnxruntime.dll next to the exe (System32 has an older one)
languagetrainer_deploy_onnxruntime(${BIN_NAME})
# espeak-ng.dll + espeak-ng-data next to the exe (expected phones of the phrase)
languagetrainer_deploy_espeak(${BIN_NAME})
# misaki's dictionaries (Kokoro's English text front end) to <exe dir>\misaki-data
languagetrainer_deploy_misaki(${BIN_NAME})
