// d3d12_raytrace_cleanup.cpp
//

#include "d3d12_local.h"
#include "nv_helpers_dx12/RaytracingPipelineGenerator.h"
#include "nv_helpers_dx12/RootSignatureGenerator.h"
#include "nv_helpers_dx12/BottomLevelASGenerator.h"
#include "nv_helpers_dx12/TopLevelASGenerator.h"
#include "nv_helpers_dx12/ShaderBindingTableGenerator.h"

extern ComPtr<ID3D12Resource> m_vertexBuffer;
extern bool					  raytracingDataInit;

/*
============================
RE_ShutdownRaytracingMap
============================
*/
void						  RE_ShutdownRaytracingMap()
{
	r_invalidateDXRData = 0;

	// Don't clean up any data until the previous frame is done rendering!
	GL_WaitForPreviousFrame();

	raytracingDataInit = false;

	// Remove all the models.
	Mod_FreeAll();

	// Clear all the lights.
	GL_ClearLights();

	// Clear the scene vertexes.
	sceneVertexes.clear();

	// Each mesh owns the COM references to its acceleration structure.
	for (auto* mesh : dxrMeshList) delete mesh;
	dxrMeshList.clear();
	m_vertexBuffer.Reset();
}
