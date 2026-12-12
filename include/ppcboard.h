/*
 * MorphUAE - PowerPC card (CyberStorm PPC, Blizzard PPC) for ppcnative
 *
 * No card hardware is emulated: the card is its identity (an autoconfig
 * entry and the IDTag resident the cards' tools look for) and its memory.
 * The PPC code runs on the host through ppcnative.library
 * (docs/ppc-native.md).
 */

#ifndef UAE_PPCBOARD_H
#define UAE_PPCBOARD_H

#define PPC_CARD_NONE       0
#define PPC_CARD_CYBERSTORM 1 /* phase5 CyberStorm PPC: 604e */
#define PPC_CARD_BLIZZARD   2 /* phase5 Blizzard PPC: 603e+ */

/* Autoconfig identity (Linux include/uapi/linux/zorro_ids.h) */
#define PPC_MANUFACTURER_PHASE5   8512 /* 0x2140 */
#define PPC_PRODUCT_CYBERSTORM    0x64 /* CyberStorm MK III / PPC */
#define PPC_PRODUCT_BLIZZARD      0x6e /* Blizzard 603e+ */

#ifdef WITH_PPCBOARD

/* Builds the boot-time residents in the boot ROM area (once, at start). */
void ppcboard_install (void);

/* At every reset, before the autoconfig boards: takes the settings,
 * (re)allocates and maps the card's memory and sets up the residents for
 * this boot. */
void ppcboard_reset (void);

void ppcboard_cleanup (void);

/* The card in use now (PPC_CARD_*), PPC_CARD_NONE if it could not be set up. */
int ppcboard_card (void);

/* The card's memory: its Amiga address, which is also its host address,
 * and its size; 0 without a card. */
uae_u32 ppcboard_mem_start (void);
uae_u32 ppcboard_mem_size (void);

#else

#define ppcboard_card() PPC_CARD_NONE

#endif /* WITH_PPCBOARD */

#endif /* UAE_PPCBOARD_H */
