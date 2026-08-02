add_executable(test_frame_limit test_frame_limit.cpp
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FRAME_LIMIT.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/WINDOW.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FOCUS_AUDIO.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/ANDROID.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOG.CPP)

target_include_directories(test_frame_limit PRIVATE
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

target_compile_definitions(test_frame_limit PRIVATE
    LBA2_FRAME_LIMIT_TEST
    LBA_LOG_NO_SDL
)

target_link_libraries(test_frame_limit PRIVATE ${LBA2_SDL3_TARGET})

set_target_properties(test_frame_limit PROPERTIES CXX_STANDARD 11)

add_test(NAME test_frame_limit COMMAND test_frame_limit)

register_host_test(test_frame_limit)
