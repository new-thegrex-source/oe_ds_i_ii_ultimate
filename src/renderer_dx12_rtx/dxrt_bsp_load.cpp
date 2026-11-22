/* dxrt_bsp_load.cpp - isolated BSP -> DXR world mesh loader for renderer_dx12_rtx.
 * Reads Q3/IBSP via ri.FS_ReadFile and builds dxrMeshList[0] (world BLAS source).
 * Does NOT touch src/renderer/tr_*.c or the GL renderer. */
#include "d3d12/d3d12_local.h"
#include <string.h>
#include <string>

extern void DXRT_LoadWorldBSP(const char* name);

static inline float Q_rsqrt_safe(float f) { return f > 0.f ? 1.f / sqrtf(f) : 0.f; }

static void DXRT_Normalize3(const float* in, float* out)
{
	float len2 = in[0]*in[0] + in[1]*in[1] + in[2]*in[2];
	float il = len2 > 1e-12f ? 1.f / sqrtf(len2) : 0.f;
	out[0] = in[0]*il; out[1] = in[1]*il; out[2] = in[2]*il;
}

static bool DXRT_GetAtlasTile(const char* name, float tile[4])
{
	if (!name || !name[0]) return false;
	DXRT_RegisterWorldTexture(name, name);
	GL_FindMegaTile(name, tile[0], tile[1], tile[2], tile[3]);
	return tile[0] >= 0.0f && tile[1] >= 0.0f && tile[2] > 0.0f && tile[3] > 0.0f;
}

static void DXRT_AppendQ3Vertex(const drawVert_t* src, const float* tile)
{
	dxrVertex_t out = {};
	memcpy(out.xyz, src->xyz, sizeof(out.xyz));
	out.st[0] = src->st[0];
	out.st[1] = src->st[1];
	DXRT_Normalize3(src->normal, out.normal);
	if (tile) memcpy(out.vtinfo, tile, sizeof(float) * 4);
	else out.vtinfo[0] = -1.0f;
	sceneVertexes.push_back(out);
}

static drawVert_t DXRT_BezierVertex(const drawVert_t* p0, const drawVert_t* p1,
	const drawVert_t* p2, float t)
{
	const float a = (1.0f - t) * (1.0f - t);
	const float b = 2.0f * (1.0f - t) * t;
	const float c = t * t;
	drawVert_t out = {};
	for (int i = 0; i < 3; ++i) {
		out.xyz[i] = p0->xyz[i] * a + p1->xyz[i] * b + p2->xyz[i] * c;
		out.normal[i] = p0->normal[i] * a + p1->normal[i] * b + p2->normal[i] * c;
	}
	for (int i = 0; i < 2; ++i) out.st[i] = p0->st[i] * a + p1->st[i] * b + p2->st[i] * c;
	return out;
}

static drawVert_t DXRT_BezierPatchVertex(const drawVert_t* control, int width, int x, int y, float u, float v)
{
	drawVert_t rows[3];
	for (int row = 0; row < 3; ++row) {
		const drawVert_t* p = &control[(y + row) * width + x];
		rows[row] = DXRT_BezierVertex(&p[0], &p[1], &p[2], u);
	}
	return DXRT_BezierVertex(&rows[0], &rows[1], &rows[2], v);
}

static bool DXRT_AppendQ3Patch(const drawVert_t* verts, int totalVerts,
	const dsurface_t* face, const float* tile, dxrMesh_t* mesh)
{
	const int width = face->patchWidth;
	const int height = face->patchHeight;
	if (width < 3 || height < 3 || !(width & 1) || !(height & 1) ||
		face->firstVert < 0 || face->firstVert + width * height > totalVerts) return false;
	const drawVert_t* control = verts + face->firstVert;
	const int steps = 4;
	for (int patchY = 0; patchY + 2 < height; patchY += 2) {
		for (int patchX = 0; patchX + 2 < width; patchX += 2) {
			drawVert_t grid[(steps + 1) * (steps + 1)];
			for (int y = 0; y <= steps; ++y) {
				for (int x = 0; x <= steps; ++x) {
					grid[y * (steps + 1) + x] = DXRT_BezierPatchVertex(control, width,
						patchX, patchY, (float)x / steps, (float)y / steps);
				}
			}
			for (int y = 0; y < steps; ++y) {
				for (int x = 0; x < steps; ++x) {
					const drawVert_t* a = &grid[y * (steps + 1) + x];
					const drawVert_t* b = &grid[(y + 1) * (steps + 1) + x];
					const drawVert_t* c = &grid[(y + 1) * (steps + 1) + x + 1];
					const drawVert_t* d = &grid[y * (steps + 1) + x + 1];
					DXRT_AppendQ3Vertex(a, tile); DXRT_AppendQ3Vertex(b, tile); DXRT_AppendQ3Vertex(c, tile);
					DXRT_AppendQ3Vertex(a, tile); DXRT_AppendQ3Vertex(c, tile); DXRT_AppendQ3Vertex(d, tile);
					mesh->numSceneVertexes += 6;
				}
			}
		}
	}
	return true;
}

