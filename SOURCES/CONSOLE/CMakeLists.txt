# The panel's darken op indexes the same table the GPU shader does, so the
# console library carries the table with it -- tests/console links `console`
# alone. Neither of these two files pulls in anything further, which is the
# reason the blend registry lives in the dependency-free module.
add_library(console CONSOLE.CPP CONSOLE_PANEL.CPP CONSOLE_STATE.CPP CONSOLE_GIVE.CPP
  ${CMAKE_CURRENT_SOURCE_DIR}/../GPU_OVERLAY_LUT.CPP
  ${CMAKE_CURRENT_SOURCE_DIR}/../GPU_OVERLAY_BLEND.CPP)
target_include_directories(console PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/..
  ${CMAKE_SOURCE_DIR}/LIB386/H
)
target_link_libraries(console PRIVATE SDL3::SDL3)
target_compile_definitions(console PRIVATE ONE_GAME_DIRECTORY LBA_GAME CDROM SDL_DISABLE_OLD_NAMES)
