#ifndef TR_RPG_MAP_FORMAT_H
#define TR_RPG_MAP_FORMAT_H

/* Version 3 iOS map polygon header. Doom II RPG and Wolf RPG changed the
 * bit allocation: Doom II keeps axis bits in 3..4 and uses only 3 bits for
 * the vertex count; Wolf uses axis bits in 4..5 and a 4-bit vertex count.
 * Two stored vertices encode a rectangle on the selected axis. */
#define RPG_MAP_POLY_VERTS_D2(flags) (((flags) & 7) + 2)
#define RPG_MAP_POLY_AXIS_D2(flags) (((flags) >> 3) & 3)
#define RPG_MAP_POLY_VERTS_WOLF(flags) (((flags) & 15) + 2)
#define RPG_MAP_POLY_AXIS_WOLF(flags) (((flags) >> 4) & 3)
#ifdef OE_RPG_DOOM2
#define RPG_MAP_POLY_VERTS(flags) RPG_MAP_POLY_VERTS_D2(flags)
#define RPG_MAP_POLY_AXIS(flags) RPG_MAP_POLY_AXIS_D2(flags)
#else
#define RPG_MAP_POLY_VERTS(flags) RPG_MAP_POLY_VERTS_WOLF(flags)
#define RPG_MAP_POLY_AXIS(flags) RPG_MAP_POLY_AXIS_WOLF(flags)
#endif
#define RPG_MAP_POLY_SWAP_XY 64
#define RPG_MAP_POLY_U_DELTA 128

#endif
