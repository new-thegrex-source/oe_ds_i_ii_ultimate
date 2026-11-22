/*
 * dxrt_bridge.h — compatibility bridge between NeoRend DX12 RT code
 * and the Orcs & Elves (OERE2) engine.  Option A: standalone RT DLL.
 *
 * Provides NeoRend-expected types/globals so d3d12/*.cpp can compile
 * against OERE2 headers.  Many renderer-internal paths are stubbed;
 * full scene integration is a follow-up.
 */
#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <dxcapi.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <cmath>

#ifdef __cplusplus
extern "C" {
#endif
#include "../qcommon/q_shared.h"
#include "../qcommon/qfiles.h"
#include "../renderer/tr_types.h"
#include "../renderer/tr_public.h"
#ifdef __cplusplus
}
#endif

using namespace Microsoft::WRL;

/* ------------------------------------------------------------------ */
/*  glConfig / refimport / refexport                                   */
/* ------------------------------------------------------------------ */
extern glconfig_t  glConfig;
extern refimport_t ri;
extern refexport_t re;

/* NeoRend internal trRefdef_t (has trRefEntity_t* for DXR) */
typedef struct trRefEntity_s trRefEntity_t;
typedef struct trRefdef_s {
	int			   x, y, width, height;
	float		   fov_x, fov_y;
	vec3_t		   vieworg;
	vec3_t		   viewaxis[3];
	vec4_t		   viewangles; /* compat */
	int			   time;
	int			   rdflags;
	byte		   areamask[MAX_MAP_AREA_BYTES];
	qboolean	   areamaskModified;
	float		   floatTime;
	char		   text[16][1024];
	int			   num_entities;
	trRefEntity_t* entities;
	int			   num_dlights;
	void*		   dlights;
	int			   numPolys;
	void*		   polys;
	int			   numDrawSurfs;
	void*		   drawSurfs;
} trRefdef_t;

/* ------------------------------------------------------------------ */
/*  NeoRend DXR entity (wraps public refEntity_t + dxr transform)      */
/* ------------------------------------------------------------------ */
struct trRefEntity_s {
	refEntity_t e;
	float		axisLength;
	qboolean	needDlights;
	qboolean	lightingCalculated;
	vec3_t		lightDir;
	vec3_t		ambientLight;
	int			ambientLightInt;
	vec3_t		directedLight;
	float		dxrTransform[16];
	qboolean	skipShadows;
};

#ifndef MAX_REFENTITIES_DXR
#define MAX_REFENTITIES_DXR 2048
#endif
#ifndef MAX_ENTITIES
#define MAX_ENTITIES MAX_REFENTITIES_DXR
#endif

/* ------------------------------------------------------------------ */
/*  trGlobals (NeoRend DXR subset + compat)                            */
/* ------------------------------------------------------------------ */
typedef struct model_s model_t;
typedef struct shader_s shader_t;

#ifndef MAX_MOD_KNOWN
#define MAX_MOD_KNOWN 1024
#endif
#ifndef MAX_SHADERS
#define MAX_SHADERS 4096
#endif
#ifndef FUNCTABLE_SIZE
#define FUNCTABLE_SIZE 1024
#define FUNCTABLE_MASK (FUNCTABLE_SIZE-1)
#endif

typedef struct {
	int			   registered;
	int			   numModels;
	model_t*	   models[MAX_MOD_KNOWN];
	trRefEntity_t* currentEntity;
	trRefEntity_t  worldEntity;
	int			   currentEntityNum;
	refdef_t	   refdef;      /* public */
	/* NeoRend DXR additions */
	trRefdef_t	   dxr_refdef;  /* internal, trRefEntity_t* entities */
	trRefEntity_t  dxr_entities[MAX_REFENTITIES_DXR];
	float		   sinTable[FUNCTABLE_SIZE];
	shader_t*	   shaders[MAX_SHADERS];
	int			   numShaders;
} trGlobals_t;

extern trGlobals_t tr;

