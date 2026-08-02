#ifndef SAVE_NAMES_H
#define SAVE_NAMES_H

#include <SYSTEM/ADELINE_TYPES.H>

#ifdef __cplusplus
extern "C" {
#endif

/* Filename predicates shared by every save-directory scan (menu slot lists,
   console listsaves/listbugs/load, the stale-temp sweep). Pure string tests,
   no I/O, host-tested in tests/save_names.

   Both exist because save names are player-typed and may contain dots
   (MAX_SIZE_PLAYER_NAME allows it), so substring matching on ".LBA" is unsafe:
   the atomic writer's scratch files are "<final>.tmp.<pid>.<counter>", and a
   player name can itself contain ".LBA.tmp.". Only end-anchored matching
   separates the two reliably. */

/* True when `name` is a save file: ends with ".LBA" (case-insensitive). */
bool SaveName_IsSaveFile(const char *name);

/* True when `name` is scratch left by an interrupted atomic save: a save name
   followed by the writer's exact suffix, i.e. "<something>.LBA.tmp.<digits>.<digits>"
   with nothing after it. A player file such as "notes.LBA.tmp.backup.LBA" is a
   save (SaveName_IsSaveFile) and is NOT matched here. */
bool SaveName_IsAtomicTemp(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* SAVE_NAMES_H */
