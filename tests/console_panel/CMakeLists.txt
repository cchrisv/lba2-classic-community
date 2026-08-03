add_executable(test_console_panel
    test_console_panel.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/CONSOLE/CONSOLE_PANEL.CPP
    ${CMAKE_SOURCE_DIR}/SOURCES/GPU_OVERLAY_LUT.CPP
    ${CMAKE_SOURCE_DIR}/SOURCES/GPU_OVERLAY_BLEND.CPP
)

target_include_directories(test_console_panel PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/SOURCES/CONSOLE
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

set_target_properties(test_console_panel PROPERTIES CXX_STANDARD 11)

add_test(NAME test_console_panel COMMAND test_console_panel)

register_host_test(test_console_panel)
