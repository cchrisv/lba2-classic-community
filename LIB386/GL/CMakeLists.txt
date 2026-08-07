# The P3 GPU present path (research/P3-composition-contract-v6.md, design A).
#
# Built unconditionally and inert unless GPU mode is requested at boot: §11.12
# requires AT-4 to keep passing with this compiled in and disabled, which only
# means something if it is always compiled in.
add_library(gpupresent GPU_PRESENT.CPP)

target_include_directories(gpupresent PUBLIC ${CMAKE_SOURCE_DIR}/LIB386/H)
target_link_libraries(gpupresent PUBLIC sys ${LBA2_SDL3_TARGET})
target_compile_definitions(gpupresent PRIVATE SDL_DISABLE_OLD_NAMES)

if(GPURENDERER)
    add_library(gly RENDER_GL.CPP)

    target_include_directories(gly PUBLIC ${CMAKE_SOURCE_DIR}/LIB386/H)
    target_compile_definitions(gly PRIVATE USE_GPURENDERER)
    target_link_libraries(gly PUBLIC sys)
endif()

if(ANDROID)
    # The NDK ships the GLES 2.0 headers, but the library still has to be linked
    # explicitly: without it every gl* call resolves to an undefined symbol at
    # link time (ld.lld: undefined symbol: glCreateShader, ...). PUBLIC because
    # gpupresent is static, so the requirement has to reach the final consumer.
    # EGL is deliberately not listed: this file makes no egl* call, and the
    # context is SDL's concern. (Both points learned the hard way while
    # repairing #457's Android build; see HANDOFF's #457 disposition.)
    target_link_libraries(gpupresent PUBLIC GLESv2)
    if(GPURENDERER)
        target_link_libraries(gly PUBLIC GLESv2)
    endif()
else()
    find_package(OpenGL REQUIRED)
    target_link_libraries(gpupresent PUBLIC OpenGL::GL)
    if(GPURENDERER)
        target_link_libraries(gly PUBLIC OpenGL::GL)
    endif()
endif()
