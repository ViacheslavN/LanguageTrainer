cmake_minimum_required(VERSION 3.17)

# RetellingLib: the Retelling exercise - the learner retells a text in their own words; the
# recording is turned into text (SttLib) and compared with the text: by content coverage
# (key words), and on request by a local language model that writes feedback (LlmLib).
# Checked with fakes by Tests/RetellingTest.
set(LIB_NAME RetellingLib)

add_library(${LIB_NAME} STATIC
		RetellingEvaluator.h
		RetellingEvaluator.cpp
		RetellingFeedback.h
		RetellingFeedback.cpp
		RetellingSession.h
		RetellingSession.cpp
)
target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(${LIB_NAME} PUBLIC AudioLib SttLib LlmLib CoreCommonLib CommonLib)
if(MSVC)
	target_compile_options(${LIB_NAME} PRIVATE /W4 /utf-8)
else()
	target_compile_options(${LIB_NAME} PRIVATE -Wall -Wextra)
endif()
