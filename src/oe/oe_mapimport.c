/* Project a compiled world onto the Orcs & Elves gameplay grid. The renderer
 * still uses the original world. The generated BSP belongs to the game VM. */
#include "oe_local.h"
#include "../qcommon/qfiles.h"
#include "../qcommon/surfaceflags.h"
#include <float.h>
#include "oe_scriptspan.inc"

#define OE_GRID 32
#define OE_TILE 64
#define OE_NATIVE_OBJECTS 700
#define OE_NATIVE_LINES 750
#define OE_NATIVE_BUFFER 32768
#define OE_IMPORT_VERSION "mapProcFile003"

/* Phones stop after the tile data. The client uses this optional tail to
 * align the native grid with the accompanying render world. */
static const byte compiledMapTag[]={'O','E','B','S','P',1,0,0};
#define COMPILED_MAP_TAIL (sizeof(compiledMapTag)+15)

typedef struct {
	vec3_t p[3];
	float nz;
	int wallTile;
} importTriangle_t;

typedef struct {
	vec3_t origin;
	int tile, frame, flags;
} importObject_t;

typedef struct {
	importTriangle_t *triangles;
	int numTriangles, capacity;
	importObject_t objects[OE_NATIVE_OBJECTS];
	int numObjects, spawnPriority;
	qboolean tooManyObjects;
	vec3_t mins, maxs, spawn;
	float yaw;
	char nativeSource[MAX_QPATH], spriteSource[MAX_QPATH];
} mapImport_t;

static byte *ImportRead(const char *path, int *size) {
	fileHandle_t file = 0;
	byte *data = NULL;
	*size = FS_FOpenFileRead(path, &file, qtrue);
	if (file && *size > 0 && *size <= 96 * 1024 * 1024) {
		data = malloc((size_t)*size + 1);
		if (data && FS_Read(data, *size, file) != *size) {
			free(data);
			data = NULL;
		}
		if (data) data[*size] = 0;
	}
	if (file) FS_FCloseFile(file);
	return data;
}

static qboolean ImportPoint(const vec3_t p) {
	return fabsf(p[0]) <= MAX_WORLD_COORD && fabsf(p[1]) <= MAX_WORLD_COORD &&
	       fabsf(p[2]) <= MAX_WORLD_COORD;
}

static void ImportEntities(mapImport_t *map, char *p) {
	while (p) {
		const char *token = COM_Parse(&p);
		char kind[48] = "";
		char nativeSource[MAX_QPATH] = "";
		vec3_t origin = {0};
		float angle = 0;
		int depth = 1, tile = -1, frame = 0, flags = 0, priority = 0;
		qboolean positioned = qfalse;
		if (strcmp(token, "{")) continue;
		while (depth && p) {
			char key[48];
			token = COM_Parse(&p);
			if (!strcmp(token, "{")) { ++depth; continue; }
			if (!strcmp(token, "}")) { --depth; continue; }
			if (depth != 1 || !p) continue;
			Q_strncpyz(key, token, sizeof(key));
			token = COM_Parse(&p);
			if (!strcmp(key,"classname")) Q_strncpyz(kind,token,sizeof(kind));
			else if (!strcmp(key,"origin")) positioned =
				sscanf(token,"%f %f %f",&origin[0],&origin[1],&origin[2]) == 3 && ImportPoint(origin);
			else if (!strcmp(key,"angle")) angle = (float)atof(token);
			else if (!strcmp(key,"angles")) {
				float pitch, roll;
				sscanf(token,"%f %f %f",&pitch,&angle,&roll);
			}
			else if (!strcmp(key,"oe_tile")) tile = atoi(token);
			else if (!strcmp(key,"oe_frame")) frame = atoi(token);
			else if (!strcmp(key,"oe_flags")) flags = atoi(token);
			else if (!strcmp(key,"oe_native_map")) Q_strncpyz(nativeSource,token,sizeof(nativeSource));
		}
		if (!strcmp(kind,"worldspawn") && nativeSource[0])
			Q_strncpyz(map->nativeSource,nativeSource,sizeof(map->nativeSource));
		/* Older editor builds included the original map only on edited sprites. */
		if (!strcmp(kind,"oe_sprite") && nativeSource[0] && !map->spriteSource[0])
			Q_strncpyz(map->spriteSource,nativeSource,sizeof(map->spriteSource));
		if (!positioned) continue;
		if (!strcmp(kind,"info_player_start")) priority = 3;
		else if (!strcmp(kind,"info_player_deathmatch")) priority = 2;
		else if (!strncmp(kind,"info_player_",12) && strcmp(kind,"info_player_intermission")) priority = 1;
		if (priority > map->spawnPriority) {
			map->spawnPriority = priority;
			VectorCopy(origin,map->spawn);
			map->yaw = isfinite(angle) ? angle : 0;
		}
		if (tile >= 0 && tile <= 255 &&
		    (!strcmp(kind,"oe_npc") || !strcmp(kind,"oe_item") || !strcmp(kind,"oe_sprite"))) {
			importObject_t *obj;
			if (map->numObjects==OE_NATIVE_OBJECTS) { map->tooManyObjects=qtrue; continue; }
			obj=&map->objects[map->numObjects++];
			VectorCopy(origin,obj->origin);
			obj->tile = tile;
			obj->frame = frame;
			obj->flags = flags;
		}
	}
}

