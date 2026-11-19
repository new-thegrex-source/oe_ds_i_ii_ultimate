/* dxrt_bsp_load.cpp - isolated BSP -> DXR world mesh loader for renderer_dx12_rtx.
 * Reads Q3/IBSP via ri.FS_ReadFile and builds dxrMeshList[0] (world BLAS source).
 * Does NOT touch src/renderer/tr_*.c or the GL renderer. */
#include "d3d12/d3d12_local.h"
#include <string.h>

extern void DXRT_LoadWorldBSP(const char* name);

static inline float Q_rsqrt_safe(float f) { return f > 0.f ? 1.f / sqrtf(f) : 0.f; }

static void DXRT_Normalize3(const float* in, float* out)
{
	float len2 = in[0]*in[0] + in[1]*in[1] + in[2]*in[2];
	float il = len2 > 1e-12f ? 1.f / sqrtf(len2) : 0.f;
	out[0] = in[0]*il; out[1] = in[1]*il; out[2] = in[2]*il;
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
	(void)shaders;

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

	int tris = 0, skippedPatches = 0, skipped = 0;
	for (int i = 0; i < numFaces; i++) {
		dsurface_t* f = &faces[i];
		if (f->surfaceType == MST_PLANAR || f->surfaceType == MST_TRIANGLE_SOUP) {
			if (!meshVerts || f->firstVert < 0 || f->numVerts <= 0 || f->numIndexes < 3) { skipped++; continue; }
			int base = (int)sceneVertexes.size() - mesh->startSceneVertex;
			for (int v = 0; v < f->numVerts; v++) {
				int vi = f->firstVert + v;
				if (vi < 0 || vi >= numVerts) { vi = 0; }
				drawVert_t* sv = &verts[vi];
				dxrVertex_t dv = {};
				dv.xyz[0] = sv->xyz[0]; dv.xyz[1] = sv->xyz[1]; dv.xyz[2] = sv->xyz[2];
				dv.st[0] = sv->st[0]; dv.st[1] = sv->st[1]; dv.st[2] = 0.f;
				dv.normal[0] = sv->normal[0]; dv.normal[1] = sv->normal[1]; dv.normal[2] = sv->normal[2];
				dv.vtinfo[0] = 1.f; dv.vtinfo[1] = 0.f; dv.vtinfo[2] = 0.f; dv.vtinfo[3] = 0.f;
				sceneVertexes.push_back(dv);
			}
			for (int idx = 0; idx + 2 < f->numIndexes; idx += 3) {
				int mi = f->firstIndex + idx;
				if (mi < 0 || mi + 2 >= numMeshVerts) continue;
				int a = meshVerts[mi+0], b = meshVerts[mi+1], c = meshVerts[mi+2];
				if (a < 0 || a >= f->numVerts || b < 0 || b >= f->numVerts || c < 0 || c >= f->numVerts) continue;
				mesh->meshIndexes.push_back(base + a);
				mesh->meshIndexes.push_back(base + b);
				mesh->meshIndexes.push_back(base + c);
				tris++;
			}
		} else if (f->surfaceType == MST_PATCH) {
			skippedPatches++;
		} else {
			skipped++;
		}
	}
	mesh->numSceneVertexes = (int)sceneVertexes.size() - mesh->startSceneVertex;

	if (dxrMeshList.empty()) dxrMeshList.push_back(mesh);
	else dxrMeshList[0] = mesh;

	ri.Printf(PRINT_ALL, "DXRT: LoadWorldBSP '%s': verts=%d faces=%d tris=%d patchesTodo=%d skipped=%d sceneVerts=%d\n",
		name, numVerts, numFaces, tris, skippedPatches, skipped, mesh->numSceneVertexes);

	FS_FreeFile(buf);
	r_invalidateDXRData = 1;
}