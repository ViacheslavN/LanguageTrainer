cmake_minimum_required(VERSION 3.17)

# CoreCommonLib: types shared by every Core module (language profiles, cancellation,
# progress, UTF-8 text helpers). Header-only for now.
add_library(CoreCommonLib INTERFACE)
target_include_directories(CoreCommonLib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
