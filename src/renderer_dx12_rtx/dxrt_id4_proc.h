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
// Camera constant registers c28-c30 in Hit.hlsl. Direction points towards the source.
struct DxrtSkyLight {
	float direction[3]{}, diskSlope = 0;
	float irradiance[3]{}, strength = 0;
	float atlasOrigin[2]{};
};
DxrtSkyLight DXRT_WorldSkyLight();
bool DXRT_WorldSpriteDepth();
bool DXRT_IdTech4EntityToken(char* token, int size);
void DXRT_SubmitIdTech4Lights();
struct dxrVertex_t;
bool DXRT_ModelMaterial(const char* shader, dxrVertex_t& layout);

struct dxrMesh_t;
constexpr int DXRT_MAX_GRASS_BATCHES = 32;
struct DxrtGrassBatch { dxrMesh_t* mesh; float floorZ, phase; };
const std::vector<DxrtGrassBatch>& DXRT_GrassBatches();

struct DxrtTree { float x, y, width, height, yaw; int palette; };
struct DxrtForest {
	std::vector<DxrtTree> trees;
	int zones[32][32]{};
	int Palette(float x, float y) const {
		return x >= 0 && x < 2048 && y <= 0 && y > -2048 ? zones[int(-y/64)][int(x/64)] : 0;
	}
	dxrMesh_t* sprites[2]{};
	dxrMesh_t* models[2]{};
};
const DxrtForest& DXRT_DarkForest();

struct DxrtWallSpan { float x,y,dx,dy,low,high; };
const std::vector<DxrtWallSpan>& DXRT_Oe2Walls();
