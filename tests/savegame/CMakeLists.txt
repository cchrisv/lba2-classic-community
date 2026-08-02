add_executable(test_savegame_load_bounds test_load_bounds.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/SAVEGAME_LOAD_BOUNDS.CPP)

target_include_directories(test_savegame_load_bounds PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

set_target_properties(test_savegame_load_bounds PROPERTIES CXX_STANDARD 11)

add_test(NAME test_savegame_load_bounds COMMAND test_savegame_load_bounds)

register_host_test(test_savegame_load_bounds)

add_executable(test_save_name_validation test_save_name_validation.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/SAVENAME_VALIDATION.CPP)

target_include_directories(test_save_name_validation PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

set_target_properties(test_save_name_validation PROPERTIES CXX_STANDARD 11)

add_test(NAME test_save_name_validation COMMAND test_save_name_validation)

register_host_test(test_save_name_validation)

add_executable(test_lifecycle_save test_lifecycle_save.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/LIFECYCLE_SAVE.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/EVENTS.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/WINDOW.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FOCUS_AUDIO.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FRAME_LIMIT.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/FILES.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/DISCIMG.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/ISO9660.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOADSAVE.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOGPRINT.CPP
    ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/LOG.CPP)

target_include_directories(test_lifecycle_save PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

target_compile_definitions(test_lifecycle_save PRIVATE
    LBA2_LIFECYCLE_TEST
    LBA2_ATOMIC_WRITE_TEST
    LBA2_WINDOW_QUIT_TEST
    LBA_LOG_NO_SDL
)

target_link_libraries(test_lifecycle_save PRIVATE ${LBA2_SDL3_TARGET})

set_target_properties(test_lifecycle_save PROPERTIES CXX_STANDARD 11)

add_test(NAME test_lifecycle_save COMMAND test_lifecycle_save)

register_host_test(test_lifecycle_save)