/* ------------------------------------------------------------------ */
/*  Model types (NeoRend)                                              */
/* ------------------------------------------------------------------ */
#ifndef MAX_QPATH
#define MAX_QPATH 64
#endif
#ifndef MD3_MAX_LODS
#define MD3_MAX_LODS 4
#endif
#ifndef MAX_SHADERS
#define MAX_SHADERS 4096
#endif
#ifndef FUNCTABLE_SIZE
#define FUNCTABLE_SIZE 1024
#define FUNCTABLE_MASK (FUNCTABLE_SIZE-1)
#endif
#define MAX_DXR_FRAMES 3000

typedef enum { MOD_BAD = 0, MOD_BRUSH = 1, MOD_MESH = 2, MOD_MD4 = 3, MOD_POLY = 4 } modtype_t;

typedef struct bmodel_s bmodel_t;
typedef struct polyModel_s polyModel_t;

typedef struct model_s {
	char		name[MAX_QPATH];
	modtype_t	type;
	int			index;
	int			dataSize;
	bmodel_t*	bmodel;
	md3Header_t* md3[MD3_MAX_LODS];
	md4Header_t* md4;
	polyModel_t* polymesh;
	void*		dxrMesh[MAX_DXR_FRAMES];
	int			numLods;
} model_t;

extern model_t*   r_worldModel;
extern char       map_name[512];

/* ------------------------------------------------------------------ */
/*  Shader (NeoRend DXR fields accessed by d3d12 raytrace mesh)        */
/* ------------------------------------------------------------------ */
typedef struct image_s { int texnum; } image_t;
typedef struct { image_t* image[8]; } textureBundle_t;
typedef struct shaderStage_s { textureBundle_t bundle[8]; } shaderStage_t;

typedef struct shader_s {
	char	 name[MAX_QPATH];
	int		 lightmapIndex;
	int		 index;
	int		 sortedIndex;
	float	 sort;
	qboolean defaultShader;
	int		 surfaceFlags;
	int		 contentFlags;
	qboolean isSky;
	/* NeoRend DXR atlas/rt fields */
	float	 atlas_x, atlas_y, atlas_width, atlas_height;
	qboolean alphaSurface;
	qboolean hasRaytracingReflection;
	shaderStage_t* stages[8];
	int			numUnfoggedPasses;
} shader_t;

/* ------------------------------------------------------------------ */
/*  Surface / msurface / BSP stubs                                     */
/* ------------------------------------------------------------------ */
typedef enum { SF_BAD, SF_SKIP, SF_FACE, SF_GRID, SF_TRIANGLES, SF_POLY, SF_MD3, SF_FLARE, SF_ENTITY, SF_DISPLAY_LIST, SF_NUM_SURFACE_TYPES } surfaceType_t;

#ifndef SF_SKIP
#define SF_SKIP 1
#define SF_GRID 3
#endif
#ifndef MAX_GRID_SIZE
#define MAX_GRID_SIZE 65
#endif

typedef struct msurface_s {
	int				 viewCount;
	struct shader_s* shader;
	int				 fogIndex;
	int				 bmodelindex;
	surfaceType_t*	 data;
	int				 surfaceType; /* compat */
} msurface_t;

typedef struct mnode_s mnode_t;
typedef struct mnode_s {
	int				contents;
	int				visframe;
	vec3_t			mins, maxs;
	struct mnode_s* parent;
	cplane_t*		plane;
	struct mnode_s* children[2];
	int				cluster;
	int				area;
	msurface_t**	firstmarksurface;
	int				nummarksurfaces;
} mnode_t;

/* drawVert_t from qfiles.h */

typedef struct srfTriangles_s {
	surfaceType_t surfaceType;
	int			  dlightBits[2];
	vec3_t		  bounds[2];
	vec3_t		  localOrigin;
	float		  radius;
	int			  numIndexes;
	int*		  indexes;
	int			  numVerts;
	drawVert_t*	  verts;
	/* NeoRend DXR fields accessed by mesh code */
	qboolean	  tangentsCalculated;
	int			  startMegaVertex;
	int			  startIndex;
	int			  startVertex;
} srfTriangles_t;

typedef struct srfGridMesh_s {
	surfaceType_t surfaceType;
	int			  dlightBits[2];
	int			  width;
	int			  height;
	float		  widthLodError[MAX_GRID_SIZE];
	float		  heightLodError[MAX_GRID_SIZE];
	drawVert_t*	  verts;
	vec3_t		  bounds[2];
	int			  startMegaVertex;
} srfGridMesh_t;

