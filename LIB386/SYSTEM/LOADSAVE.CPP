//──────────────────────────────────────────────────────────────────────────
#include <SYSTEM/LOADSAVE.H>

#include <SYSTEM/ADELINE.H>
#include <SYSTEM/FILES.H>
#include <SYSTEM/LOGPRINT.H>

#include <SYSTEM/LIMITS.H>

#include <stdlib.h>
#include <limits.h>
#include <string.h>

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
/* Interruption-safe whole-file write: temp + fsync + atomic rename
   (WriteFileAtomic), so a kill mid-save never leaves the destination
   truncated -- it holds either the old complete content or the new complete
   content. Near the path-length limit the temp suffix ".tmp.<pid>.<n>" cannot
   fit the atomic writer's path buffer; fall back to a direct write there
   rather than failing a path the filesystem itself accepts. Returns 1 on a
   fully-written save, 0 on failure (atomic path: destination untouched). */
U32 Save(char *name, void *buffer, U32 size) {
    /* Headroom for ".tmp." + pid + "." + counter appended by the atomic writer. */
    enum { SAVE_ATOMIC_SUFFIX_HEADROOM = 24 };

    if (strlen(name) + SAVE_ATOMIC_SUFFIX_HEADROOM >= ADELINE_MAX_PATH) {
        S32 handle;
        U32 written = 0;

        handle = OpenWrite(name);
        if (handle) {
            written = Write(handle, buffer, size);
            Close(handle);
        }
        if (written != size) {
            LogPrintf("Warning: Unable to save game to file '%s'\n", name);
            return 0;
        }
        return 1;
    }

    if (!WriteFileAtomic(name, buffer, size)) {
        LogPrintf("Warning: Unable to save game to file '%s'\n", name);
        return 0;
    }

    return 1;
}

//──────────────────────────────────────────────────────────────────────────
