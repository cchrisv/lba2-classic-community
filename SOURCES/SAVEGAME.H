#ifndef SAVEGAME_H
#define SAVEGAME_H

extern U8 *PtrSave;

#ifndef EDITLBA2
/* Issue #62: bounded reads — set before LoadContexte / load tail; clear after. */
void SaveLoadSetReadLimit(U8 *end_exclusive);
void SaveLoadClearReadLimit(void);
#endif

#ifdef DEMO
#define NB_DEMOSAVE 3
extern S32 CurrentDemoSave;
extern S32 NewDemoSave;
extern char *ListDemoSave[NB_DEMOSAVE];

/*--------------------------------------------------------------------------*/
extern S32 SetDemoSaveGame(S32 num);
/*--------------------------------------------------------------------------*/
#endif

/*--------------------------------------------------------------------------*/
extern void Save_SetAutoDisabled(S32 disabled);
extern S32 Save_AutoDisabled(void);
extern void AutoSaveGame(void);
/*--------------------------------------------------------------------------*/
extern void CurrentSaveGame(void);
/*--------------------------------------------------------------------------*/
/* Returns 1 when the save file was written and committed, 0 on failure.
   Callers gate their player-facing "saved" confirmation on this. On failure
   the previous save file is left intact, except for destinations too long for
   the atomic writer's temp name (see Save() in LIB386/SYSTEM/LOADSAVE.CPP),
   which are written directly and logged. */
extern S32 SaveGame(S32 flagmess);

/* Delete scratch left by an interrupted save -- names matching exactly
   "<name>.LBA.tmp.<pid>.<counter>" (SaveName_IsAtomicTemp), in both the save
   root and save/bugs/. Player-typed names that merely contain ".LBA.tmp." are
   real saves and are never touched. Call once at startup, before any
   save-list scan. */
extern void SaveGame_SweepStaleTemps(void);
/*--------------------------------------------------------------------------*/
extern void LoadGameNumCube(void);
/*--------------------------------------------------------------------------*/
extern void LoadGamePlayerName(void);
/*--------------------------------------------------------------------------*/
extern U8 *LoadGameScreen(void);
/*--------------------------------------------------------------------------*/
/* LoadContexte() returns SAVELOAD_CTX_ERR on bounds/truncation failure (-1).
 * LoadGame() translates that to LOADGAME_ERR_CONTEXT (-2) for ChangeCube and
 * RestartValidePos so they can skip post-load steps that deref ListObjet. */
#define SAVELOAD_CTX_ERR ((S32)(-1))
#define LOADGAME_ERR_CONTEXT ((S32)(-2))
extern S32 LoadGame(void);
/*--------------------------------------------------------------------------*/
extern S32 LoadGameOldVersion(void);
/*--------------------------------------------------------------------------*/
extern void SaveContexte(S32 savetimerrefhr);
/*--------------------------------------------------------------------------*/
extern S32 LoadContexte(S32 *savetimerrefhr);
/*--------------------------------------------------------------------------*/

#ifndef EDITLBA2
/* Issue #62 host harness: --save-load-test <path> on lba2 sets these so
 * ChangeCube can emit SAVE_LOAD_TEST stage lines for the driver script. */
extern S32 SaveLoadTestMode;
#endif

#endif // SAVEGAME_H
