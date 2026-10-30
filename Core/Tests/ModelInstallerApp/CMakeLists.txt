cmake_minimum_required(VERSION 3.17)

# Console front end of DownloaderLib: installs the catalogue's models into a folder
# (ready ONNX files, or the originals converted with Python).
#   ModelInstallerApp <models folder> --python <python.exe> [--seed <HF snapshot>] [--list]
set(BIN_NAME ModelInstallerApp)

set(SOURCE_FILES
		ModelInstallerApp.cpp
)

add_executable(${BIN_NAME} ${SOURCE_FILES})
target_link_libraries(${BIN_NAME} PRIVATE DownloaderLib)
# default for --script: the export script in this source tree
target_compile_definitions(${BIN_NAME} PRIVATE LANGUAGETRAINER_TOOLS_DIR="${PROJECT_SOURCE_DIR}/tools")
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