static qboolean ImportTriangle(mapImport_t *map, const vec3_t a, const vec3_t b, const vec3_t c, float nz, int wallTile) {
	importTriangle_t *tri;
	int i;
	if (!ImportPoint(a) || !ImportPoint(b) || !ImportPoint(c)) return qfalse;
	if (map->capacity == map->numTriangles) {
		int capacity = map->capacity ? 2 * map->capacity : 4096;
		if (capacity > 524288) return qfalse;
		tri = realloc(map->triangles, (size_t)capacity * sizeof(*tri));
		if (!tri) return qfalse;
		map->triangles = tri;
		map->capacity = capacity;
	}
	tri = &map->triangles[map->numTriangles++];
	VectorCopy(a,tri->p[0]);
	VectorCopy(b,tri->p[1]);
	VectorCopy(c,tri->p[2]);
	tri->nz = nz;
	tri->wallTile = wallTile;
	for (i=0; i<3; ++i) AddPointToBounds(tri->p[i],map->mins,map->maxs);
	return qtrue;
}

typedef struct { vec3_t xyz; float nz; } importVertex_t;

static qboolean ImportProcSurface(mapImport_t *map, char **p, qboolean solid) {
	importVertex_t *vertices;
	const char *material = COM_ParseExt(p,qtrue);
	const char *tileName = strstr(material,"/tile_");
	qboolean ok = qfalse;
	int nv, ni, i, wallTile=-1;
	if (tileName) {
		char *end;
		const long tile=strtol(tileName+6,&end,10);
		if (end!=tileName+6 && !*end && ((tile>=0 && tile<16) || (tile>31 && tile<250))) wallTile=(int)tile;
	}
	if (strstr(material,"nonsolid") || strstr(material,"/sky")) solid = qfalse;
	nv = atoi(COM_ParseExt(p,qtrue));
	ni = atoi(COM_ParseExt(p,qtrue));
	if (nv < 0 || nv > MAX_MAP_DRAW_VERTS || ni < 0 || ni > MAX_MAP_DRAW_INDEXES || ni % 3) return qfalse;
	vertices = malloc((size_t)(nv ? nv : 1)*sizeof(*vertices));
	if (!vertices) return qfalse;
	for (i=0; i<nv; ++i) {
		int j;
		if (strcmp(COM_ParseExt(p,qtrue),"(")) goto done;
		for (j=0; j<3; ++j) vertices[i].xyz[j] = (float)atof(COM_ParseExt(p,qtrue));
		for (j=0; j<4; ++j) COM_ParseExt(p,qtrue);
		vertices[i].nz = (float)atof(COM_ParseExt(p,qtrue));
		if (strcmp(COM_ParseExt(p,qtrue),")")) goto done;
	}
	for (i=0; i<ni; i+=3) {
		int a = atoi(COM_ParseExt(p,qtrue));
		int b = atoi(COM_ParseExt(p,qtrue));
		int c = atoi(COM_ParseExt(p,qtrue));
		if ((unsigned)a >= (unsigned)nv || (unsigned)b >= (unsigned)nv || (unsigned)c >= (unsigned)nv)
			goto done;
		if (solid && !ImportTriangle(map,vertices[a].xyz,vertices[b].xyz,vertices[c].xyz,
		    (vertices[a].nz+vertices[b].nz+vertices[c].nz)/3,wallTile)) goto done;
	}
	ok = !strcmp(COM_ParseExt(p,qtrue),"}");
done:
	free(vertices);
	return ok;
}

