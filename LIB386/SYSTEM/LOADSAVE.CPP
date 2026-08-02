//──────────────────────────────────────────────────────────────────────────
#include <SYSTEM/LOADSAVE.H>

#include <SYSTEM/ADELINE.H>
#include <SYSTEM/FILES.H>
#include <SYSTEM/LOG.H>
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
   content. Returns 1 on a fully-written save, 0 on failure; every failure
   leaves the destination untouched. */
static S32 s_saveWriteInProgress = FALSE;

S32 Save_IsInProgress(void) {
    return s_saveWriteInProgress;
}

U32 Save(char *name, void *buffer, U32 size) {
    U32 saved;

    if (s_saveWriteInProgress) {
        Log_Warn("save: rejected overlapping commit for '%s'", name);
        return 0;
    }
    s_saveWriteInProgress = TRUE;

    saved = WriteFileAtomic(name, buffer, size);
    s_saveWriteInProgress = FALSE;
    if (!saved) {
        LogPrintf("Warning: Unable to save game to file '%s'\n", name);
        return 0;
    }

    return 1;
}

//──────────────────────────────────────────────────────────────────────────
