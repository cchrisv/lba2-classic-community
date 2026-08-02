add_executable(test_focus_audio test_focus_audio.cpp
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FOCUS_AUDIO.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FRAME_LIMIT.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/WINDOW.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/ANDROID.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOG.CPP)

target_include_directories(test_focus_audio PRIVATE
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

target_compile_definitions(test_focus_audio PRIVATE
    LBA2_WINDOW_FOCUS_TEST
    LBA_LOG_NO_SDL
)

target_link_libraries(test_focus_audio PRIVATE ${LBA2_SDL3_TARGET})

set_target_properties(test_focus_audio PROPERTIES CXX_STANDARD 11)

add_test(NAME test_focus_audio COMMAND test_focus_audio)

register_host_test(test_focus_audio)