static qboolean ImportProc(mapImport_t *map, char *p) {
	if (strcmp(COM_ParseExt(&p,qtrue),OE_IMPORT_VERSION)) return qfalse;
	while (p) {
		const char *token = COM_ParseExt(&p,qtrue);
		int i, count;
		qboolean area;
		if (strcmp(token,"model")) {
			/* Portals, nodes, and shadow models follow the world geometry. */
			if (!strcmp(token,"{")) {
				int depth = 1;
				while (p && depth) {
					token = COM_ParseExt(&p,qtrue);
					if (!strcmp(token,"{")) ++depth;
					if (!strcmp(token,"}")) --depth;
				}
			}
			continue;
		}
		if (strcmp(COM_ParseExt(&p,qtrue),"{")) return qfalse;
		area = !strncmp(COM_ParseExt(&p,qtrue),"_area",5);
		count = atoi(COM_ParseExt(&p,qtrue));
		if (count < 0 || count > MAX_MAP_DRAW_SURFS) return qfalse;
		for (i=0; i<count; ++i) {
			if (strcmp(COM_ParseExt(&p,qtrue),"{") || !ImportProcSurface(map,&p,area)) return qfalse;
		}
		if (strcmp(COM_ParseExt(&p,qtrue),"}")) return qfalse;
	}
	return map->numTriangles > 0;
}

static const void *ImportLump(const byte *data, int size, int lump, int stride, int *count) {
	dheader_t header;
	int start, length;
	if (size < sizeof(header)) return NULL;
	Com_Memcpy(&header,data,sizeof(header));
	start = LittleLong(header.lumps[lump].fileofs);
	length = LittleLong(header.lumps[lump].filelen);
	if (start < 0 || start > size || length < 0 || length > size-start || length % stride ||
	    (stride > 1 && start % 4)) return NULL;
	*count = length/stride;
	return data+start;
}

static qboolean ImportQ3(mapImport_t *map, const byte *data, int size) {
	int nm, ns, nv, ni, ne, nt, first, last, i;
	const dmodel_t *models = ImportLump(data,size,LUMP_MODELS,sizeof(*models),&nm);
	const dsurface_t *surfaces = ImportLump(data,size,LUMP_SURFACES,sizeof(*surfaces),&ns);
	const drawVert_t *vertices = ImportLump(data,size,LUMP_DRAWVERTS,sizeof(*vertices),&nv);
	const int *indices = ImportLump(data,size,LUMP_DRAWINDEXES,sizeof(*indices),&ni);
	const dshader_t *shaders = ImportLump(data,size,LUMP_SHADERS,sizeof(*shaders),&nt);
	const char *entities = ImportLump(data,size,LUMP_ENTITIES,1,&ne);
	if (!models || !nm || !surfaces || !vertices || !indices || !shaders || !entities) return qfalse;
	first = LittleLong(models[0].firstSurface);
	last = LittleLong(models[0].numSurfaces);
	if (first < 0 || first > ns || last < 0 || last > ns-first) return qfalse;
	last += first;
	for (i=first; i<last; ++i) {
		const dsurface_t *s = &surfaces[i];
		const int type = LittleLong(s->surfaceType);
		const int sh = LittleLong(s->shaderNum);
		const int v = LittleLong(s->firstVert), n = LittleLong(s->numVerts);
		const int index = LittleLong(s->firstIndex), count = LittleLong(s->numIndexes);
		int j;
		if (sh < 0 || sh >= nt) return qfalse;
		if ((LittleLong(shaders[sh].surfaceFlags) & (SURF_SKY|SURF_NONSOLID)) ||
		    (LittleLong(shaders[sh].contentFlags) & (CONTENTS_WATER|CONTENTS_SLIME|CONTENTS_LAVA))) continue;
		if (type != MST_PLANAR && type != MST_TRIANGLE_SOUP) continue;
		if (v < 0 || v > nv || n < 0 || n > nv-v || index < 0 || index > ni ||
		    count < 0 || count > ni-index || count % 3) return qfalse;
		for (j=0; j<count; j+=3) {
			vec3_t xyz[3];
			float nz = 0;
			int k, axis;
			for (k=0; k<3; ++k) {
				const int vi = LittleLong(indices[index+j+k]);
				if (vi < 0 || vi >= n) return qfalse;
				for (axis=0; axis<3; ++axis) xyz[k][axis] = LittleFloat(vertices[v+vi].xyz[axis]);
				nz += LittleFloat(vertices[v+vi].normal[2]);
			}
			if (!ImportTriangle(map,xyz[0],xyz[1],xyz[2],nz/3,-1)) return qfalse;
		}
	}
	if (ne) {
		char *copy = malloc((size_t)ne+1);
		if (!copy) return qfalse;
		Com_Memcpy(copy,entities,ne);
		copy[ne] = 0;
		ImportEntities(map,copy);
		free(copy);
	}
	return map->numTriangles > 0;
}

