add_library(gly RENDER_GL.CPP)

target_include_directories(gly PUBLIC ${CMAKE_SOURCE_DIR}/LIB386/H)
target_compile_definitions(gly PRIVATE USE_GPURENDERER)
target_link_libraries(gly PUBLIC sys)

if(ANDROID)
    # The NDK ships the GLES 2.0 headers, but the library still has to be linked
    # explicitly: without it every gl* call resolves to an undefined symbol at
    # link time (ld.lld: undefined symbol: glCreateShader, ...). PUBLIC because
    # gly is static, so the requirement has to reach the final consumer. EGL is
    # deliberately not listed: this file makes no egl* call, and the context is
    # SDL's concern.
    target_link_libraries(gly PUBLIC GLESv2)
else()
    find_package(OpenGL REQUIRED)
    target_link_libraries(gly PUBLIC OpenGL::GL)
endif()
