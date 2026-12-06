cmake_minimum_required(VERSION 3.17)

# vcpkg: static libraries built with the static CRT (/MT), the same as this project
# (CMAKE_MSVC_RUNTIME_LIBRARY below), so soxr, OpenSSL and the rest link into the exe
# and no DLLs have to be shipped. Read by the vcpkg toolchain, so it must come before
# project(). Override with -DVCPKG_TARGET_TRIPLET=... if needed.
if(CMAKE_HOST_WIN32 AND NOT DEFINED VCPKG_TARGET_TRIPLET)
	set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "vcpkg triplet")
endif()

project(LanguageTrainer CXX C)

# LanguageTrainer: offline pronunciation trainer.
#   CommonLib - shared utilities (copied from GraphEditor)
#   Core      - cross-platform C++ core (Audio, later ASR, TTS, scoring, session)
# Frontends (WPF, Qt, web) are separate projects that talk to Core through its C ABI.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT on MSVC (/MT, /MTd), the same as CommonLib and its Catch2 tests expect.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
	add_compile_options(/MP)
	# No global NOMINMAX or warning level: CommonLib relies on the <windows.h>
	# min/max macros. Strict options are set per Core target instead.
endif()

# CommonLib reads this option for its own Catch2 tests.
option(GRAPHENGINE_BUILD_TESTS "Build CommonLib tests" OFF)

add_subdirectory(CommonLib)
add_subdirectory(Core)

# The Qt 6 desktop application (UI/). Skipped with a warning when Qt is not installed;
# -DLANGUAGETRAINER_BUILD_UI=OFF leaves it out.
option(LANGUAGETRAINER_BUILD_UI "Build the Qt UI" ON)
if(LANGUAGETRAINER_BUILD_UI)
	add_subdirectory(UI)
endif()