static qboolean ImportHeight(const importTriangle_t *t, float x, float y, float *z) {
	const vec_t *a=t->p[0], *b=t->p[1], *c=t->p[2];
	const float d=(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);
	float u,v;
	if (fabsf(d)<0.0001f) return qfalse;
	x-=a[0]; y-=a[1];
	u=(x*(c[1]-a[1])-y*(c[0]-a[0]))/d;
	v=(y*(b[0]-a[0])-x*(b[1]-a[1]))/d;
	if (u < -0.0001f || v < -0.0001f || u+v > 1.0001f) return qfalse;
	*z=a[2]+u*(b[2]-a[2])+v*(c[2]-a[2]);
	return qtrue;
}

static float ImportStartFloor(const mapImport_t *map) {
	float best = FLT_MAX, floor = map->mins[2];
	int i;
	if (!map->spawnPriority) return floor;
	for (i=0; i<map->numTriangles; ++i) {
		const importTriangle_t *t = &map->triangles[i];
		float z, distance;
		if (fabsf(t->nz) <= 0.25f || !ImportHeight(t,map->spawn[0],map->spawn[1],&z) ||
		    z > map->spawn[2]+12) continue;
		distance = fabsf(z-map->spawn[2]);
		if (distance < best) { floor=z; best=distance; }
	}
	return best == FLT_MAX ? map->spawn[2] : floor;
}

static qboolean ImportWallSlice(const importTriangle_t *t, float z, vec3_t points[2]) {
	int i, n=0;
	for (i=0; i<3; ++i) {
		const vec_t *a=t->p[i], *b=t->p[(i+1)%3];
		if ((a[2] <= z) != (b[2] <= z)) {
			float f=(z-a[2])/(b[2]-a[2]);
			points[n][0]=a[0]+f*(b[0]-a[0]);
			points[n++][1]=a[1]+f*(b[1]-a[1]);
		}
	}
	return n==2;
}

static qboolean ImportWallAt(const importTriangle_t *t, float x, float y, float z) {
	vec3_t points[2];
	if (ImportWallSlice(t,z,points)) {
		float dx=points[1][0]-points[0][0], dy=points[1][1]-points[0][1];
		float along=Com_Clamp(0,1,((x-points[0][0])*dx+(y-points[0][1])*dy)/(dx*dx+dy*dy+0.00001f));
		dx=x-points[0][0]-along*dx; dy=y-points[0][1]-along*dy;
		return dx*dx+dy*dy < 20*20;
	}
	return qfalse;
}

static void ImportGrid(const mapImport_t *map, const vec3_t offset, byte *grid) {
	int i;
	for (i=0; i<map->numTriangles; ++i) {
		const importTriangle_t *t=&map->triangles[i];
		vec3_t lo, hi;
		int x0,x1,y0,y1,x,y,k;
		ClearBounds(lo,hi);
		for (k=0;k<3;++k) AddPointToBounds(t->p[k],lo,hi);
		if (hi[2]<offset[2]-24 || lo[2]>offset[2]+36) continue;
		x0=MAX(0,(int)floorf((lo[0]-offset[0]-20)/OE_TILE));
		x1=MIN(OE_GRID-1,(int)floorf((hi[0]-offset[0]+20)/OE_TILE));
		y0=MAX(0,(int)floorf((offset[1]-hi[1]-20)/OE_TILE));
		y1=MIN(OE_GRID-1,(int)floorf((offset[1]-lo[1]+20)/OE_TILE));
		for (y=y0;y<=y1;++y) for (x=x0;x<=x1;++x) {
			const float wx=offset[0]+(x+0.5f)*OE_TILE, wy=offset[1]-(y+0.5f)*OE_TILE;
			float z;
			if (fabsf(t->nz)>0.25f && ImportHeight(t,wx,wy,&z) && fabsf(z-offset[2])<=24)
				grid[y*OE_GRID+x] |= 1;
			else if ((ImportHeight(t,wx,wy,&z) && z>offset[2]+4 && z<offset[2]+36) ||
			         (fabsf(t->nz)<0.75f && ImportWallAt(t,wx,wy,offset[2]+32)))
				grid[y*OE_GRID+x] |= 2;
		}
	}
}

static void ImportPut(byte **p, unsigned value, int count) {
	while (count--) { *(*p)++ = value & 255; value >>= 8; }
}