typedef struct srfSurfaceFace_s {
	surfaceType_t surfaceType;
	int			  numPoints;
	int			  numIndices;
	int			  ofsIndices;
	float		  points[1][8];
} srfSurfaceFace_t;

/* ------------------------------------------------------------------ */
/*  tess / backEnd stubs (NeoRend d3d12 mesh code references these)   */
/* ------------------------------------------------------------------ */
typedef struct {
	int		numVertexes;
	int		numIndexes;
	float*	xyz;
	int		dlightBits;
} shaderCommands_t;
extern shaderCommands_t tess;

typedef struct backEndState_s {
	int			smpFrame;
	trRefEntity_t*	currentEntity;
} backEndState_t;
extern backEndState_t backEnd;

/* ------------------------------------------------------------------ */
/*  Cvars / misc                                                       */
/* ------------------------------------------------------------------ */
extern cvar_t scr_fov;

typedef enum { LD_INFINITE, LD_INFINITE_SPEC, LD_AREA, LD_SPOT, LD_LIGHTSTYLE } lightDistanceType_t;

/* ------------------------------------------------------------------ */
/*  Engine callbacks                                                   */
/* ------------------------------------------------------------------ */
typedef struct {
	byte*	(*FatPVS)(vec3_t org, model_t* worldmodel);
	mnode_t*(*GetMapNodes)(void);
	qboolean(*inPVS)(const vec3_t p1, const vec3_t p2);
	void	(*FreeModel)(model_t* mod);
	model_t*(*LoadModel)(const char* name);
	int		(*FileSystem_Read)(const char* pathname, void* buffer, int bufSize);
	int		(*FileSystem_FileIsInPAK)(const char* name, int* checkSum);
} dxrt_engine_api_t;

void DXRT_SetEngineAPI(const dxrt_engine_api_t* api);

/* ------------------------------------------------------------------ */
/*  Compatibility shims (adapted to OERE2 refimport signatures)       */
/* ------------------------------------------------------------------ */
#ifndef PRINT_ALL
#define PRINT_ALL 0
#endif
#ifndef ERR_FATAL
#define ERR_FATAL 0
#endif
#define Com_Printf(...) ri.Printf(PRINT_ALL, __VA_ARGS__)
#define Com_Error(...)  ri.Error(ERR_FATAL, __VA_ARGS__)
#define Sys_Error(...)  ri.Error(ERR_FATAL, __VA_ARGS__)
#define FS_FreeFile(b)   ri.FS_FreeFile(b)
#define Mod_FreeAll()	/* no-op */

static inline int DXRT_FS_ReadFile(const char* name, void** buf) {
	if (!buf) return -1;
	*buf = NULL;
	if (ri.FS_ReadFile) {
		int len = ri.FS_ReadFile(name, buf);
		if (len >= 0 && *buf) return len;
	}
	/* disk fallback with path candidates */
	if (!name) return -1;
	std::vector<std::string> cands = { name };
	std::string n(name);
	std::string stripped = n;
	bool hadPrefix = false;
	if (stripped.rfind("base/", 0) == 0) { stripped = stripped.substr(5); hadPrefix = true; }
	else if (stripped.rfind("baseq3/", 0) == 0) { stripped = stripped.substr(7); hadPrefix = true; }
	if (hadPrefix) cands.push_back(stripped);
	char exeBuf[MAX_PATH] = {};
	if (GetModuleFileNameA(NULL, exeBuf, MAX_PATH)) {
		std::string exe(exeBuf);
		auto pos = exe.find_last_of("\\/");
		std::string dir = (pos == std::string::npos) ? "." : exe.substr(0, pos);
		cands.push_back(dir + "\\" + n);
		if (hadPrefix) {
			cands.push_back(dir + "\\base\\" + stripped);
			cands.push_back(dir + "\\" + stripped);
			cands.push_back(dir + "\\..\\src\\renderer_dx12_rtx\\" + stripped);
		}
		cands.push_back(dir + "\\..\\src\\renderer_dx12_rtx\\" + n);
	}
	for (auto& c : cands) {
		FILE* f = fopen(c.c_str(), "rb");
		if (!f) continue;
		fseek(f, 0, SEEK_END);
		long sz = ftell(f);
		fseek(f, 0, SEEK_SET);
		if (sz < 0) { fclose(f); continue; }
		if (!ri.Malloc) { fclose(f); continue; }
		void* b = ri.Malloc((int)sz + 1);
		if (!b) { fclose(f); continue; }
		fread(b, 1, (size_t)sz, f);
		((char*)b)[sz] = 0;
		fclose(f);
		*buf = b;
		return (int)sz;
	}
	return -1;
}
#define FS_ReadFile(a,b) DXRT_FS_ReadFile((a),(b))

