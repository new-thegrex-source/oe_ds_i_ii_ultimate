#pragma once

#include <cstddef>
#include <string>
#include <vector>

/* CPU-side representation of Doom 3's compiled map render world (.proc).
 * Kept independent from the Q3 BSP structs so both formats can coexist in the
 * DX12 renderer without sharing their parsers or lifetime rules. */
struct dxrtId4Vertex_t {
	float xyz[3];
	float st[2];
	float normal[3];
};

struct dxrtId4Surface_t {
	std::string material;
	std::vector<dxrtId4Vertex_t> vertices;
	std::vector<int> indexes;
};

struct dxrtId4Model_t {
	std::string name;
	std::vector<dxrtId4Surface_t> surfaces;
};

struct dxrtId4Portal_t {
	int areaA = 0;
	int areaB = 0;
	std::vector<float> points; /* xyz triplets */
};

struct dxrtId4AreaNode_t {
	float plane[4] = {};
	int children[2] = {};
};

struct dxrtId4World_t {
	std::vector<dxrtId4Model_t> models;
	std::vector<dxrtId4Portal_t> portals;
	std::vector<dxrtId4AreaNode_t> areaNodes;
	int numAreas = 0;
};

bool DXRT_ParseIdTech4Proc(const char* data, size_t length,
	dxrtId4World_t* world, std::string* error);
void DXRT_LoadWorldIdTech4Proc(const char* name);
void DXRT_ClearIdTech4Lighting();
bool DXRT_IdTech4LightingActive();
bool DXRT_WorldSpriteDepth();
bool DXRT_IdTech4EntityToken(char* token, int size);
void DXRT_SubmitIdTech4Lights();

struct dxrMesh_t;
constexpr int DXRT_MAX_GRASS_BATCHES = 32;
struct DxrtGrassBatch { dxrMesh_t* mesh; float floorZ, phase; };
const std::vector<DxrtGrassBatch>& DXRT_GrassBatches();

struct DxrtWallSpan { float x,y,dx,dy,low,high; };
const std::vector<DxrtWallSpan>& DXRT_Oe2Walls();