static unsigned ImportU16(const byte *p) {
	return p[0] | ((unsigned)p[1]<<8);
}

static qboolean ImportWriteSprite(byte **dst, const importObject_t *obj,
                                  const vec3_t offset, qboolean oe2, qboolean ds) {
	vec3_t center;
	int x, y, z;
	VectorCopy(obj->origin,center);
	/* Invert the editor's placement offset before the VM applies it. */
	center[2]+=ds && (obj->flags&0x4000) ? -32 : 32;
	if (!ds && (obj->flags&0x80)) {
		if (obj->flags&0x08) center[1]-=1;
		else if (obj->flags&0x10) center[1]+=1;
		else if (obj->flags&0x20) center[0]-=1;
		else if (obj->flags&0x40) center[0]+=1;
	}
	x=(int)floorf((center[0]-offset[0])/8+0.5f);
	y=(int)floorf((offset[1]-center[1])/8+0.5f);
	z=(int)floorf(center[2]-offset[2]+0.5f)+(oe2 || ds ? 32 : 0);
	if ((unsigned)x>255 || (unsigned)y>255 || (unsigned)z>255) return qfalse;
	ImportPut(dst,x,1); ImportPut(dst,y,1); ImportPut(dst,z,1);
	ImportPut(dst,obj->tile,1);
	if (ds) ImportPut(dst,(obj->frame&15)|((obj->flags&0xfffff)<<4),3);
	else { ImportPut(dst,obj->frame,1); ImportPut(dst,obj->flags,2); }
	return qtrue;
}

static qboolean NativeWalkable(const byte *grid, int x, int y) {
	return (unsigned)x<OE_GRID && (unsigned)y<OE_GRID && grid[y*OE_GRID+x]==1;
}

static int NativeWallSide(const byte *grid, int axis, int edge, int tile) {
	return axis ? NativeWalkable(grid,tile,edge-1)-NativeWalkable(grid,tile,edge)
	            : NativeWalkable(grid,edge-1,tile)-NativeWalkable(grid,edge,tile);
}

static void ImportWallEdges(const mapImport_t *map, const vec3_t offset, int defaultTile,
                             byte walls[2][OE_GRID+1][OE_GRID]) {
	int i;
	for (i=0;i<map->numTriangles;++i) {
		const importTriangle_t *t=&map->triangles[i];
		vec3_t points[2];
		float center, lo, hi, dx, dy;
		int axis, edge, start, end, cell;
		if (fabsf(t->nz)>0.25f || !ImportWallSlice(t,offset[2]+32,points)) continue;
		dx=points[1][0]-points[0][0];
		dy=points[1][1]-points[0][1];
		axis=fabsf(dx)>fabsf(dy);
		if (fabsf(axis ? dy : dx)>4 || fabsf(axis ? dx : dy)<1) continue;
		if (axis) {
			center=(offset[1]-(points[0][1]+points[1][1])*0.5f)/OE_TILE;
			lo=(fminf(points[0][0],points[1][0])-offset[0])/OE_TILE;
			hi=(fmaxf(points[0][0],points[1][0])-offset[0])/OE_TILE;
		} else {
			center=((points[0][0]+points[1][0])*0.5f-offset[0])/OE_TILE;
			lo=(offset[1]-fmaxf(points[0][1],points[1][1]))/OE_TILE;
			hi=(offset[1]-fminf(points[0][1],points[1][1]))/OE_TILE;
		}
		edge=(int)floorf(center+0.5f);
		if ((unsigned)edge>OE_GRID || fabsf(edge-center)>0.25f) continue;
		start=MAX(0,(int)ceilf(lo-0.55f));
		end=MIN(OE_GRID-1,(int)floorf(hi-0.45f));
		for (cell=start;cell<=end;++cell) walls[axis][edge][cell]=(t->wallTile<0 ? defaultTile : t->wallTile)+1;
	}
}

