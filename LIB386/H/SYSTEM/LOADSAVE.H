//──────────────────────────────────────────────────────────────────────────
#ifndef LIB_SYSTEM_LOADSAVE
#define LIB_SYSTEM_LOADSAVE

#include <SYSTEM/ADELINE_TYPES.H>

//──────────────────────────────────────────────────────────────────────────
#ifdef __cplusplus
extern "C" {
#endif

//──────────────────────────────────────────────────────────────────────────
extern U32 Load(char *name, void *buffer);

//──────────────────────────────────────────────────────────────────────────
extern S32 LoadSize(char *name, void *buffer, S32 size);

//──────────────────────────────────────────────────────────────────────────
extern U32 Save(char *name, void *buffer, U32 size);

/* True only while Save() owns its atomic file commit. A second save attempt is
   rejected rather than sharing scratch state or claiming a commit it did not
   perform. */
extern S32 Save_IsInProgress(void);

//──────────────────────────────────────────────────────────────────────────
#ifdef __cplusplus
}
#endif

//──────────────────────────────────────────────────────────────────────────
#endif //LIB_SYSTEM_LOADSAVE

//──────────────────────────────────────────────────────────────────────────
