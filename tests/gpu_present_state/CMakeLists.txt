add_executable(test_gpu_present_state test_gpu_present_state.cpp ${CMAKE_SOURCE_DIR}/LIB386/SYSTEM/GPU_PRESENT_STATE.CPP)
target_include_directories(test_gpu_present_state PRIVATE ${CMAKE_SOURCE_DIR}/SOURCES ${CMAKE_SOURCE_DIR}/LIB386/H)
add_test(NAME gpu_present_state COMMAND test_gpu_present_state)
set_tests_properties(gpu_present_state PROPERTIES LABELS host_quick)
