add_executable(test_save_names test_save_names.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/SAVE_NAMES.CPP)

target_include_directories(test_save_names PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

set_target_properties(test_save_names PROPERTIES CXX_STANDARD 11)

add_test(NAME test_save_names COMMAND test_save_names)

register_host_test(test_save_names)
