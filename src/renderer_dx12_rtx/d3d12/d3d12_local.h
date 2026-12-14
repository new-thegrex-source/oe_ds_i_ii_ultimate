// d3d12_local.h
//

#pragma once

#include "d3dx12.h"
#include <wrl/client.h>
#include <dxgi1_4.h>
#include "DXRHelper.h"
#include "tinydx.h"
#include <vector>

/* Bridge to the OERE2 engine types — the DLL provides its own copies
   of the globals the NeoRend raytracing code needs. */
#include "../dxrt_bridge.h"

using namespace Microsoft::WRL;

#include <exception>

// Helper function for acquiring the first available hardware adapter that supports Direct3D 12.
// If no such adapter can be found, *ppAdapter will be set to nullptr.
_Use_decl_annotations_ inline void GetHardwareAdapter( IDXGIFactory2* pFactory, IDXGIAdapter1** ppAdapter )
{
	ComPtr<IDXGIAdapter1> adapter;
	*ppAdapter = nullptr;

	for( UINT adapterIndex = 0; DXGI_ERROR_NOT_FOUND != pFactory->EnumAdapters1( adapterIndex, &adapter ); ++adapterIndex )
	{
		DXGI_ADAPTER_DESC1 desc;
		adapter->GetDesc1( &desc );

		if( desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE )
		{
			// Don't select the Basic Render Driver adapter.
			// If you want a software adapter, pass in "/warp" on the command line.
			continue;
		}

		// Check to see if the adapter supports Direct3D 12, but don't create the
		// actual device yet.
		if( SUCCEEDED( D3D12CreateDevice( adapter.Get(), D3D_FEATURE_LEVEL_11_0, _uuidof( ID3D12Device ), nullptr ) ) ) { break; }
	}

	*ppAdapter = adapter.Detach();
}

struct dxrVertex_t
{
	vec3_t xyz;
	vec3_t st;
	vec3_t normal;
	vec4_t vtinfo;
	vec4_t tangent;
	vec4_t binormal;
	vec4_t materialTile = {};
};

float DXRT_SceneExposure();

struct dxrSurface_t
{
	int startVertex;
	int numVertexes;

	int startMegaVertex;
	int startIndex;
	int numIndexes;
};

struct AccelerationStructureBuffers
{
	ComPtr<ID3D12Resource> pScratch;	  // Scratch memory for AS builder
	ComPtr<ID3D12Resource> pResult;		  // Where the AS is
	ComPtr<ID3D12Resource> pInstanceDesc; // Hold the matrices of the instances
};

struct dxrMesh_t
{
	// int meshId;

	std::vector<dxrVertex_t>	 meshVertexes;
	std::vector<dxrVertex_t>	 meshTriVertexes;
	std::vector<int>			 meshIndexes;
	std::vector<dxrSurface_t>	 meshSurfaces;

	int							 startSceneVertex;
	int							 numSceneVertexes;

	qboolean					 alphaSurface;

	AccelerationStructureBuffers buffers;
};

void									  GL_FinishVertexBufferAllocation();

const int								  FrameCount = 3;

extern ComPtr<IDXGISwapChain3>			  m_swapChain;
extern ComPtr<ID3D12Device5>			  m_device;
extern ComPtr<ID3D12Resource>			  m_renderTargets[FrameCount];
extern ComPtr<ID3D12CommandAllocator>	  m_commandAllocator;
extern ComPtr<ID3D12CommandQueue>		  m_commandQueue;
extern ComPtr<ID3D12RootSignature>		  m_rootSignature;
extern ComPtr<ID3D12DescriptorHeap>		  m_rtvHeap;
extern ComPtr<ID3D12PipelineState>		  m_pipelineState;
extern ComPtr<ID3D12GraphicsCommandList4> m_commandList;

extern HANDLE							  m_fenceEvent;
extern ComPtr<ID3D12Fence>				  m_fence;
extern UINT64							  m_fenceValue;

