add_executable(test_touch_overlay_mask
    test_touch_overlay_mask.cpp
    ${CMAKE_SOURCE_DIR}/SOURCES/TOUCH_OVERLAY_DRAW.CPP
    ${CMAKE_SOURCE_DIR}/SOURCES/GPU_OVERLAY_LUT.CPP
    ${CMAKE_SOURCE_DIR}/SOURCES/GPU_OVERLAY_BLEND.CPP
)

target_include_directories(test_touch_overlay_mask PRIVATE
    ${CMAKE_SOURCE_DIR}/SOURCES
    ${CMAKE_SOURCE_DIR}/LIB386/H
)

# For SDL3's scancode constants, which KEYBOARD_KEYS.H exposes.
target_link_libraries(test_touch_overlay_mask PRIVATE SDL3::SDL3)

set_target_properties(test_touch_overlay_mask PROPERTIES CXX_STANDARD 11)

add_test(NAME test_touch_overlay_mask COMMAND test_touch_overlay_mask)

register_host_test(test_touch_overlay_mask)
