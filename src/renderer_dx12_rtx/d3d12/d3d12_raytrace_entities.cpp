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
constexpr int MAX_VISEDICTS = worldCutoutInstance + 1;

nv_helpers_dx12::TopLevelASGenerator m_topLevelASGenerator;
AccelerationStructureBuffers		 m_topLevelASBuffers;

std::vector<trRefEntity_t*>			 r_dxrEntities;

int									 r_currentDxrEntities = -1;

struct dxrMeshIntance_t
{
	int startVertex;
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
		if (world && world->buffers.pResult)
		{
			// World matrix is always a identity.
			static DirectX::XMMATRIX worldmatrix = DirectX::XMMatrixIdentity();
			meshInstanceData[0].startVertex = world->startSceneVertex;
			m_topLevelASGenerator.AddInstance( world->buffers.pResult.Get(), worldmatrix, 0, 0xFF );
			extern dxrMesh_t* DXRT_ActiveWorldCutouts();
			dxrMesh_t* cutouts = DXRT_ActiveWorldCutouts();
			if (cutouts && cutouts->buffers.pResult) {
				meshInstanceData[worldCutoutInstance].startVertex = cutouts->startSceneVertex;
				m_topLevelASGenerator.AddInstance(cutouts->buffers.pResult.Get(), worldmatrix, worldCutoutInstance, 0xFF);
			}
		}

		if (world && DXRT_IdTech4LightingActive()) {
			const float seconds = float(ri.Milliseconds() % 120000) * (1.0f / 1000.0f);
			int instance = firstGrassInstance;
			for (const auto& batch : DXRT_GrassBatches()) {
				if (!batch.mesh->buffers.pResult) continue;
				// The blade mesh starts at z=0. Shear along the wind and then translate
				// to the floor, keeping roots fixed without rebuilding the grass BLAS.
				const float gust = 0.15f * std::sin(seconds * 3.14159265f + batch.phase) +
					0.055f * std::sin(seconds * 6.28318531f + batch.phase);
				const auto wind = DirectX::XMMatrixSet(
					1, 0, 0, 0,
					0, 1, 0, 0,
					0.10f + gust, 0.045f + gust * 0.45f, 1, 0,
					0, 0, batch.floorZ, 1);
				meshInstanceData[instance].startVertex = batch.mesh->startSceneVertex;
				// Thin foliage receives world shadows. Keep it out of the world shadow/AO rays.
				m_topLevelASGenerator.AddInstance(batch.mesh->buffers.pResult.Get(), wind, instance++, 0x01);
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

			if (i + 1 < MAX_VISEDICTS) meshInstanceData[i + 1].startVertex = mesh->startSceneVertex;

			switch( qmodel->type )
			{
				case MOD_POLY:
				case MOD_BRUSH:
				case MOD_MESH:
					// if (!currententity->skipShadows)
					{
						m_topLevelASGenerator.AddInstance( mesh->buffers.pResult.Get(), ( DirectX::XMMATRIX& )currententity->dxrTransform, i + 1, 0xFF );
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

		// Ensure TLAS buffers exist/sized for the (possibly empty) instance set.
		{
			UINT64 scratchSize = 0, resultSize = 0, instanceDescsSize = 0;
			m_topLevelASGenerator.ComputeASBufferSizes( m_device.Get(), true, &scratchSize, &resultSize, &instanceDescsSize );
			bool needAlloc = forceUpdate || !m_topLevelASBuffers.pResult || !m_topLevelASBuffers.pScratch || !m_topLevelASBuffers.pInstanceDesc;
			if (needAlloc && resultSize > 0) {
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
