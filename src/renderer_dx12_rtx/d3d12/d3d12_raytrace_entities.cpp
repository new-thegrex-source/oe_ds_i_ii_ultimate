// d3d12_raytrace_entities.cpp
//

#include "d3d12_local.h"
#include "nv_helpers_dx12/BottomLevelASGenerator.h"
#include "nv_helpers_dx12/TopLevelASGenerator.h"
#include "../dxrt_id4_proc.h"
#include <cmath>
#include <vector>

constexpr int firstGrassInstance = MAX_ENTITIES + 1; // Slot zero is the world.
constexpr int worldCutoutInstance = firstGrassInstance + DXRT_MAX_GRASS_BATCHES;
constexpr int firstTreeInstance = worldCutoutInstance + 1;
constexpr int MAX_VISEDICTS = firstTreeInstance + 3 * 2; // trunk and crown for each original palette
constexpr int grassLayers[] = {0, 1, 3, 6, 10};

nv_helpers_dx12::TopLevelASGenerator m_topLevelASGenerator;
AccelerationStructureBuffers		 m_topLevelASBuffers;

std::vector<trRefEntity_t*>			 r_dxrEntities;

int									 r_currentDxrEntities = -1;

struct dxrMeshIntance_t
{
	int startVertex;
	int forestPalette;
};

dxrMeshIntance_t				meshInstanceData[MAX_VISEDICTS];

ComPtr<ID3D12Resource>			m_instanceProperties;

D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
void							GL_CreateInstanceInfo( D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr )
{
	uint32_t bufferSize = ROUND_UP( static_cast<uint32_t>( MAX_VISEDICTS ) * sizeof( dxrMeshIntance_t ), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT );

	// Create the constant buffer for all matrices
	m_instanceProperties = nv_helpers_dx12::CreateBuffer( m_device.Get(), bufferSize, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, nv_helpers_dx12::kUploadHeapProps );

	srvDesc.Shader4ComponentMapping	   = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.Format					   = DXGI_FORMAT_UNKNOWN;
	srvDesc.ViewDimension			   = D3D12_SRV_DIMENSION_BUFFER;
	srvDesc.Buffer.FirstElement		   = 0;
	srvDesc.Buffer.NumElements		   = MAX_VISEDICTS;
	srvDesc.Buffer.StructureByteStride = sizeof( dxrMeshIntance_t );
	srvDesc.Buffer.Flags			   = D3D12_BUFFER_SRV_FLAG_NONE;
	// Write the per-instance properties buffer view in the heap
	m_device->CreateShaderResourceView( m_instanceProperties.Get(), &srvDesc, srvPtr );
}

int GL_GetCurrentFrame( trRefEntity_t* currententity, int frame )
{
	// int				pose, numposes;
	// float			interval;
	//
	// if(currententity->model->type != mod_alias) {
	//	return 0;
	// }
	//
	// aliashdr_t *paliashdr = (aliashdr_t*)Mod_Extradata(currententity->model);
	//
	// if ((frame >= paliashdr->numframes) || (frame < 0))
	//{
	//	Con_DPrintf("R_AliasSetupFrame: no such frame %d\n", frame);
	//	frame = 0;
	// }
	//
	// pose = paliashdr->frames[frame].firstpose;
	// numposes = paliashdr->frames[frame].numposes;
	//
	// if (numposes > 1)
	//{
	//	interval = paliashdr->frames[frame].interval;
	//	pose += (int)(cl.time / interval) % numposes;
	// }

	return frame;
}

