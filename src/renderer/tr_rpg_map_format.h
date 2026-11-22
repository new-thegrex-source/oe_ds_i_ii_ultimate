#ifndef TR_RPG_MAP_FORMAT_H
#define TR_RPG_MAP_FORMAT_H

/* Version 3 iOS map polygon header. Two stored vertices encode a rectangle. */
#define RPG_MAP_POLY_VERTS(flags) (((flags) & 15) + 2)
#define RPG_MAP_POLY_AXIS(flags) (((flags) >> 4) & 3)
#define RPG_MAP_POLY_SWAP_XY 64
#define RPG_MAP_POLY_U_DELTA 128

#endif
