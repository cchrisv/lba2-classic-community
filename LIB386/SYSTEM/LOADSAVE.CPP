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
   content. Returns 1 on a fully-written save, 0 on failure (atomic path:
   destination untouched).

   Path-length exception: the atomic writer appends ".tmp.<pid>.<counter>" and
   refuses paths whose temp name would not fit ADELINE_MAX_PATH. A destination
   that long is still a valid path the filesystem accepts, so rather than
   refuse to save at all it is written directly -- with a warning, because that
   write is NOT interruption-safe (a kill mid-write can truncate the
   destination). The threshold matches the writer exactly, so no path that
   could have been written atomically takes this route. */
U32 Save(char *name, void *buffer, U32 size) {
    /* ".tmp." (5) + pid (11: "-" + 10 digits) + "." (1) + counter (11) + NUL. */
    enum { SAVE_ATOMIC_SUFFIX_MAX = 5 + 11 + 1 + 11 };

    if (strlen(name) + SAVE_ATOMIC_SUFFIX_MAX >= ADELINE_MAX_PATH) {
        Log_Warn("save: path too long for a crash-safe write; writing '%s' directly "
                 "(a kill mid-write can truncate it)", name);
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
