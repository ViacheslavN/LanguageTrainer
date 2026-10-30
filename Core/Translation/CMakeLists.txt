cmake_minimum_required(VERSION 3.17)

# TranslationLib: offline phrase translation (NLLB-200 via CTranslate2).
# Interfaces only for now (INTERFACE library); becomes STATIC with the first implementation.
add_library(TranslationLib INTERFACE)
target_include_directories(TranslationLib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(TranslationLib INTERFACE CoreCommonLib)
