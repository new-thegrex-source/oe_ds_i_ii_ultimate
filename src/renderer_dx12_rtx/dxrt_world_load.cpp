#include "d3d12/d3d12_local.h"
#include "dxrt_id4_proc.h"

#include <string>

extern void DXRT_LoadWorldBSP(const char* name);

namespace {

static std::string DXRT_ReplaceExtension(const char* name, const char* extension) {
	std::string path(name ? name : "");
	const size_t slash = path.find_last_of("/\\");
	const size_t dot = path.find_last_of('.');
	if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) path.resize(dot);
	path += extension;
	return path;
}

static bool DXRT_HasExtension(const char* name, const char* extension) {
	if (!name || !extension) return false;
	const char* dot = strrchr(name, '.');
	return dot && !Q_stricmp(dot, extension);
}

static bool DXRT_IsSupportedQ3BSP(const char* name) {
	void* file = nullptr;
	const int length = FS_ReadFile(name, &file);
	if (length < (int)sizeof(dheader_t) || !file) {
		if (file) FS_FreeFile(file);
		return false;
	}
	const dheader_t* header = (const dheader_t*)file;
	const bool supported = header->ident == BSP_IDENT && header->version == BSP_VERSION;
	FS_FreeFile(file);
	return supported;
}

static bool DXRT_FileExists(const char* name) {
	void* file = nullptr;
	const int length = FS_ReadFile(name, &file);
	if (file) FS_FreeFile(file);
	return length > 0;
}

} // namespace

/* Format dispatch lives at the renderer boundary. Q3 BSP keeps using its
 * existing loader unchanged; id Tech 4 .proc is selected only when explicitly
 * requested or when a requested .bsp has no valid IBSP header and its matching
 * compiled render-world file exists. */
void DXRT_LoadWorld(const char* name) {
	DXRT_ClearIdTech4Lighting();
	if (!name || !name[0]) return;
	if (DXRT_HasExtension(name, ".proc")) {
		DXRT_LoadWorldIdTech4Proc(name);
		return;
	}

	std::string q3Path = name;
	if (!DXRT_HasExtension(name, ".bsp")) q3Path = DXRT_ReplaceExtension(name, ".bsp");
	if (DXRT_IsSupportedQ3BSP(q3Path.c_str())) {
		DXRT_LoadWorldBSP(q3Path.c_str());
		return;
	}

	const std::string procPath = DXRT_ReplaceExtension(name, ".proc");
	if (DXRT_FileExists(procPath.c_str())) {
		DXRT_LoadWorldIdTech4Proc(procPath.c_str());
		return;
	}

	/* Keep the legacy error path for malformed/missing Q3 maps. */
	DXRT_LoadWorldBSP(q3Path.c_str());
}
