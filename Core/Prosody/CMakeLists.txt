cmake_minimum_required(VERSION 3.17)

# ProsodyLib: pitch (pYIN) and energy contours, you vs reference.
# Interfaces only for now (INTERFACE library); becomes STATIC with the first implementation.
add_library(ProsodyLib INTERFACE)
target_include_directories(ProsodyLib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(ProsodyLib INTERFACE AudioLib)