static int WriteNativeWalls(byte **out, const mapImport_t *map, const vec3_t offset,
                            const byte *grid, int tile, qboolean twoTextures) {
	byte walls[2][OE_GRID+1][OE_GRID]={0};
	int axis, edge, count=0;
	ImportWallEdges(map,offset,tile,walls);
	for (axis=0;axis<2;++axis) for (edge=0;edge<=OE_GRID;++edge) {
		int start=0;
		while (start<OE_GRID) {
			const int texture=walls[axis][edge][start];
			const int fixed=MIN(edge*8,255);
			const int first=start*8;
			int end=start+1, last;
			if (!texture && !NativeWallSide(grid,axis,edge,start)) { start=end; continue; }
			while (end<OE_GRID && walls[axis][edge][end]==texture &&
			       (texture || NativeWallSide(grid,axis,edge,end))) ++end;
			last=MIN(end*8,255);
			if (++count>OE_NATIVE_LINES) return -1;
			ImportPut(out,axis ? first : fixed,1);
			ImportPut(out,axis ? fixed : first,1);
			ImportPut(out,axis ? last : fixed,1);
			ImportPut(out,axis ? fixed : last,1);
			ImportPut(out,texture ? texture-1 : tile,1);
			if (twoTextures) ImportPut(out,texture ? texture-1 : tile,1);
			ImportPut(out,0x10001,4); /* full-height, two-sided static wall */
			start=end;
		}
	}
	return count;
}

static int TemplateWall(const byte *data, int size, int headerSize, qboolean twoTextures) {
	int pos=headerSize+2+10*ImportU16(data+headerSize);
	int count, i, lineSize=twoTextures ? 10 : 9;
	if (pos+2>size) return 0;
	count=ImportU16(data+pos);
	pos+=2;
	if (count*lineSize>size-pos) return 0;
	for (i=0;i<count;++i,pos+=lineSize) {
		const int tile=data[pos+4];
		if (tile<16 || (tile>31 && tile<250)) return tile;
	}
	return 0;
}

static int MapDialect(qboolean oe2, qboolean ds) {
	return oe2 ? 2 : ds ? 3 : 1;
}

static void WriteCompiledTail(byte **out, qboolean oe2, qboolean ds,int resource,const vec3_t offset) {
	int i;
	Com_Memcpy(*out,compiledMapTag,sizeof(compiledMapTag));
	*out+=sizeof(compiledMapTag);
	ImportPut(out,MapDialect(oe2,ds),1);
	ImportPut(out,resource,2);
	for (i=0;i<3;++i) {
		unsigned bits;
		Com_Memcpy(&bits,&offset[i],4);
		ImportPut(out,bits,4);
	}
}

int OE_ReadCompiledMap(const byte *data, int size, qboolean oe2, qboolean ds, vec3_t offset) {
	static const byte leaf[]={0,0,255,255,0,0,0,0};
	const int header=oe2||ds ? 25 : 39;
	const int flatBytes=ds ? 512 : (oe2 ? 512 : 256)+2048;
	const byte *tail, *sprites;
	int resource, lines, placed, i;
	size_t events, end;
	vec3_t mapOffset;
	if (size<header+18+flatBytes+(int)COMPILED_MAP_TAIL) return 0;
	tail=data+size-COMPILED_MAP_TAIL;
	if (memcmp(tail,compiledMapTag,sizeof(compiledMapTag))) return 0;
	tail+=sizeof(compiledMapTag);
	if (*tail++!=MapDialect(oe2,ds) || data[0]!=(oe2 ? 10 : 7) || ImportU16(data+header)!=1 ||
	    memcmp(data+header+2,leaf,sizeof(leaf)) || ImportU16(data+header-8)>=1024) return 0;
	resource=ImportU16(tail);
	tail+=2;
	if (resource<(oe2 ? 2000 : 6000) || resource>(oe2 ? 2013 : ds ? 6013 : 6008)) return 0;
	lines=ImportU16(data+header+12);
	if (lines!=ImportU16(data+header+10) || lines>OE_NATIVE_LINES) return 0;
	i=header+14+lines*(oe2||ds ? 10 : 9);
	if (i+4>size) return 0;
	sprites=data+i;
	placed=ImportU16(sprites+2);
	if (ImportU16(sprites) || placed>OE_NATIVE_OBJECTS) return 0;
	i+=4+placed*7;
	end=size-COMPILED_MAP_TAIL;
	if (ds && (i+4>end || ScriptLE(data+i,4))) return 0;
	events=i+(ds ? 4 : 0);
	if (!ScriptSpan(data,end,MapDialect(oe2,ds),&events) || events+flatBytes>end) return 0;
	if (events+flatBytes!=end) {
		int length;
		if ((!oe2 && !ds) || end-events-flatBytes<3) return 0;
		length=ImportU16(data+end-2);
		if (length>32767 || events+flatBytes+length+2!=end || data[end-3]!=0) return 0;
	}
	for (i=0;i<3;++i,tail+=4) {
		const unsigned bits=ImportU16(tail)|((unsigned)ImportU16(tail+2)<<16);
		Com_Memcpy(&mapOffset[i],&bits,4);
		if (!(fabsf(mapOffset[i])<=MAX_WORLD_COORD+OE_GRID*OE_TILE)) return 0;
	}
	VectorCopy(mapOffset,offset);
	return resource;
}

