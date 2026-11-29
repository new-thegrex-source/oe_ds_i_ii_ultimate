/* Geometry shared by the version 3 Doom II RPG and Wolfenstein RPG maps. */
#include "tr_rpg_map.h"
#include "tr_rpg_map_format.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
	int xyz[3];
	int st[2];
} rpgVertex_t;

typedef struct {
	rpgMapInfo_t *info;
	const oeRpgTile_t *tiles;
	int tileCount;
	int doom2Format;
	oeHwQuad_t *out;
	int capacity;
	int count;
} rpgMeshSink_t;

static int Rpg_U16( const unsigned char *p ) {
	return p[0] | (p[1] << 8);
}

static int Rpg_U32Is( const unsigned char *p, unsigned expected ) {
	return ((unsigned)p[0] | ((unsigned)p[1] << 8) |
		((unsigned)p[2] << 16) | ((unsigned)p[3] << 24)) == expected;
}

static void Rpg_AddQuad( rpgMeshSink_t *sink, const oeRpgTile_t *tile,
	const rpgVertex_t *v, int b, int c, int d ) {
	const int corners[4] = { 0, b, c, d };
	oeHwQuad_t *quad = &sink->out[sink->count++];
	int i;
	quad->tex = tile->texture;
	quad->alpha = tile->alpha;
	quad->blend = tile->blend;
	for ( i = 0; i < 4; i++ ) {
		memcpy( quad->xyz[i], v[corners[i]].xyz, sizeof( quad->xyz[i] ) );
		memcpy( quad->st[i], v[corners[i]].st, sizeof( quad->st[i] ) );
	}
}

static int Rpg_PolyVerts( int flags, int doom2Format ) {
	return doom2Format ? RPG_MAP_POLY_VERTS_D2( flags ) : RPG_MAP_POLY_VERTS_WOLF( flags );
}

static int Rpg_PolyAxis( int flags, int doom2Format ) {
	return doom2Format ? RPG_MAP_POLY_AXIS_D2( flags ) : RPG_MAP_POLY_AXIS_WOLF( flags );
}

static int Rpg_Leaf( const unsigned char *leaf, int size, rpgMeshSink_t *sink ) {
	const unsigned char *p = leaf, *end = leaf + size;
	int meshes;
	if ( size <= 0 )
		return -1;
	meshes = *p++;
	while ( meshes-- ) {
		int spec, polygons, material;
		if ( end - p < 6 || memcmp( p, "mesh", 4 ) )
			return -1;
		spec = Rpg_U16( p + 4 );
		p += 6;
		polygons = spec & 127;
		material = spec >> 7;
		while ( polygons-- ) {
			rpgVertex_t v[17];
			int flags, axis, n, i, count;
			const oeRpgTile_t *tile;
			if ( p == end )
				return -1;
			flags = *p++;
			axis = Rpg_PolyAxis( flags, sink->doom2Format );
			n = Rpg_PolyVerts( flags, sink->doom2Format );
			if ( (n == 2 && axis == 3) || end - p < 5 * n )
				return -1;
			count = n == 2 ? 4 : n;
			if ( sink->info ) {
				sink->info->polygons++;
				if ( count > sink->info->largestPolygon )
					sink->info->largestPolygon = count;
			}
			tile = material < sink->tileCount ? &sink->tiles[material] : NULL;
			if ( !tile || tile->texture <= 0 ) {
				p += 5 * n;
				continue;
			}
			if ( sink->capacity - sink->count < (count <= 4 ? 1 : count - 2) )
				return -2;
			for ( i = 0; i < n; i++, p += 5 ) {
				int s = p[3] < 128 ? p[3] : p[3] - 256;
				int t = p[4] < 128 ? p[4] : p[4] - 256;
				v[i].xyz[0] = p[0] * (8 * 65536);
				v[i].xyz[1] = p[1] * (8 * 65536);
				v[i].xyz[2] = p[2] * (8 * 65536);
				v[i].st[0] = s * 4096;
				v[i].st[1] = t * 4096;
			}
			if ( n == 2 ) {
				const int uvAxis = (flags & RPG_MAP_POLY_U_DELTA) ? 0 : 1;
				v[2] = v[1];
				v[3] = v[0];
				v[1].xyz[axis] = v[0].xyz[axis];
				v[3].xyz[axis] = v[2].xyz[axis];
				v[1].st[uvAxis] = v[0].st[uvAxis];
				v[3].st[uvAxis] = v[2].st[uvAxis];
			}
			if ( count <= 4 ) {
				Rpg_AddQuad( sink, tile, v, 1, 2, count - 1 );
			} else {
				/* The existing OE scene ABI accepts four corners. A repeated
				 * corner makes its second triangle degenerate. */
				for ( i = 2; i < count; i++ )
					Rpg_AddQuad( sink, tile, v, i - 1, i, i );
			}
		}
	}
	return (int)(p - leaf);
}