static void AddDarkForest(const DxrtForest& forest)
{
	using namespace DirectX;
	if (forest.trees.empty() || (tr.dxr_refdef.rdflags & RDF_NOWORLDMODEL)) return;
	const bool models = ri.Cvar_Get("oe_replaceSpritesWithModels", "1", CVAR_ARCHIVE)->integer &&
		forest.models[0] && forest.models[1] && forest.models[0]->buffers.pResult && forest.models[1]->buffers.pResult;
	const auto* meshes = models ? forest.models : forest.sprites;
	for (int part = 0; part < 2; ++part) {
		if (!meshes[part]->buffers.pResult) return;
		for (int zone = 0; zone < 3; ++zone)
			meshInstanceData[firstTreeInstance + 2*zone + part] = {meshes[part]->startSceneVertex, zone};
	}
	const auto& eye = tr.dxr_refdef.vieworg;
	for (const auto& tree : forest.trees) {
		const float angle = models ? tree.yaw : std::atan2(eye[1]-tree.y, eye[0]-tree.x);
		const auto transform = XMMatrixScaling(tree.width, tree.width, tree.height) *
			XMMatrixRotationZ(angle) * XMMatrixTranslation(tree.x, tree.y, -.35f);
		const auto trunk = XMMatrixTranslation(0, 0, models ? -3.f : 0.f) * transform;
		const auto crown = XMMatrixTranslation(0, models ? 1.f : -2.f, models ? 45.f : 49.f) * transform;
		const int slot = firstTreeInstance + tree.palette * 2;
		m_topLevelASGenerator.AddInstance(meshes[0]->buffers.pResult.Get(), trunk, slot, 0xFD);
		m_topLevelASGenerator.AddInstance(meshes[1]->buffers.pResult.Get(), crown, slot + 1, 0xFD);
	}
}