/* Called only after OE_ReadCompiledMap accepted this native stream. */
int OE_CompiledMapString(const byte *data, int size, qboolean ds, int index, char *buffer, int capacity) {
	const size_t end=size-COMPILED_MAP_TAIL;
	const int lines=ImportU16(data+37);
	const int sprites=39+lines*10;
	size_t pos=sprites+4+ImportU16(data+sprites+2)*7+(ds ? 4 : 0);
	size_t start;
	int i=0;
	if (!ScriptSpan(data,end,ds ? 3 : 2,&pos)) return 0;
	pos+=ds ? 512 : 2560;
	if (pos>=end) return 0;
	while (pos<end-2) {
		start=pos;
		while (data[pos]) ++pos;
		if (i==index) {
			const size_t length=pos-start;
			if (length>=(size_t)capacity) return 0;
			Com_Memcpy(buffer,data+start,length+1);
			return 1;
		}
		++pos;
		++i;
	}
	return index<0 ? i : 0;
}

static byte *BuildNativeWorld(mapImport_t *map, const char *label, qboolean oe2, qboolean ds,
                              qboolean compile, int *resource, int *size, vec3_t offset) {
	static const byte directions[]={1,4,2,5,0,7,3,6};
	byte grid[OE_GRID*OE_GRID]={0};
	int i, x, y, spawn=-1, best=INT_MAX, walkable=0, kept=0, lines=0;
	int originalSize=0, ceiling=64;
	byte *original=NULL, *bsp=NULL, *p, *leafCount, *lineCount, *placed;
	const int headerSize=oe2||ds ? 25 : 39, start=oe2||ds ? 17 : 31;
	const int tilesPerByte=oe2||ds ? 2 : 4;
	{
		const char *name=map->nativeSource[0] ? map->nativeSource : map->spriteSource;
		if (name[0]) original=OE_ReadImportTemplate(name,oe2,ds,resource,&originalSize);
		if (original && originalSize>=headerSize && (!oe2 || *resource!=2000))
			ceiling=MAX(64,original[headerSize-2]-original[headerSize-3]);
		if (!original) original=OE_ReadImportTemplate(NULL,oe2,ds,resource,&originalSize);
		if (!original || originalSize<headerSize+2) goto done;
	}
	if (compile && map->tooManyObjects) goto done;
	if (!map->spawnPriority) {
		VectorAdd(map->mins,map->maxs,map->spawn);
		VectorScale(map->spawn,0.5f,map->spawn);
	}
	offset[0]=floorf(map->mins[0]/OE_TILE)*OE_TILE-OE_TILE;
	offset[1]=ceilf(map->maxs[1]/OE_TILE)*OE_TILE+OE_TILE;
	if (map->maxs[0]-offset[0]>=OE_GRID*OE_TILE) offset[0]=floorf(map->spawn[0]/OE_TILE)*OE_TILE-16*OE_TILE;
	if (offset[1]-map->mins[1]>=OE_GRID*OE_TILE) offset[1]=ceilf(map->spawn[1]/OE_TILE)*OE_TILE+16*OE_TILE;
	offset[2]=ImportStartFloor(map);
	ImportGrid(map,offset,grid);
	x=(int)floorf((map->spawn[0]-offset[0])/OE_TILE);
	y=(int)floorf((offset[1]-map->spawn[1])/OE_TILE);
	for (i=0;i<ARRAY_LEN(grid);++i) {
		const int distance=abs(i%OE_GRID-x)+abs(i/OE_GRID-y);
		if (grid[i]!=1) continue;
		++walkable;
		if (distance<best) { best=distance; spawn=i; }
	}
	if (spawn<0) goto done;

	bsp=calloc(1,OE_NATIVE_BUFFER);
	if (!bsp) goto done;
	Com_Memcpy(bsp,original,headerSize);
	p=bsp+start;
	ImportPut(&p,spawn,2);
	ImportPut(&p,directions[((int)floorf(fmodf(map->yaw,360)/45+0.5f)+8)%8],1);
	ImportPut(&p,spawn,2);
	ImportPut(&p,0,1);      /* floor in the native coordinate system */
	ImportPut(&p,ceiling,1);
	ImportPut(&p,0,1);
	ImportPut(&p,1,2);      /* a single leaf covers the native gameplay grid */
	ImportPut(&p,0,2);
	ImportPut(&p,0xffff,2);
	ImportPut(&p,0,2);
	ImportPut(&p,0,2);      /* first line index of the leaf */
	leafCount=p; p+=2;
	lineCount=p; p+=2;
	if (compile) {
		lines=WriteNativeWalls(&p,map,offset,grid,TemplateWall(original,originalSize,headerSize,oe2||ds),oe2||ds);
		if (lines<0) goto invalid;
	}
	ImportPut(&leafCount,lines,2);
	ImportPut(&lineCount,lines,2);
	ImportPut(&p,0,2);      /* floor-standing records */
	placed=p; p+=2;
	for (i=0;i<map->numObjects;++i) {
		if (ImportWriteSprite(&p,&map->objects[i],offset,oe2,ds)) ++kept;
		else if (compile) {
			Com_Printf("Native BSP: sprite tile %d at %.0f %.0f %.0f is outside the gameplay grid.\n",
				map->objects[i].tile,map->objects[i].origin[0],map->objects[i].origin[1],map->objects[i].origin[2]);
			goto invalid;
		}
	}
	ImportPut(&placed,kept,2);
	if (ds) ImportPut(&p,0,4); /* emitters */
	ImportPut(&p,0,2);         /* tile events */
	ImportPut(&p,0,2);         /* bytecode */
	if (!oe2 && !ds) ImportPut(&p,0,2); /* embedded strings */
	for (i=0;i<ARRAY_LEN(grid);i+=tilesPerByte) {
		unsigned flags=0;
		int j;
		for (j=0;j<tilesPerByte;++j) if (grid[i+j]!=1) flags|=1<<(j*(8/tilesPerByte));
		ImportPut(&p,flags,1);
	}
	if (!ds) {
		const int layer=OE_GRID*OE_GRID, flats=originalSize-2*layer;
		/* Use valid flat IDs from the native map. Zero is not a flat ID in OE2. */
		if (flats < headerSize) goto invalid;
		Com_Memset(p,original[flats],layer);
		Com_Memset(p+layer,original[flats+layer],layer);
		p+=2*layer;
	}
	if (compile) {
		unsigned key=2166136261u;
		const byte *record;
		byte *hash=bsp+1;
		WriteCompiledTail(&p,oe2,ds,*resource,offset);
		/* Old saves for the same name must match this compilation. */
		for (record=bsp+5;record<p;++record) key=(key^*record)*16777619u;
		ImportPut(&hash,key ? key : 1,4);
	}
	*size=(int)(p-bsp);
	Com_Printf("%s: %d walkable tiles, %d walls, %d OE objects, game ceiling %d\n",label,walkable,lines,kept,ceiling);
	goto done;
invalid:
	free(bsp);
	bsp=NULL;
done:
	free(original);
	return bsp;
}

