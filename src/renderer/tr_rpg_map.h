#ifndef TR_RPG_MAP_H
#define TR_RPG_MAP_H

#include "../cgame_common/oe_public.h"

typedef struct {
	int nodes;
	int leaves;
	int polygons;
	int largestPolygon;
} rpgMapInfo_t;

int R_RpgMapInfo( const unsigned char *model, int size, rpgMapInfo_t *info );
int R_RpgLeafQuads( const unsigned char *leaf, int size, const oeRpgTile_t *tiles,
	int tileCount, oeHwQuad_t *out, int capacity );

#endif
