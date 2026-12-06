cmake_minimum_required(VERSION 3.17)

# The application context with fake devices, model store and models: the settings file,
# shared model loading, language switches, and a practice session built from it.
set(BIN_NAME AppContextTest)

add_executable(${BIN_NAME} AppContextTest.cpp)
target_link_libraries(${BIN_NAME} PRIVATE AppLib)
if(MSVC)
	target_compile_options(${BIN_NAME} PRIVATE /W4 /utf-8)
endif()