int R_RpgLeafQuads( const unsigned char *leaf, int size, const oeRpgTile_t *tiles,
	int tileCount, int doom2Format, oeHwQuad_t *out, int capacity ) {
	rpgMeshSink_t sink = { NULL, tiles, tileCount, doom2Format, out, capacity, 0 };
	int consumed = Rpg_Leaf( leaf, size, &sink );
	return consumed < 0 ? consumed : sink.count;
}

static int Rpg_CompareOffset( const void *left, const void *right ) {
	return *(const int *)left - *(const int *)right;
}

int R_RpgMapInfo( const unsigned char *model, int size, int doom2Format, rpgMapInfo_t *info ) {
	int position, nodes, polyBytes, normals, media, i, ok = 0;
	int *offsets;
	const unsigned char *nodeType, *child1, *polys;
	rpgMapInfo_t result = { 0 };
	rpgMeshSink_t sink = { &result, NULL, 0, doom2Format, NULL, 0, 0 };

	if ( size < 52 || model[0] != 3 || !Rpg_U32Is( model + 42, 0xDEADBEEFu ) )
		return 0;
	nodes = Rpg_U16( model + 11 );
	polyBytes = Rpg_U16( model + 13 );
	normals = Rpg_U16( model + 17 );
	media = Rpg_U16( model + 46 );
	position = 48 + 2 * media;
	if ( position > size - 4 || !Rpg_U32Is( model + position, 0xDEADBEEFu ) )
		return 0;
	position += 4 + 6 * normals;
	if ( !nodes || position + 24 + 11 * nodes + polyBytes > size )
		return 0;
	if ( !Rpg_U32Is( model + position, 0xCAFEBABEu ) )
		return 0;
	nodeType = model + position + 4;
	child1 = nodeType + 3 * nodes + 8;
	polys = child1 + 8 * nodes + 8;
	if ( !Rpg_U32Is( nodeType + 2 * nodes, 0xCAFEBABEu ) ||
		!Rpg_U32Is( child1 - 4, 0xCAFEBABEu ) ||
		!Rpg_U32Is( child1 + 4 * nodes, 0xCAFEBABEu ) ||
		!Rpg_U32Is( polys - 4, 0xCAFEBABEu ) ||
		!Rpg_U32Is( polys + polyBytes, 0xCAFEBABEu ) )
		return 0;

	offsets = malloc( (nodes + 1) * sizeof( *offsets ) );
	if ( !offsets )
		return 0;
	result.nodes = nodes;
	for ( i = 0; i < nodes; i++ ) {
		if ( Rpg_U16( nodeType + 2 * i ) == 65535 )
			offsets[result.leaves++] = Rpg_U16( child1 + 2 * i );
	}
	if ( !result.leaves )
		goto done;
	qsort( offsets, result.leaves, sizeof( *offsets ), Rpg_CompareOffset );
	offsets[result.leaves] = polyBytes;
	for ( i = 0; i < result.leaves; i++ ) {
		int start = offsets[i], next = offsets[i + 1];
		if ( start >= polyBytes || next > polyBytes )
			goto done;
		if ( start == next )
			continue;
		if ( Rpg_Leaf( polys + start, next - start, &sink ) != next - start )
			goto done;
	}
	*info = result;
	ok = 1;
done:
	free( offsets );
	return ok;
}