void DXRT_LoadWorldBSP(const char* name)
{
	if (!name || !name[0]) return;
	ri.Printf(PRINT_ALL, "DXRT: LoadWorldBSP '%s'\n", name);

	void* buf = NULL;
	int len = FS_ReadFile(name, &buf);
	if (len <= (int)sizeof(dheader_t) || !buf) {
		if (buf) FS_FreeFile(buf);
		ri.Printf(PRINT_ALL, "DXRT: LoadWorldBSP failed to read '%s'\n", name);
		return;
	}
	dheader_t* header = (dheader_t*)buf;
	if (header->ident != BSP_IDENT || header->version != BSP_VERSION) {
		ri.Printf(PRINT_ALL, "DXRT: LoadWorldBSP '%s' bad ident/version (%d/%d)\n", name, header->ident, header->version);
		FS_FreeFile(buf);
		return;
	}

	auto lumpBase = [&](int lump, int& count, int stride) -> byte* {
		int ofs = header->lumps[lump].fileofs;
		int sz = header->lumps[lump].filelen;
		if (ofs < 0 || sz < 0 || ofs + sz > len || stride <= 0) { count = 0; return NULL; }
		count = sz / stride;
		return (byte*)buf + ofs;
	};

	int numVerts=0, numMeshVerts=0, numFaces=0, numShaders=0;
	drawVert_t* verts = (drawVert_t*)lumpBase(LUMP_DRAWVERTS, numVerts, sizeof(drawVert_t));
	int* meshVerts = (int*)lumpBase(LUMP_DRAWINDEXES, numMeshVerts, sizeof(int));
	dsurface_t* faces = (dsurface_t*)lumpBase(LUMP_SURFACES, numFaces, sizeof(dsurface_t));
	dshader_t* shaders = (dshader_t*)lumpBase(LUMP_SHADERS, numShaders, sizeof(dshader_t));

	if (!verts || !faces || numVerts <= 0 || numFaces <= 0) {
		ri.Printf(PRINT_ALL, "DXRT: LoadWorldBSP '%s' missing geometry lumps\n", name);
		FS_FreeFile(buf);
		return;
	}

	/* replace world mesh slot 0 (minimal: first-load safe; full reload cleanup TODO) */
	dxrMesh_t* mesh = new dxrMesh_t();
	if (dxrMeshList.empty()) sceneVertexes.clear();
	if (dxrMeshList.empty()) dxrMeshList.push_back(mesh);
	else dxrMeshList[0] = mesh;
	mesh->startSceneVertex = (int)sceneVertexes.size();
	mesh->numSceneVertexes = 0;
	mesh->alphaSurface = qfalse;

	int tris = 0, skippedPatches = 0, skipped = 0, missingTextures = 0;
	for (int i = 0; i < numFaces; i++) {
		dsurface_t* f = &faces[i];
		char shaderName[MAX_QPATH] = { 0 };
		float tile[4] = { -1.f, 0.f, 0.f, 0.f };
		bool hasTile = false;
		if (shaders && f->shaderNum >= 0 && f->shaderNum < numShaders) {
			strncpy(shaderName, shaders[f->shaderNum].shader, sizeof(shaderName) - 1);
			hasTile = DXRT_GetAtlasTile(shaderName, tile);
		}
		if (!hasTile) ++missingTextures;

		if (f->surfaceType == MST_PLANAR || f->surfaceType == MST_TRIANGLE_SOUP) {
			if (!meshVerts || f->firstVert < 0 || f->numVerts <= 0 || f->firstVert + f->numVerts > numVerts ||
				f->firstIndex < 0 || f->numIndexes < 3 || f->firstIndex + f->numIndexes > numMeshVerts) { skipped++; continue; }
			for (int idx = 0; idx + 2 < f->numIndexes; idx += 3) {
				int mi = f->firstIndex + idx;
				int a = meshVerts[mi+0], b = meshVerts[mi+1], c = meshVerts[mi+2];
				if (a < 0 || a >= f->numVerts || b < 0 || b >= f->numVerts || c < 0 || c >= f->numVerts) continue;
				DXRT_AppendQ3Vertex(&verts[f->firstVert + a], hasTile ? tile : NULL);
				DXRT_AppendQ3Vertex(&verts[f->firstVert + b], hasTile ? tile : NULL);
				DXRT_AppendQ3Vertex(&verts[f->firstVert + c], hasTile ? tile : NULL);
				mesh->numSceneVertexes += 3;
				tris++;
			}
		} else if (f->surfaceType == MST_PATCH) {
			const int before = mesh->numSceneVertexes;
			if (!DXRT_AppendQ3Patch(verts, numVerts, f, hasTile ? tile : NULL, mesh)) skippedPatches++;
			else tris += (mesh->numSceneVertexes - before) / 3;
		} else {
			skipped++;
		}
	}
	mesh->numSceneVertexes = (int)sceneVertexes.size() - mesh->startSceneVertex;

	if (dxrMeshList.empty()) dxrMeshList.push_back(mesh);
	else dxrMeshList[0] = mesh;

	ri.Printf(PRINT_ALL, "DXRT: LoadWorldBSP '%s': verts=%d faces=%d tris=%d patchesSkipped=%d skipped=%d missingTextures=%d sceneVerts=%d\n",
		name, numVerts, numFaces, tris, skippedPatches, skipped, missingTextures, mesh->numSceneVertexes);

	FS_FreeFile(buf);
	r_invalidateDXRData = 1;
}
