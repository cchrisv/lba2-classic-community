add_executable(test_frame_limit test_frame_limit.cpp
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FRAME_LIMIT.CPP)

target_include_directories(test_frame_limit PRIVATE
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

set_target_properties(test_frame_limit PROPERTIES CXX_STANDARD 11)

add_test(NAME test_frame_limit COMMAND test_frame_limit)

register_host_test(test_frame_limit)