inline void COM_StripExtension(const char *in, char *out) { COM_StripExtension(in, out, MAX_QPATH); }

/* NeoRend model_t alias used in d3d12 code */
typedef model_t qmodel_t;

/* ------------------------------------------------------------------ */
/*  tinydx / d3d12 externs                                             */
/* ------------------------------------------------------------------ */
struct tr_renderer;
struct tr_texture;
struct tr_render_target;
struct tr_buffer;
struct tr_descriptor_set;
struct tr_pipeline;
struct tr_shader_program;
struct tr_sampler;

extern tr_renderer*      renderer;
extern tr_render_target* uiRenderTarget;

extern int   m_frameIndex;
extern float sky_map_x, sky_map_y, sky_map_w, sky_map_h;
extern int   r_invalidateDXRData;
extern int   numWorldLights;

/* ------------------------------------------------------------------ */
/*  Function prototypes (d3d12_*.cpp, math/matrix.cpp)                */
/* ------------------------------------------------------------------ */
void GL_InitRaytracing(int width, int height);
void GL_WaitForPreviousFrame(void);
void GL_CreateTopLevelAccelerationStructs(bool forceUpdate);
void GL_InitCompositePass(tr_texture* albedo, tr_texture* light, tr_texture* compositeStaging, tr_texture* composite, tr_texture* uiTexture);
void GL_CompositePass(tr_texture* albedo, tr_texture* light, tr_texture* compositeStaging, tr_texture* composite, ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator);
void GL_InitClearPass(tr_texture* lightPass);
void GL_ClearLightPass(tr_texture* lightPass, ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator);
void GL_InitUI(void);
void GL_RenderUI(ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator);
void GL_UpdateUI(void);
void GL_BuildLightList(float x, float y, float z);
void GL_ClearLights(void);
void GL_RegisterWorldLight(refEntity_t* ent, float x, float y, float z, float radius,
	int lightStyle, float r, float g, float b, lightDistanceType_t attenuation);
void GL_FinishVertexBufferAllocation(void);
void GL_LoadMegaTexture(D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr);
void GL_InitMegaTextures(void);
void GL_RegisterTexture(const char* texturePath, int width, int height, byte* data);
void GL_LoadMegaNormalTexture(D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr);
void GL_CreateInstanceInfo(D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr);
void GL_FindMegaTile(const char* name, float& x, float& y, float& width, float& height);
void DXRT_RegisterWorldTexture(const char* logicalName, const char* imageName);
void GL_Upload32(int textureId, unsigned* data, int width, int height, int mipmap, int alpha);
void GL_DispatchRays(const vec3_t vieworg);

/* math/matrix.cpp (included in unity build) */
void create_brush_matrix(float* matrix, refEntity_t* e, qboolean enableLeftHanded);
void create_entity_matrix(float* matrix, refEntity_t* e, qboolean enableLeftHanded);
void create_projection_matrix(float matrix[16], float znear, float zfar, float fov_x, float fov_y);
void create_view_matrix(float* matrix, float* vieworg, vec3_t viewaxis[3]);
void inverse(const float* m, float* inv);
void mult_matrix_matrix(float* p, const float* a, const float* b);
void mult_matrix_vector(float* p, const float* a, const float* b);

/* ------------------------------------------------------------------ */
/*  Public entry point                                                 */
/* ------------------------------------------------------------------ */
refexport_t* GetRefAPI(int apiVersion, refimport_t* rimp);
