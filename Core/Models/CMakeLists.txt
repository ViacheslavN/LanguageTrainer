cmake_minimum_required(VERSION 3.17)

# ModelsLib: model catalogue, download and verification, hardware probe.
# Interfaces only for now (INTERFACE library); becomes STATIC with the first implementation.
add_library(ModelsLib INTERFACE)
target_include_directories(ModelsLib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(ModelsLib INTERFACE CoreCommonLib)
