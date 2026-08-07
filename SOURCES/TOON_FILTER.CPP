#include "TOON_FILTER.H"

#include "C_EXTERN.H"

#include <GL/GPU_PRESENT.H>
#include <POLYGON/POLY.H>
#include <SVGA/SCREEN.H>
#include <SYSTEM/GPU_PRESENT_STATE.H>
#include <SYSTEM/LOG.H>

#include <stddef.h>

/* This frame's Z-buffer, or nothing.
 *
 * THREE CONDITIONS, and each one is a real failure mode rather than defensive
 * padding:
 *
 *   CubeMode      indoors this memory is not a Z-buffer at all: MEM.CPP points
 *                 `BufCube` and `BufferBrick` at the same slab (see the note by
 *                 MEM_PTR_ZBUFFER), so an interior fills it with cube and brick
 *                 data. Reading it as depth would not outline a stale scene, it
 *                 would outline the bit pattern of the level's geometry tables.
 *   PtrZBuffer    published by the single MainBuffer allocation, and null before
 *                 that has happened.
 *   the size      Mem_ConfigureScreenBuffers sizes the slab as
 *                 ModeDesiredX*ModeDesiredY*2 (and InitBufferCube may grow it
 *                 further for a large interior cube), and Res_Switch redoes both
 *                 on a resolution change. So a frame whose size matches those
 *                 globals is guaranteed to fit; a frame that does not match means
 *                 the presenter and the allocation disagree, and reading
 *                 fbW*fbH*2 bytes could run off the end. Colour edges are a
 *                 look; that would be a crash. */
static S32 ToonFilter_GetDepth(U32 fbW, U32 fbH, T_GpuDepthFrame *out) {
    if (out == NULL)
        return 0;
    if (CubeMode != CUBE_EXTERIEUR)
        return 0;
    if (PtrZBuffer == NULL)
        return 0;
    if (fbW != ModeDesiredX || fbH != ModeDesiredY)
        return 0;

    out->z = PtrZBuffer;
    out->w = fbW;
    out->h = fbH;
    return 1;
}

void ToonFilter_Register(void) {
    GpuPresent_SetDepthProvider(ToonFilter_GetDepth);
}

S32 ToonFilter_Set(S32 on) {
    char why[192];

    why[0] = '\0';
    if (GpuPresent_SetToonFilter(on, why, sizeof(why)) == (on ? 1 : 0))
        return on ? 1 : 0;

    /* Only reachable when switching ON failed to allocate. The player asked for
       a look and did not get it, so say so once, here, rather than leaving them
       to wonder why the menu row bounced back. */
    Log_Warn("The toon filter could not be enabled; leaving it off.%s%s", why[0] ? "\n\t" : "",
             why);
    return GpuPresent_ToonFilterEnabled();
}

S32 ToonFilter_IsOn(void) {
    return GpuPresent_ToonFilterEnabled();
}

S32 ToonFilter_IsAvailable(void) {
    return GpuPresent_IsGpuPresenting(GpuPresent_Current()) ? 1 : 0;
}

void ToonFilter_ApplyConfig(S32 on) {
    /* Deliberately the same path, and the same warning, as the menu row. The
       filter is on unless the player says otherwise, so this call is the one
       every player makes at boot -- if a driver cannot compile the pass, the
       reason belongs in the log rather than nowhere. Software present mode is
       not such a failure: the presenter is not up, so the request is merely
       remembered and this reports nothing. */
    (void)ToonFilter_Set(on ? 1 : 0);
}
