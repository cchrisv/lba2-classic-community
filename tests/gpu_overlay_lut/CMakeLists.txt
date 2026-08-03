add_executable(test_gpu_overlay_lut
    test_gpu_overlay_lut.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/GPU_OVERLAY_LUT.CPP
    ${CMAKE_SOURCE_DIR}/SOURCES/GPU_OVERLAY_BLEND.CPP
    ${CMAKE_SOURCE_DIR}/SOURCES/TOUCH_OVERLAY_DRAW.CPP
)

target_include_directories(test_gpu_overlay_lut PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

# TOUCH_OVERLAY_DRAW.CPP reads the shared 8x8 font; the test supplies its own
# (see test_touch_overlay_mask for why a synthetic one is the better oracle),
# but it still needs SDL3's scancode constants from KEYBOARD_KEYS.H.
target_link_libraries(test_gpu_overlay_lut PRIVATE SDL3::SDL3)

set_target_properties(test_gpu_overlay_lut PROPERTIES CXX_STANDARD 11)

add_test(NAME test_gpu_overlay_lut COMMAND test_gpu_overlay_lut)

register_host_test(test_gpu_overlay_lut)
