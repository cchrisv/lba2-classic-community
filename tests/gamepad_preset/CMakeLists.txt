add_executable(test_gamepad_preset test_gamepad_preset.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/GAMEPAD_PRESET.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/DEFFILE.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FILES.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/DISCIMG.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/ISO9660.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOADSAVE.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOGPRINT.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOG.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/ITOA.CPP)

target_include_directories(test_gamepad_preset PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

target_compile_definitions(test_gamepad_preset PRIVATE
    LBA2_DEFFILE_TEST
    LBA_LOG_NO_SDL
)

target_link_libraries(test_gamepad_preset PRIVATE ${LBA2_SDL3_TARGET})

set_target_properties(test_gamepad_preset PROPERTIES CXX_STANDARD 11)

add_test(NAME test_gamepad_preset COMMAND test_gamepad_preset)

register_host_test(test_gamepad_preset)
