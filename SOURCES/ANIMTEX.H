#ifndef ANIMTEX_H
#define ANIMTEX_H

/*--------------------------------------------------------------------------*/
//				fonctions ASM

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __cplusplus
}
#endif

/*--------------------------------------------------------------------------*/
//				fonctions C (ANIMTEX.CPP)

extern S32 NbTexEffects;

/* TRUE while the menu plasma is registered -- see the comment on the
   definition in ANIMTEX.CPP. Read it before calling InitPlasmaMenu() /
   ClearPlasmaMenu() from anywhere that might run nested inside another
   caller's plasma; the pair is not refcounted. */
extern S32 PlasmaMenuActive;

/* Buffer size for SavePlasmaMenuColors / RestorePlasmaMenuColors. The ramp is
   the plasma's NbColors, a U8, so 256 is always enough. */
#define PLASMA_MENU_MAX_COLORS 256

extern void SavePlasmaMenuColors(U8 *dst);
extern void RestorePlasmaMenuColors(const U8 *src);

/*--------------------------------------------------------------------------*/
extern void ScanTextureAnimation(U8 *ptrtex, S32 nbscanlines);
/*--------------------------------------------------------------------------*/
extern void InitTextureAnimation(void);
/*--------------------------------------------------------------------------*/
extern void DoTextureAnimation();
/*--------------------------------------------------------------------------*/
extern void InitPlasmaMenu();
/*--------------------------------------------------------------------------*/
extern void SelectPlasmaBank(U8 bank);
/*--------------------------------------------------------------------------*/
extern void ClearPlasmaMenu(void);
/*--------------------------------------------------------------------------*/
extern void FixePlasmaPtrMap(void);
/*--------------------------------------------------------------------------*/

#endif // ANIMTEX_H