byte *OE_ImportMap(const char *world, const char *source, qboolean oe2, qboolean ds,
                   int *resource, int *size, vec3_t offset) {
	mapImport_t map={0};
	int length;
	byte *entities=NULL, *bsp=NULL, *data=ImportRead(world,&length);
	if (!data) return NULL;
	ClearBounds(map.mins,map.maxs);
	if (!Q_stricmp(COM_GetExtension(world),"proc")) {
		if (!ImportProc(&map,(char *)data)) goto done;
		if (source && source[0]) entities=ImportRead(source,&length);
		if (entities) ImportEntities(&map,(char *)entities);
	} else if (!ImportQ3(&map,data,length)) goto done;
	bsp=BuildNativeWorld(&map,world,oe2,ds,qfalse,resource,size,offset);
done:
	free(entities);
	free(map.triangles);
	free(data);
	return bsp;
}

int OE_CompileMapBSP(const char *proc, const char *source, qboolean oe2, qboolean ds, void *buffer, int capacity) {
	mapImport_t map={0};
	int resource, size=0;
	vec3_t offset;
	byte *bsp;
	if (!proc || !source || !buffer || capacity<=0) return -1;
	ClearBounds(map.mins,map.maxs);
	if (!ImportProc(&map,(char *)proc)) {
		free(map.triangles);
		return -1;
	}
	ImportEntities(&map,(char *)source);
	bsp=BuildNativeWorld(&map,"Native BSP",oe2,ds,qtrue,&resource,&size,offset);
	free(map.triangles);
	if (!bsp) return -1;
	if (size<=capacity) Com_Memcpy(buffer,bsp,size);
	free(bsp);
	return size<=capacity ? size : -1;
}