extern ComPtr<ID3D12Resource>			  m_vertexBuffer;

void									  GL_CreateTopLevelAccelerationStructs( bool forceUpdate );

extern std::vector<dxrMesh_t*>			  dxrMeshList;

void									  GL_LoadMegaTexture( D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr );
void									  GL_LoadMegaNormalTexture( D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr );
void									  GL_CreateInstanceInfo( D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr );
void									  GL_FindMegaTile( const char* name, float* x, float* y, float* width, float* height );
void									  GL_FindMegaTile( const char* name, float& x, float& y, float& width, float& height );

void							GL_InitLightInfoBuffer( D3D12_CPU_DESCRIPTOR_HANDLE& srvPtr );
extern tr_renderer*				renderer;
extern std::vector<dxrVertex_t> sceneVertexes;
/* Engine API is provided via dxrt_bridge.h — stub implementations below. */
inline byte* SV_FatPVS(vec3_t, qmodel_t*) { return nullptr; }
inline mnode_t* SV_GetMapNodes(void) { return nullptr; }
inline qmodel_t* loadmodel = nullptr;


void					 GL_RenderUI( ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator );
extern tr_render_target* uiRenderTarget;
void					 GL_UpdateUI();

int                      GL_BuildLightList( float x, float y, float z );
void					 GL_ClearLights();
void					 GL_WaitForPreviousFrame();

void					 GL_InitClearPass( tr_texture* lightPass );
void					 GL_ClearLightPass( tr_texture* lightPass, ID3D12GraphicsCommandList4* cmdList, ID3D12CommandAllocator* commandAllocator );

void					 GL_InitUI();
void					 GL_BeginUIFrame();
void					 GL_Upload32( int textureId, unsigned* data, int width, int height, int mipmap, int alpha );
tr_texture*				 GL_GetUITexture( int textureId );
void					 GL_AddUITexturedQuad( float x, float y, float w, float h,
	float s1, float t1, float s2, float t2, tr_texture* texture, const float* color );
struct DxrtProjectedVertex {
	float x, y, depth, s, t, r, g, b, opacity;
	float skyUV[2]{};
};
void GL_AddUITriangles(int numVerts, const DxrtProjectedVertex* vertices, tr_texture* texture, float alphaTest, bool clamp, bool additive, const float* lightUV, const float* viewUV, bool testModelDepth, bool pbr, bool emissive, int zone);

// Each projected sprite gets an 8x8 grid of world-space sky visibility samples.
constexpr unsigned spriteSkyGrid = 8, spriteSkyAtlasSize = 512;
constexpr unsigned spriteSkyAcross = spriteSkyAtlasSize / spriteSkyGrid;
constexpr unsigned maxSpriteSkies = spriteSkyAcross * spriteSkyAcross;
struct DxrtSpriteSkyReceiver { vec4_t corners[4], energy; };
extern std::vector<DxrtSpriteSkyReceiver> spriteSkyReceivers;
extern tr_texture* spriteSkyTexture;

extern int			 r_invalidateDXRData;

extern int				 numWorldLights;

class idImagePacker;

//
// iceMegaEntry
//
struct iceMegaEntry
{
	char  texturePath[512];
	int	  width;
	int	  height;
	int	  x;
	int	  y;
	byte* data_copy;
};

//
// iceMegaTexture
//
class iceMegaTexture
{
public:
	iceMegaTexture();
	~iceMegaTexture();

	void  InitTexture();
	void  RegisterTexture( const char* texturePath, int width, int height, byte* data );
	void  GetUsedSize(int& width, int& height) const;
	void  BuildMegaTexture(byte* dest, size_t rowPitch, unsigned height);
	void  FindMegaTile( const char* name, float& x, float& y, float& width, float& height );

private:
	bool					  isRegistered;
	std::vector<iceMegaEntry> megaEntries;
	idImagePacker*			  imagePacker;
};
