//──────────────────────────────────────────────────────────────────────────
#include <SYSTEM/LOADSAVE.H>

#include <SYSTEM/ADELINE.H>
#include <SYSTEM/FILES.H>
#include <SYSTEM/LOGPRINT.H>

#include <stdlib.h>
#include <limits.h>

//──────────────────────────────────────────────────────────────────────────
U32 Load(char *name, void *buffer) {
    S32 handle;
    U32 size;

    size = FileSize(name);
    if (!size)
        return 0;

    handle = OpenRead(name);
    if (handle) {
        size = Read(handle, buffer, size);
        Close(handle);
        return size;
    }
    return 0;
}
//──────────────────────────────────────────────────────────────────────────
S32 LoadSize(char *name, void *buffer, S32 size) {
    S32 handle;
    S32 maxsize, sizeread, sizetoread;

    maxsize = FileSize(name);
    if (!maxsize)
        return (0);

    handle = OpenRead(name);
    if (handle) {
        sizetoread = ade_min(maxsize, size);
        sizeread = Read(handle, buffer, sizetoread);
        Close(handle);
        if (sizeread < sizetoread) {
            if (sizeread < maxsize) {
                // error reading
                sizeread = (S32)INT_MIN; /* min 32-bit int; avoid LONG_MIN on LP64 */
            }
        } else {
            if (maxsize > size) {
                // file too large by...
                sizeread -= maxsize;
            }
        }
        return (sizeread);
    }
    return (0);
}
//──────────────────────────────────────────────────────────────────────────
U32 Save(char *name, void *buffer, U32 size) {
    // Crash-safe: write to a temp file, fsync, then atomically rename over the
    // destination (WriteFileAtomic). A kill or power loss mid-save can no
    // longer truncate the previous save -- the destination either keeps its
    // old complete content or holds the new complete content, never a partial.
    // The config writer already worked this way (DEFFILE.CPP); game saves and
    // screenshots went through a direct OpenWrite and could be lost. Same
    // 1/0 return contract as before.
    if (!WriteFileAtomic(name, buffer, size)) {
        LogPrintf("Warning: Unable to save game to file '%s'\n", name);
        return 0;
    }

    return 1;
}

//──────────────────────────────────────────────────────────────────────────
