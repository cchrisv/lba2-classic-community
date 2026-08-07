# General sources
set(SOURCES_FILES CLIP.CPP DIRTYBOX.CPP GPRINTF.CPP GRAPH.CPP INITMODE.CPP PLOT.CPP RECT.CPP SCREEN.CPP
        SCREENXY.CPP SDL.CPP STAGING_BUFFER.CPP)

# set(SOURCES_FILES_ASM AFFSTR.ASM BLITBOXF.ASM BOX.ASM CALCMASK.ASM CLIP.ASM CLRBOXF.ASM COPYMASK.ASM
#         CPYBLOCI.ASM CPYBLOCK.ASM FONT.ASM GRAPH.ASM MASK.ASM RESBLOCK.ASM SAVBLOCK.ASM SCALEBOX.ASM SCALESPI.ASM
#         SCALESPT.ASM)
set(SOURCES_FILES_ASM AFFSTR.CPP BLITBOXF.CPP BOX.CPP CALCMASK.CPP CLIP.CPP CLRBOXF.CPP COPYMASK.CPP
        CPYBLOCI.CPP CPYBLOCK.CPP FONT.CPP GRAPH.CPP MASK.CPP RESBLOCK.CPP SAVBLOCK.CPP SCALEBOX.CPP SCALESPI.CPP
        SCALESPT.CPP)

add_library(svg ${SOURCES_FILES} ${SOURCES_FILES_ASM})
# gpupresent is a link-time sibling, not a dependency: SDL.CPP calls into it
# but LIB386/GL calls back into WINDOW.CPP, so the two are resolved together at
# the executable rather than layered.
target_link_libraries(svg PUBLIC sys ${LBA2_SDL3_TARGET})
target_compile_definitions(svg PRIVATE SDL_DISABLE_OLD_NAMES)
if(GPURENDERER)
    target_compile_definitions(svg PRIVATE USE_GPURENDERER)
endif()

# Configure all ASM files to be recognized as such (workaround for bug where .ASM uppercase extension is not recognized)
# foreach (FILE_ASM IN LISTS SOURCES_FILES_ASM)
#   set_source_files_properties(${FILE_ASM} PROPERTIES LANGUAGE ASM_MASM)
# endforeach ()