void GL_CreateTopLevelAccelerationStructs( bool forceUpdate )
{
	// Add in the entities.
	int numProcessedEntities = 1;

	int dxrNumEnt = tr.dxr_refdef.num_entities;
	if (dxrNumEnt < 0) dxrNumEnt = 0;
	if (dxrNumEnt > MAX_ENTITIES) dxrNumEnt = MAX_ENTITIES;
	for( int i = 0; i < dxrNumEnt; i++ )
	{
		trRefEntity_t* currententity = &tr.dxr_refdef.entities[i];
		int hModel = currententity ? currententity->e.hModel : 0;
		if (hModel <= 0 || hModel >= tr.numModels || hModel >= MAX_MOD_KNOWN) continue;
		model_t* qmodel = tr.models[hModel];
		if (!qmodel) continue;

		if( currententity->e.renderfx & RF_THIRD_PERSON )
		{
			continue;
		}

		int frame = GL_GetCurrentFrame( currententity, currententity->e.frame );
		if (frame < 0) frame = 0;
		if (frame >= MAX_DXR_FRAMES) frame = 0;
		dxrMesh_t* mesh = ( dxrMesh_t* )qmodel->dxrMesh[frame];
		if( mesh == NULL )
		{
			continue;
		}

		switch( qmodel->type )
		{
			case MOD_BRUSH:
				create_brush_matrix( &currententity->dxrTransform[0], &currententity->e, qfalse );
				numProcessedEntities++;
				break;
			case MOD_POLY:
			case MOD_MESH:
				create_entity_matrix( &currententity->dxrTransform[0], &currententity->e, qfalse );
				numProcessedEntities++;
				break;
		}
	}

	// Add the view entity
	//{
	//	trRefEntity_t* currententity = &cl.viewent;
	//	if (currententity->model)
	//	{
	//		dxrMesh_t* mesh = (dxrMesh_t*)currententity->model->dxrModel[GL_GetCurrentFrame(currententity, currententity->frame)];
	//		create_entity_matrix(&currententity->dxrTransform[0], currententity, false);
	//	}
	//}

	bool onlyUpdate		 = false; // (numProcessedEntities == r_currentDxrEntities);
	r_currentDxrEntities = numProcessedEntities;

	if( !onlyUpdate || forceUpdate )
	{
		m_topLevelASGenerator.Clear();

		// Add in the BSP world.
		extern dxrMesh_t* DXRT_ActiveWorldMesh();
		dxrMesh_t* world = DXRT_ActiveWorldMesh();
		static const DirectX::XMMATRIX worldmatrix = DirectX::XMMatrixIdentity();
		if (world && world->buffers.pResult)
		{
			meshInstanceData[0].startVertex = world->startSceneVertex;
			m_topLevelASGenerator.AddInstance( world->buffers.pResult.Get(), worldmatrix, 0, 0xFD );
		}
		extern dxrMesh_t* DXRT_ActiveWorldCutouts();
		dxrMesh_t* cutouts = DXRT_ActiveWorldCutouts();
		if (cutouts && cutouts->buffers.pResult) {
			meshInstanceData[worldCutoutInstance].startVertex = cutouts->startSceneVertex;
			m_topLevelASGenerator.AddInstance(cutouts->buffers.pResult.Get(), worldmatrix, worldCutoutInstance, 0xFD);
		}

		if (world) AddDarkForest(DXRT_DarkForest());
		if (world && DXRT_IdTech4LightingActive()) {
			const float seconds = float(ri.Milliseconds() % 120000) * (1.0f / 1000.0f);
			int instance = firstGrassInstance;
			const int density = ri.Cvar_Get("r_oeGrassDensity", "3", CVAR_ARCHIVE)->integer;
			const int blades = grassLayers[std::clamp(density, 0, 4)];
			for (const auto& batch : DXRT_GrassBatches()) {
				if (!batch.mesh->buffers.pResult) continue;
				// The blade mesh starts at z=0. Shear along the wind and then translate
				// to the floor, keeping roots fixed without rebuilding the grass BLAS.
				const float gust = 0.15f * std::sin(seconds * 3.14159265f + batch.phase) +
					0.055f * std::sin(seconds * 6.28318531f + batch.phase);
				meshInstanceData[instance].startVertex = batch.mesh->startSceneVertex;
				for (int layer = 0; layer < blades; ++layer) {
					const float azimuth = layer * 2.39996323f + batch.phase;
					const float radius = .195f * std::sqrt(float(layer));
					const float height = 1.f - .55f * radius + .07f * std::sin(azimuth * 3);
					const auto wind = DirectX::XMMatrixSet(
						1, 0, 0, 0, 0, 1, 0, 0,
						radius * std::cos(azimuth) + gust * height,
						radius * std::sin(azimuth) + gust * .45f, height, 0,
						radius * 3.f * std::cos(azimuth + 1.4f),
                        radius * 3.f * std::sin(azimuth + 1.4f), batch.floorZ, 1);
					m_topLevelASGenerator.AddInstance(batch.mesh->buffers.pResult.Get(), wind, instance, 0x01);
				}
				++instance;
			}
		}

		int dxrNumEnt = tr.dxr_refdef.num_entities;
		if (dxrNumEnt < 0) dxrNumEnt = 0;
		if (dxrNumEnt > MAX_ENTITIES) dxrNumEnt = MAX_ENTITIES;
		for( int i = 0; i < dxrNumEnt; i++ )
		{
			trRefEntity_t* currententity = &tr.dxr_refdef.entities[i];
			int hModel = currententity ? currententity->e.hModel : 0;
			if (hModel <= 0 || hModel >= tr.numModels || hModel >= MAX_MOD_KNOWN) continue;
			model_t* qmodel = tr.models[hModel];
			if (!qmodel) continue;

			if( currententity->e.renderfx & RF_THIRD_PERSON )
			{
				continue;
			}

			int frame = GL_GetCurrentFrame( currententity, currententity->e.frame );
			if (frame < 0) frame = 0;
			if (frame >= MAX_DXR_FRAMES) frame = 0;
			dxrMesh_t* mesh = ( dxrMesh_t* )qmodel->dxrMesh[frame];
			if( mesh == NULL || !mesh->buffers.pResult )
			{
				continue;
			}

			const auto& forest = DXRT_DarkForest();
			const bool tree = !forest.trees.empty() &&
				(!_strnicmp(qmodel->name, "models/oe2hd/tree/", 18) || !_strnicmp(qmodel->name, "models/oe2hd/hollow/", 20));
			const auto& pos = currententity->e.origin;
			meshInstanceData[i+1] = {mesh->startSceneVertex, tree ? forest.Palette(pos[0], pos[1]) : 0};

			switch( qmodel->type )
			{
				case MOD_POLY:
				case MOD_BRUSH:
				case MOD_MESH:
					// if (!currententity->skipShadows)
					{
						const int foreground = RF_FIRST_PERSON | RF_DEPTHHACK;
						const int mask = (currententity->e.renderfx & foreground) == foreground ? 0x02 : 0xFD;
						// Engine float arrays do not guarantee XMMATRIX alignment.
                        DirectX::XMMATRIX transform;
                        memcpy(&transform, currententity->dxrTransform, sizeof(transform));
                        m_topLevelASGenerator.AddInstance(mesh->buffers.pResult.Get(), transform, i + 1, mask);
					}
					// else
					//{
					//	m_topLevelASGenerator.AddInstance(mesh->buffers.pResult.Get(), (DirectX::XMMATRIX&)currententity->dxrTransform, i + 1, 0x20);
					// }
					break;
			}
		}

		// Add the view entity
		//{
		//	entity_t* currententity = &cl.viewent;
		//	if (currententity->model)
		//	{
		//		dxrMesh_t* mesh = (dxrMesh_t*)currententity->model->dxrModel[GL_GetCurrentFrame(currententity, currententity->frame)];
		//		meshInstanceData[cl_numvisedicts + 1].startVertex = mesh->startSceneVertex;
		//		m_topLevelASGenerator.AddInstance(mesh->buffers.pResult.Get(), (DirectX::XMMATRIX&)currententity->dxrTransform, cl_numvisedicts + 1, 0);
		//	}
		//}

		// Update our instance info.
		if( m_instanceProperties != nullptr )
		{
			dxrMeshIntance_t* current = nullptr;

			CD3DX12_RANGE	  readRange( 0, 0 ); // We do not intend to read from this resource on the CPU.
			ThrowIfFailed( m_instanceProperties->Map( 0, &readRange, reinterpret_cast<void**>( &current ) ) );

			for( int d = 0; d < MAX_VISEDICTS; d++ )
			{
				memcpy( current, &meshInstanceData[d], sizeof( dxrMeshIntance_t ) );
				current++;
			}
			m_instanceProperties->Unmap( 0, nullptr );
		}

		// Size once per world, including both world meshes, the maximum dynamic
		// entity count, and all vegetation even if density changes mid-level.
		if (forceUpdate || !m_topLevelASBuffers.pResult || !m_topLevelASBuffers.pScratch || !m_topLevelASBuffers.pInstanceDesc)
		{
			UINT64 scratchSize = 0, resultSize = 0, instanceDescsSize = 0;
			const UINT capacity = static_cast<UINT>(2 + MAX_ENTITIES +
				2 * DXRT_DarkForest().trees.size() + grassLayers[4] * DXRT_GrassBatches().size());
			m_topLevelASGenerator.ComputeASBufferSizes( m_device.Get(), false, &scratchSize, &resultSize, &instanceDescsSize, capacity );
			if (resultSize > 0) {
				m_topLevelASBuffers.pScratch =
					nv_helpers_dx12::CreateBuffer( m_device.Get(), (scratchSize > 0 ? scratchSize : 1), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nv_helpers_dx12::kDefaultHeapProps );
				m_topLevelASBuffers.pResult = nv_helpers_dx12::CreateBuffer(
					m_device.Get(), resultSize, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, nv_helpers_dx12::kDefaultHeapProps );
				m_topLevelASBuffers.pInstanceDesc =
					nv_helpers_dx12::CreateBuffer( m_device.Get(), (instanceDescsSize > 0 ? instanceDescsSize : 1), D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ, nv_helpers_dx12::kUploadHeapProps );
			}
		}
	}

	if (m_commandList && m_topLevelASBuffers.pResult && m_topLevelASBuffers.pScratch && m_topLevelASBuffers.pInstanceDesc) {
		m_topLevelASGenerator.Generate(
			m_commandList.Get(), m_topLevelASBuffers.pScratch.Get(), m_topLevelASBuffers.pResult.Get(), m_topLevelASBuffers.pInstanceDesc.Get(), false, m_topLevelASBuffers.pResult.Get() );
	}
}
