 /*
  * tr_init_dx12_rtx.cpp -- entry point for renderer_DX12_RTXx86_64.dll
  * Port of NeoRend RBQUAKE-3-RTX DX12 + Raytracing into OERE2 engine.
 */
 
#define TINY_RENDERER_IMPLEMENTATION
#include "dxrt_id4_proc.h"
#include "dxrt_bridge.h"
#include <SDL.h>
#include <SDL_syswm.h>
#include <wincodec.h>
#include "dxrt_jobs.h"
#include <unordered_set>
#include <unordered_map>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

/* tinydx implementation */
#include "d3d12/tinydx.cpp"

/* math helpers used by raytrace */
#define DXRT_OERE2_BRIDGE
#include "math/matrix.cpp"

bool g_clHwOnlyFrame = false;
/* NeoRend DX12 raytracing sources */
#include "d3d12/d3d12_clear.cpp"
#include "d3d12/d3d12_composite.cpp"
#include "d3d12/d3d12_raytrace_cleanup.cpp"
#include "d3d12/d3d12_raytrace_entities.cpp"
#include "d3d12/d3d12_raytrace_lights.cpp"
#include "d3d12/d3d12_raytrace_mega.cpp"
#include "d3d12/d3d12_raytrace_mesh.cpp"
#include "d3d12/d3d12_ui.cpp"
#include "dxrt_screenshot.inc"
#include "d3d12/d3d12_main.cpp"

#include "d3d12/nv_helpers_dx12/RootSignatureGenerator.cpp"
#include "d3d12/nv_helpers_dx12/RaytracingPipelineGenerator.cpp"
#include "d3d12/nv_helpers_dx12/BottomLevelASGenerator.cpp"
#include "d3d12/nv_helpers_dx12/TopLevelASGenerator.cpp"
#include "d3d12/nv_helpers_dx12/ShaderBindingTableGenerator.cpp"

#include "d3d12/ImagePacker.cpp"

/* Bridge globals */
glconfig_t  glConfig;
refimport_t ri;
refexport_t re;
trGlobals_t tr;
qmodel_t*   r_worldModel = nullptr;
char        map_name[512] = { 0 };
cvar_t   scr_fov = { "scr_fov", "90", NULL, NULL, 0, qfalse, 0, 90.0f, 90, qfalse, qfalse, 0.0f, 0.0f, NULL };

/* NeoRend DXR globals expected by d3d12 code */
shaderCommands_t  tess = {};
backEndState_t    backEnd = {};
int r_invalidateDXRData = 0;

void GL_DispatchRays(const vec3_t vieworg) {
	(void)vieworg;
	/* Kept for compatibility; RenderScene calls GL_Render(vieworg, viewaxis) directly. */
}

static dxrt_engine_api_t  g_engineAPI;
void DXRT_SetEngineAPI(const dxrt_engine_api_t* api) { g_engineAPI = *api; }

static ComPtr<IDXGIFactory4>  s_factory;
static HWND                   s_hwnd = nullptr;
static bool                   s_dxrtInited = false;
static bool                   s_worldTextureAtlasInitialized = false;
static SDL_Window*            s_sdlWindow = nullptr;
static bool                   s_sdlVideoOwned = false;

/* Create (or reuse) the SDL window that owns the DX12 swapchain.  The built-in
 * GL renderer creates its window in GLimp_Init; the DX12 module replaces that
 * path, so it must create the window itself.  SDL2.dll is already loaded by
 * the client, and the client's input loop polls SDL events for this window. */
static bool DXRT_EnsureWindow(int& width, int& height) {
	if (!SDL_WasInit(SDL_INIT_VIDEO)) {
		if (SDL_Init(SDL_INIT_VIDEO) != 0) {
			ri.Printf(PRINT_ALL, "DXRT: SDL_Init(VIDEO) failed: %s\n", SDL_GetError());
			return false;
		}
		s_sdlVideoOwned = true;
	}
	const bool createWindow = !s_sdlWindow;
	if (createWindow) {
		if (width <= 0) width = 1280;
		if (height <= 0) height = 720;
		Uint32 flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
		s_sdlWindow = SDL_CreateWindow("Orcs & Elves - DX12 RTX",
			SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, flags);
		if (!s_sdlWindow) {
			ri.Printf(PRINT_ALL, "DXRT: SDL_CreateWindow failed: %s\n", SDL_GetError());
			return false;
		}
	}
	{
		cvar_t* fs = ri.Cvar_Get ? ri.Cvar_Get("r_fullscreen", "1", 0) : nullptr;
		const Uint32 fullscreen = fs && fs->integer ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0;
		if ((SDL_GetWindowFlags(s_sdlWindow) & SDL_WINDOW_FULLSCREEN_DESKTOP) != fullscreen) {
			SDL_SetWindowFullscreen(s_sdlWindow, fullscreen);
		}
	}
	if (createWindow) {
		SDL_ShowWindow(s_sdlWindow);
		SDL_RaiseWindow(s_sdlWindow);
	}
	SDL_SysWMinfo wmInfo;
	SDL_VERSION(&wmInfo.version);
	if (!SDL_GetWindowWMInfo(s_sdlWindow, &wmInfo) || wmInfo.subsystem != SDL_SYSWM_WINDOWS) {
		ri.Printf(PRINT_ALL, "DXRT: SDL_GetWindowWMInfo failed: %s\n", SDL_GetError());
		return false;
	}
	s_hwnd = wmInfo.info.win.window;
	SDL_GetWindowSize(s_sdlWindow, &width, &height);
	ri.Printf(PRINT_ALL, "DXRT: SDL window %dx%d hwnd=%p\n", width, height, (void*)s_hwnd);
	return s_hwnd != nullptr;
}
static bool DXRT_CreateDeviceAndSwapChain(int width, int height) {
	if (s_dxrtInited) return true;
	if (!s_hwnd) s_hwnd = GetActiveWindow();
	if (!s_hwnd) s_hwnd = GetForegroundWindow();
	if (width <= 0 || height <= 0) {
		RECT rc = {};
		if (s_hwnd && GetClientRect(s_hwnd, &rc) && rc.right > rc.left && rc.bottom > rc.top) {
			width = rc.right - rc.left; height = rc.bottom - rc.top;
		} else { width = 1280; height = 720; }
		ri.Printf(PRINT_ALL, "DXRT: resolved vid size %dx%d\n", width, height);
	}
	if (glConfig.vidWidth <= 0) glConfig.vidWidth = width;
	if (glConfig.vidHeight <= 0) glConfig.vidHeight = height;
	ComPtr<IDXGIAdapter1> adapter;
	HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&s_factory));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: CreateDXGIFactory2 0x%08X\n", hr); return false; }
	for (UINT i = 0; ; ++i) {
		if (s_factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) {
			ri.Printf(PRINT_ALL, "DXRT: No DXGI adapter found\n"); return false;
		}
		DXGI_ADAPTER_DESC1 desc; adapter->GetDesc1(&desc);
		if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
		if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&m_device)))) break;
	}
	ri.Cvar_Get("r_useTAA", "0", CVAR_ARCHIVE);
	ri.Cvar_Get("r_oeGrassDensity", "3", CVAR_ARCHIVE);
	ri.Cvar_Get("r_dlssQuality", "0", CVAR_ARCHIVE);
	const auto* frameGen = ri.Cvar_Get("r_useDLSSFrameGen", "0", CVAR_ARCHIVE);
	const auto* dlss = ri.Cvar_Get("r_useDLSS", "0", CVAR_ARCHIVE);
	ri.Cvar_Set("r_dlssFrameGenSupported", "0");
	ri.Cvar_Set("r_dlssGeneratedFPS", "0");
	if (frameGen->integer && dlss->integer)
		StartFrameGeneration(adapter.Get(), s_factory, s_hwnd);
	else if (CanTryFrameGeneration(adapter.Get()))
		ri.Cvar_Set("r_dlssFrameGenSupported", "-1"); // Probe on first enable.
	D3D12_COMMAND_QUEUE_DESC qd = {}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
	hr = FrameGenerationQueueDevice()->CreateCommandQueue(&qd, IID_PPV_ARGS(&m_commandQueue));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: CommandQueue 0x%08X\n", hr); return false; }
	hr = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_commandAllocator));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: CommandAlloc 0x%08X\n", hr); return false; }
	hr = m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_commandAllocator.Get(), nullptr, IID_PPV_ARGS(&m_commandList));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: CommandList 0x%08X\n", hr); return false; }
	m_commandList->Close();
	DXGI_SWAP_CHAIN_DESC1 sd = {};
	sd.Width = width; sd.Height = height; sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = FrameCount; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	sd.Scaling = DXGI_SCALING_STRETCH;
	ComPtr<IDXGISwapChain1> sc1;
	hr = s_factory->CreateSwapChainForHwnd(m_commandQueue.Get(), s_hwnd, &sd, nullptr, nullptr, &sc1);
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: SwapChain 0x%08X\n", hr); return false; }
	hr = sc1.As(&m_swapChain);
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: SwapChain.As 0x%08X\n", hr); return false; }
	// The composite writes SDR to an 8-bit back buffer. Declare that before
	// the first Present, including on an HDR-enabled Windows desktop.
	constexpr auto colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
	UINT colorSupport = 0;
	if (SUCCEEDED(m_swapChain->CheckColorSpaceSupport(colorSpace, &colorSupport)) &&
	    (colorSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
		const auto colorResult = m_swapChain->SetColorSpace1(colorSpace);
		if (FAILED(colorResult)) ri.Printf(PRINT_DEVELOPER, "DXRT: setting SDR color space failed (0x%08X)\n", colorResult);
	}
	D3D12_DESCRIPTOR_HEAP_DESC rtvH = {}; rtvH.NumDescriptors = FrameCount; rtvH.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
	hr = m_device->CreateDescriptorHeap(&rtvH, IID_PPV_ARGS(&m_rtvHeap));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: RTV heap 0x%08X\n", hr); return false; }
	m_rtvDescriptorSize = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	D3D12_CPU_DESCRIPTOR_HANDLE rtv = m_rtvHeap->GetCPUDescriptorHandleForHeapStart();
	for (UINT i = 0; i < FrameCount; ++i) {
		m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_renderTargets[i]));
		m_device->CreateRenderTargetView(m_renderTargets[i].Get(), nullptr, rtv);
		rtv.ptr += m_rtvDescriptorSize;
	}
	D3D12_DESCRIPTOR_HEAP_DESC srvH = {}; srvH.NumDescriptors = 256; srvH.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	srvH.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	hr = m_device->CreateDescriptorHeap(&srvH, IID_PPV_ARGS(&m_srvUavHeap));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: SRV heap 0x%08X\n", hr); return false; }
	D3D12_DESCRIPTOR_HEAP_DESC constH = {}; constH.NumDescriptors = 64; constH.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	constH.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	hr = m_device->CreateDescriptorHeap(&constH, IID_PPV_ARGS(&m_constHeap));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: const heap 0x%08X\n", hr); return false; }
	m_fenceEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
	if (!m_fenceEvent) return false;
	hr = m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence));
	if (FAILED(hr)) { ri.Printf(PRINT_ALL, "DXRT: Fence 0x%08X\n", hr); return false; }
	m_fenceValue = 0;
	{
		tr_renderer_settings rs = {};
		rs.handle.hwnd = s_hwnd;
		rs.handle.hinstance = GetModuleHandle(nullptr);
		rs.width = (uint32_t)width;
		rs.height = (uint32_t)height;
		tr_create_renderer("DXRT", &rs, &renderer, m_device.Get(), m_swapChain.Get());
		if (!renderer) { ri.Printf(PRINT_ALL, "DXRT: tr_create_renderer failed\n"); return false; }
	}
	D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5 = {};
	if (SUCCEEDED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &opt5, sizeof(opt5))) && opt5.RaytracingTier != D3D12_RAYTRACING_TIER_NOT_SUPPORTED)
		ri.Printf(PRINT_ALL, "DXRT: Hardware ray tracing supported (tier %d)\n", (int)opt5.RaytracingTier);
	else
		ri.Printf(PRINT_ALL, "DXRT: WARNING -- no hardware ray tracing support\n");
	s_dxrtInited = true;
	ri.Printf(PRINT_ALL, "DXRT: D3D12 OK %dx%d\n", width, height);
	return true;
}

static void DXRT_ProfileVideoMemory(const char* stage) {
	ComPtr<IDXGIAdapter3> adapter;
	DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
	if (!s_factory || FAILED(s_factory->EnumAdapterByLuid(m_device->GetAdapterLuid(), IID_PPV_ARGS(&adapter))) ||
	    FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) ||
	    FAILED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared))) return;
	UINT64 images = 0, acceleration = 0;
	unsigned count = 0;
	for (const auto& t : textures) if (t.texture) {
		images += UINT64(t.width) * t.height * 4;
		++count;
	}
	for (const auto* mesh : dxrMeshList) if (mesh->buffers.pResult)
		acceleration += mesh->buffers.pResult->GetDesc().Width;
	ri.Printf(PRINT_ALL, "DXRT: VRAM %s: %llu MiB local / %llu MiB budget, %llu MiB shared, %u images (%llu MiB), BLAS %llu MiB\n",
	          stage, local.CurrentUsage >> 20, local.Budget >> 20, shared.CurrentUsage >> 20, count, images >> 20, acceleration >> 20);
}

static void DXRT_FreeWorldModels() {
	for (auto* mesh : dxrMeshList) delete mesh;
	dxrMeshList.clear();
	sceneVertexes.clear();
	for (int h = tr.numModels - 1; h > 0; --h) {
		model_t* model = tr.models[h];
		if (!model) continue;
		for (auto* lod : model->md3) {
			if (lod) FS_FreeFile(lod);
		}
		free(model);
		tr.models[h] = nullptr;
	}
	tr.numModels = 0;
}

static void DXRT_ReleaseWorldImages();

extern "C" void DXRT_ReloadWorld(const char* name) {
	/* Retire the previous world after the GPU has finished with its buffers.
	 * The window, device, shader pipelines and UI registrations stay live. */
	GL_WaitForPreviousFrame();
	SetFrameGeneration(false);
	GL_ClearLights();
	ResetNvidiaHistory();
	DXRT_FreeWorldModels();
	DXRT_ReleaseWorldImages();
	m_vertexBuffer.Reset();
	GL_InitMegaTextures();
	if (ri.Cvar_Get("r_dxrtProfile", "0", 0)->integer) DXRT_ProfileVideoMemory("world released");
	re.LoadWorld(name);
}

extern "C" {
void GLimp_Init(void)           { ri.Printf(PRINT_ALL, "DXRT: GLimp_Init\n"); }
void GLimp_Shutdown(void) {
	if (s_dxrtInited) GL_WaitForPreviousFrame();
	GL_ShutdownRawUploads();
	SetFrameGeneration(false);
	GL_ShutdownTemporalPass();
	ShutdownNvidiaPasses();
	GL_ShutdownMegaTextures();
	spriteSkyReceivers.clear();
	spriteSkyUpload.Reset();
	if (renderer && spriteSkyTexture) tr_destroy_texture(renderer, spriteSkyTexture);
	spriteSkyTexture = nullptr;
	s_worldTextureAtlasInitialized = false;
	DXRT_FreeWorldModels();
    if (renderer) { tr_destroy_renderer(renderer); renderer = nullptr; }
    for (auto& target : m_renderTargets) target.Reset();
    m_swapChain.Reset();
    StopFrameGeneration();
    m_commandQueue.Reset();
    s_factory.Reset();
    ReleaseFrameGeneration();
	s_dxrtInited = false;
	if (m_fenceEvent) { CloseHandle(m_fenceEvent); m_fenceEvent = nullptr; }
	if (s_sdlWindow) { SDL_DestroyWindow(s_sdlWindow); s_sdlWindow = nullptr; }
	s_hwnd = nullptr;
	if (s_sdlVideoOwned) { SDL_QuitSubSystem(SDL_INIT_VIDEO); s_sdlVideoOwned = false; }
}
void GLimp_EndFrame(void)       { /* present is done in re.EndFrame -> GL_EndRendering */ }
qboolean GLimp_SpawnRenderThread(void(*fn)()) { (void)fn; return qfalse; }
void*  GLimp_RendererSleep(void){ return nullptr; }
void   GLimp_FrontEndSleep(void){}
void   GLimp_WakeRenderer(void* d) { (void)d; }
void   GLimp_LogComment(char* c){ if (c) ri.Printf(PRINT_ALL, "DXRT: %s\n", c); }
void   GLimp_SetGamma(unsigned char*, unsigned char*, unsigned char*) {}
}

/* ------------------------------------------------------------------ */
/*  Images, shaders, fonts (DXR UI path)                               */
/*                                                                    */
/*  Raw images (phone screen, console font): handle base 0x40000000.   */
/*  Shader images (menus, HUD, font glyphs): handle base 0x50000000.  */
/*  Both map to a D3D12 texture through GL_Upload32 / GL_GetUITexture. */
/* ------------------------------------------------------------------ */

#define DXRT_RAWIMAGE_HANDLE_BASE   0x40000000
#define DXRT_SHADER_HANDLE_BASE     0x50000000
#define DXRT_TEXTSHADER_HANDLE_BASE 0x60000000
#define DXRT_RAWIMAGE_MAX           9000
#define DXRT_TEXTURE_ID_MAX         9999

struct dxrtImage_t {
	std::string name;
	int         texId;
	int         width;
	int         height;
};

struct dxrtShaderMat_t {
	int   imageIdx;   /* index in s_shaderImages, or -1 */
	float alphaTest;  /* 0 = off, ~0.5 = GE128 */
	int   blend;      /* 0 opaque, 1 cutout, 2 blend */
	bool relief = false;
	bool pbr = false;
	bool emissive = false;
	bool tree = false;
	bool  clamp;      /* clampMap = true, map = false (wrap) */
};

static std::vector<dxrtImage_t> s_rawImages;
static std::vector<dxrtImage_t> s_shaderImages;
static std::vector<dxrtShaderMat_t> s_shaderMats;
static int    s_nextRawTextureId = 64;
static float  s_uiColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
static bool   s_sceneRendered = false;
static bool   s_raytracingInit = false;

// CL_Hw reuses numeric texture IDs from one map to the next. The new
// occupants may have no height or PBR map, so clear all variants together.
// Keep shader handles stable, as well as the separate font and overlay slots.
static void DXRT_ReleaseWorldImages() {
	for (const auto& image : s_shaderImages) {
		if (image.name.compare(0, 7, "*oetex/") != 0) continue;
		auto& slot = textures[image.texId];
		if (slot.texture) tr_destroy_texture(renderer, slot.texture);
		slot = {};
	}
}

struct dxrtPoly_t {
	qhandle_t hShader;
	int numVerts;  /* verts per polygon (3=tri, 4=quad) */
	int numPolys;  /* number of polygons */
	std::vector<polyVert_t> verts;
};
static std::vector<dxrtPoly_t> s_scenePolys;
struct dxrtSceneLight_t {
	vec3_t origin;
	float intensity;
	float color[3];
};
static std::vector<dxrtSceneLight_t> s_sceneLights;
static const refdef_t* s_currentRefdef = NULL;

static tr_texture* DXRT_ResolveTexture(qhandle_t h);
static tr_texture* DXRT_WhiteTexture(void);
static qhandle_t DXRT_RegisterShaderImage(const char* name);
static int DXRT_FindShaderImage(const char* name);
static qhandle_t DXRT_ShaderHandleForIndex(int idx);
static float DXRT_ShaderAlphaTest(qhandle_t h);
static bool DXRT_ShaderClamp(qhandle_t h);

// Subtract the volume hidden by each static wall from a world sprite.
using SpritePolygon = std::vector<polyVert_t>;
struct SpritePlane {
    float n[3], d;
    float distance(const float* p) const { return DotProduct(n,p)+d; }
};
static std::vector<SpritePolygon> ClipSpriteWalls(SpritePolygon sprite,const float* eye) {
    std::vector<SpritePolygon> pieces{sprite};
    float x0=eye[0], x1=x0, y0=eye[1], y1=y0;
    for (const auto& v : sprite) {
        x0=(std::min)(x0,v.xyz[0]); x1=(std::max)(x1,v.xyz[0]);
        y0=(std::min)(y0,v.xyz[1]); y1=(std::max)(y1,v.xyz[1]);
    }
    for (const auto& w:DXRT_Oe2Walls()) {
        if (pieces.empty()) break;
        if ((w.x<x0 && w.x+w.dx<x0) || (w.x>x1 && w.x+w.dx>x1) ||
            (w.y<y0 && w.y+w.dy<y0) || (w.y>y1 && w.y+w.dy>y1)) continue;
        const float length = std::hypot(w.dx, w.dy);
        const auto wallDistance = [&](const float *point) {
            return (w.dy*(point[0]-w.x) - w.dx*(point[1]-w.y)) / length;
        };
        if (length < 0.001f || std::fabs(wallDistance(eye)) < 0.01f)
            continue;
        // Wall-mounted sprite planes can sit slightly behind their support in BREW.
        // Only the supporting plane is ignored; other walls still clip the sprite.
        bool mountedOnWall = true;
        for (const auto& vertex : sprite) {
            if (std::fabs(wallDistance(vertex.xyz)) > 2.25f) {
                mountedOnWall = false;
                break;
            }
        }
        if (mountedOnWall)
            continue;
        float corners[4][3]={{w.x,w.y,w.low},{w.x+w.dx,w.y+w.dy,w.low},
                             {w.x+w.dx,w.y+w.dy,w.high},{w.x,w.y,w.high}};
        float center[3]={w.x+w.dx/2,w.y+w.dy/2,(w.high+w.low)/2};
        SpritePlane planes[5]={};
        for (int i=0;i<4;++i) {
            float a[3],b[3];
            VectorSubtract(corners[i],eye,a); VectorSubtract(corners[(i+1)%4],eye,b);
            CrossProduct(a,b,planes[i].n);
            planes[i].d=-DotProduct(planes[i].n,eye);
            if (planes[i].distance(center)<0) {
                VectorNegate(planes[i].n,planes[i].n); planes[i].d=-planes[i].d;
            }
        }
        float sign=(w.dy*(eye[0]-w.x)-w.dx*(eye[1]-w.y)>0)?-1.f:1.f;
        planes[4].n[0]=sign*w.dy; planes[4].n[1]=-sign*w.dx;
        planes[4].d=-DotProduct(planes[4].n,center)-0.25f*sqrtf(w.dx*w.dx+w.dy*w.dy);
        std::vector<SpritePolygon> visible;
        for (auto& poly:pieces) {
            bool outside=false;
            for (const auto& plane:planes) {
                bool any=false;
                for (const auto& v:poly) if (plane.distance(v.xyz)>0) { any=true; break; }
                if (!any) {outside=true;break;}
            }
            if (outside) {visible.push_back(std::move(poly));continue;}
            for (const auto& plane:planes) {
                SpritePolygon inside,out;
                for (size_t i=0;i<poly.size();++i) {
                    const auto& a=poly[i]; const auto& b=poly[(i+1)%poly.size()];
                    float da=plane.distance(a.xyz),db=plane.distance(b.xyz);
                    (da>0?inside:out).push_back(a);
                    if ((da>0)!=(db>0)) {
                        float f=da/(da-db); polyVert_t v={};
                        for(int k=0;k<3;++k)v.xyz[k]=a.xyz[k]+f*(b.xyz[k]-a.xyz[k]);
                        for(int k=0;k<2;++k)v.st[k]=a.st[k]+f*(b.st[k]-a.st[k]);
                        for(int k=0;k<4;++k)v.modulate[k]=byte(a.modulate[k]+f*(b.modulate[k]-a.modulate[k]));
                        inside.push_back(v);out.push_back(v);
                    }
                }
                if(out.size()>=3)visible.push_back(std::move(out));
                poly=std::move(inside);
                if(poly.size()<3)break;
            }
        }
        pieces.swap(visible);
    }
    return pieces;
}

// Approximate world occlusion for the rasterized OE2 sprites with the same
// wall spans used to clip their silhouettes.
static bool SpriteLightBlocked(const vec3_t point, const vec3_t light)
{
    vec3_t delta;
    VectorSubtract(light, point, delta);
    const float distance = VectorLength(delta);
    for (const auto& wall : DXRT_Oe2Walls()) {
        const float denominator = delta[0]*wall.dy - delta[1]*wall.dx;
        if (std::fabs(denominator) < 1e-4f) continue;
        const float x = wall.x-point[0], y = wall.y-point[1];
        const float hit = (x*wall.dy-y*wall.dx)/denominator;
        if (hit*distance <= 2.25f || hit >= 1.0f) continue;
        const float along = (x*delta[1]-y*delta[0])/denominator;
        const float z = point[2]+hit*delta[2];
        if (along >= 0 && along <= 1 && z > wall.low && z < wall.high)
            return true;
    }
    return false;
}

// Map the original sprite UVs (including mirrored frames) into its visibility
// grid. Clipping and sorting can split a quad into several raster draw items.
struct SpriteSkyUV {
	int slot = -1;
	float s0, t0, us, ut, vs, vt;
	void Map(float s, float t, float* uv) const {
		const float u = std::clamp(us * (s - s0) + ut * (t - t0), 0.f, 1.f);
		const float v = std::clamp(vs * (s - s0) + vt * (t - t0), 0.f, 1.f);
		uv[0] = ((slot % spriteSkyAcross) * spriteSkyGrid + 0.5f + u * (spriteSkyGrid - 1)) / spriteSkyAtlasSize;
		uv[1] = ((slot / spriteSkyAcross) * spriteSkyGrid + 0.5f + v * (spriteSkyGrid - 1)) / spriteSkyAtlasSize;
	}
};

static void RegisterSpriteSky(SpriteSkyUV& uv, const polyVert_t* q, int count,
	const vec3_t eye, const DxrtSkyLight& light) {
	uv.slot = -2;
	const auto& last = q[count - 1];
	const float ds1 = q[1].st[0] - q[0].st[0], dt1 = q[1].st[1] - q[0].st[1];
	const float ds2 = last.st[0] - q[0].st[0], dt2 = last.st[1] - q[0].st[1];
	const float det = ds1 * dt2 - dt1 * ds2;
	if (std::fabs(det) < 1e-8f || spriteSkyReceivers.size() >= maxSpriteSkies) return;
	uv.s0 = q[0].st[0]; uv.t0 = q[0].st[1];
	uv.us = dt2 / det; uv.ut = -ds2 / det; uv.vs = -dt1 / det; uv.vt = ds1 / det;
	vec3_t a, b, normal, view;
	VectorSubtract(q[1].xyz, q[0].xyz, a);
	VectorSubtract(last.xyz, q[0].xyz, b);
	CrossProduct(a, b, normal);
	if (VectorNormalize(normal) == 0) return;
	VectorSubtract(eye, q[0].xyz, view);
	if (DotProduct(normal, view) < 0) VectorNegate(normal, normal);
	uv.slot = (int)spriteSkyReceivers.size();
	auto& receiver = spriteSkyReceivers.emplace_back();
	VectorMA(q[0].xyz, 0.015f, normal, receiver.corners[0]);
	VectorMA(q[1].xyz, 0.015f, normal, receiver.corners[1]);
	VectorMA(last.xyz, 0.015f, normal, receiver.corners[3]);
	if (count == 4) VectorMA(q[2].xyz, 0.015f, normal, receiver.corners[2]);
	else VectorAdd(receiver.corners[1], b, receiver.corners[2]);
	const float facing = 0.24f + 0.76f * std::fmax(0.f, DotProduct(normal, light.direction));
	for (int c = 0; c < 3; ++c) {
		int tint = 0;
		for (int i = 0; i < count; ++i) tint += q[i].modulate[c];
		receiver.energy[c] = light.irradiance[c] * light.strength * facing * (tint / (255.f * count));
	}
}

static void DXRT_DrawScenePolys(const refdef_t* fd)
{
	if (!fd || s_scenePolys.empty()) return;
	const float DEG2RAD = 3.14159265358979323846f / 180.0f;
	float fovX = fd->fov_x > 1.0f ? fd->fov_x : 90.0f;
	float fovY = fd->fov_y > 1.0f ? fd->fov_y : 73.74f;
	float tanX = tanf(fovX * 0.5f * DEG2RAD);
	float tanY = tanf(fovY * 0.5f * DEG2RAD);
	if (tanX < 0.001f) tanX = 0.001f;
	if (tanY < 0.001f) tanY = 0.001f;
	float xscale = (fd->width  * 0.5f) / tanX;
	float yscale = (fd->height * 0.5f) / tanY;
	float xcenter = fd->x + fd->width  * 0.5f;
	float ycenter = fd->y + fd->height * 0.5f;
	const float NEAR_Z = 0.5f;

	struct VV { float tx, ty, tz, s, t, r, g, b, opacity; };
	struct DrawItem { float depth; tr_texture* tex; float alphaTest; bool clamp, additive, relief, pbr, emissive; int zone; float lightUV[2], viewUV[2]; std::vector<DxrtProjectedVertex> tris; };
	std::vector<DrawItem> items;
	{ size_t est=0; for(size_t pi=0;pi<s_scenePolys.size();pi++) est+=s_scenePolys[pi].numPolys; items.reserve(est); }

	auto clipPlane = [](const VV* vin, int nIn, VV* vout, float nx, float ny, float nz, float nd) -> int {
		/* keep side where nx*tx + ny*ty + nz*tz + nd >= 0 */
		int nOut = 0;
		auto dist = [&](const VV& v) { return nx*v.tx + ny*v.ty + nz*v.tz + nd; };
		for (int i = 0; i < nIn; i++) {
			const VV& a = vin[i];
			const VV& b = vin[(i + 1) % nIn];
			float da = dist(a), db = dist(b);
			bool aIn = da >= 0.0f, bIn = db >= 0.0f;
			auto lerp = [&](const VV& A, const VV& B, float t) -> VV {
				VV o; o.tx=A.tx+t*(B.tx-A.tx); o.ty=A.ty+t*(B.ty-A.ty); o.tz=A.tz+t*(B.tz-A.tz);
				o.s=A.s+t*(B.s-A.s); o.t=A.t+t*(B.t-A.t); o.r=A.r+t*(B.r-A.r); o.g=A.g+t*(B.g-A.g); o.b=A.b+t*(B.b-A.b); o.opacity=A.opacity+t*(B.opacity-A.opacity); return o;
			};
			if (aIn && bIn) { if (nOut < 24) vout[nOut++] = b; }
			else if (aIn && !bIn) { float den = da-db; if (nOut < 24) vout[nOut++] = lerp(a,b,(fabsf(den)>1e-6f)?da/den:0.0f); }
			else if (!aIn && bIn) { float den = db-da; if (nOut < 24) vout[nOut++] = lerp(a,b,(fabsf(den)>1e-6f)?(-da)/den:0.0f); if (nOut < 24) vout[nOut++] = b; }
		}
		return nOut;
	};
	const float lim = 8192.0f;
	int totalSub=0, clipNear=0, clipSide=0, guardBad=0, emittedSub=0, zeroBatches=0, modBlack=0, modAlpha0=0;
	struct ZeroBatch { int h; int n; }; ZeroBatch zbs[8]; int nzb=0;
	struct BlackBatch { int h; int blk; int tot; const char* nm; }; BlackBatch bbs[12]; int nbb=0;

	const bool oe2Lighting = DXRT_IdTech4LightingActive() && (fd->rdflags & RDF_OE2_LIVE_LIGHTS);
	const bool dsLighting = DXRT_IdTech4LightingActive() && (fd->rdflags & RDF_OEDS_RTX_LIGHTS);
	const bool spriteDepth = oe2Lighting || DXRT_WorldSpriteDepth() || (fd->rdflags & RDF_OE_CUSTOM_WORLD);
    const float spriteAmbient = (oe2Lighting || dsLighting) && ri.Cvar_Get("r_oeDarkMode","0",CVAR_ARCHIVE)->integer
        ? 0.004f : 0.10f;
    std::vector<const dxrtSceneLight_t*> nearbyLights;
    const DxrtSkyLight skyLight = DXRT_WorldSkyLight();
    for (size_t pi = 0; pi < s_scenePolys.size(); pi++) {
        const dxrtPoly_t& source = s_scenePolys[pi];
        dxrtPoly_t clipped;
        std::vector<size_t> triangleOrigins;
        const bool clipWalls = DXRT_IdTech4LightingActive() && !DXRT_Oe2Walls().empty();
        if (clipWalls) {
            clipped.hShader=source.hShader; clipped.numVerts=3;
            for (size_t j=0;j+source.numVerts<=source.verts.size();j+=source.numVerts) {
                auto start=source.verts.begin()+j;
                unsigned outside=31;
                for (int k=0;k<source.numVerts && outside;++k) {
                    vec3_t local;
                    VectorSubtract(start[k].xyz,fd->vieworg,local);
                    const float z=DotProduct(local,fd->viewaxis[0]);
                    const float x=DotProduct(local,fd->viewaxis[1]);
                    const float y=DotProduct(local,fd->viewaxis[2]);
                    outside &= (z<NEAR_Z) | ((x < -z*tanX)<<1) | ((x > z*tanX)<<2) |
                               ((y < -z*tanY)<<3) | ((y > z*tanY)<<4);
                }
                if (outside) continue;
                for (const auto& piece:ClipSpriteWalls(SpritePolygon(start,start+source.numVerts),fd->vieworg))
                    for (size_t k=1;k+1<piece.size();++k) {
                        clipped.verts.insert(clipped.verts.end(),{piece[0],piece[k],piece[k+1]});
                        triangleOrigins.push_back(j);
                    }
            }
            clipped.numPolys=int(clipped.verts.size()/3);
        }
        const dxrtPoly_t& p=clipWalls?clipped:source;
		if (p.numVerts < 3 || p.numPolys < 1) continue;
		tr_texture* tex = DXRT_ResolveTexture(p.hShader);
		if (!tex) tex = DXRT_WhiteTexture();
		if (!tex) continue;
		float batchAlphaTest = DXRT_ShaderAlphaTest(p.hShader);
		bool batchClamp = DXRT_ShaderClamp(p.hShader);
        const int matIndex = int(p.hShader) - DXRT_TEXTSHADER_HANDLE_BASE;
        const bool hasMaterial = matIndex >= 0 && matIndex < (int)s_shaderMats.size();
        const bool additive = hasMaterial && s_shaderMats[matIndex].blend == 3;
        const bool litSprite = oe2Lighting && hasMaterial && s_shaderMats[matIndex].blend == 0 && batchAlphaTest > 0;
        std::vector<SpriteSkyUV> skyUVs;
        if (skyLight.strength > 0 && hasMaterial && s_shaderMats[matIndex].blend == 0 &&
            batchAlphaTest > 0 && !s_shaderMats[matIndex].emissive &&
            (source.numVerts == 3 || source.numVerts == 4))
            skyUVs.resize(source.verts.size() / source.numVerts);
        vec3_t normal = {};
        nearbyLights.clear();
        if (litSprite && source.verts.size() >= 3) {
            const auto& first = source.verts[0];
            vec3_t center = {}, edge1, edge2, eye;
            for (int k=0; k<source.numVerts; ++k)
                VectorAdd(center, source.verts[k].xyz, center);
            VectorScale(center, 1.0f / source.numVerts, center);
            VectorSubtract(source.verts[1].xyz, first.xyz, edge1);
            VectorSubtract(source.verts[2].xyz, first.xyz, edge2);
            CrossProduct(edge1, edge2, normal);
            VectorNormalize(normal);
            VectorSubtract(fd->vieworg, center, eye);
            if (DotProduct(eye, normal) < 0) VectorNegate(normal, normal);
            float extent = 0;
            for (int k=0; k<source.numVerts; ++k)
                extent = std::fmax(extent, Distance(center, source.verts[k].xyz));
            for (const auto& light : s_sceneLights)
                if (Distance(light.origin, center) < light.intensity + extent)
                    nearbyLights.push_back(&light);
        }

		int totalVerts = p.numVerts * p.numPolys;
		if (totalVerts > (int)p.verts.size()) totalVerts = (int)p.verts.size();
		int batchEmitted=0;
		int batchModBlk=0, batchVerts=0;
		for (int polyIdx = 0; polyIdx < p.numPolys; polyIdx++) {
			int base = polyIdx * p.numVerts;
			if (base + p.numVerts > totalVerts) break;
			totalSub++;
			if (dsLighting && !additive) {
				const auto& a = p.verts[base];
				vec3_t edge1, edge2, eye;
				VectorSubtract(p.verts[base + 1].xyz, a.xyz, edge1);
				VectorSubtract(p.verts[base + 2].xyz, a.xyz, edge2);
				CrossProduct(edge1, edge2, normal);
				VectorNormalize(normal);
				VectorSubtract(fd->vieworg, a.xyz, eye);
				if (DotProduct(eye, normal) < 0) VectorNegate(normal, normal);
			}

			VV in[16]; int inN = 0; float depthSum = 0.0f;
			for (int i = 0; i < p.numVerts && inN < 16; i++) {
				const polyVert_t& v = p.verts[base + i];
				float local[3] = { v.xyz[0] - fd->vieworg[0], v.xyz[1] - fd->vieworg[1], v.xyz[2] - fd->vieworg[2] };
				in[inN].tx = local[0]*fd->viewaxis[0][0] + local[1]*fd->viewaxis[0][1] + local[2]*fd->viewaxis[0][2];
				in[inN].ty = local[0]*fd->viewaxis[1][0] + local[1]*fd->viewaxis[1][1] + local[2]*fd->viewaxis[1][2];
				in[inN].tz = local[0]*fd->viewaxis[2][0] + local[1]*fd->viewaxis[2][1] + local[2]*fd->viewaxis[2][2];
				in[inN].opacity = v.modulate[3] / 255.0f;
                in[inN].s = v.st[0]; in[inN].t = v.st[1];
				float rgb[3] = {v.modulate[0]/255.0f, v.modulate[1]/255.0f, v.modulate[2]/255.0f};
                if (litSprite || (dsLighting && !additive)) {
                    float energy[3] = {spriteAmbient,spriteAmbient,spriteAmbient};
                    const auto shade = [&](const dxrtSceneLight_t* light) {
                        vec3_t direction;
                        VectorSubtract(light->origin,v.xyz,direction);
                        const float distance = VectorNormalize(direction);
                        const float range = distance/light->intensity;
                        if (range >= 1 || SpriteLightBlocked(v.xyz, light->origin)) return;
                        const float range2 = range*range;
                        const float cutoff = 1-range2*range2;
                        const float facing = std::fmax(0.0f, DotProduct(direction,normal));
                        const float strength = 1024*cutoff*cutoff*(0.24f+0.76f*facing)/(distance*distance+256);
                        for (int channel=0; channel<3; ++channel)
                            energy[channel] += light->color[channel]*strength;
                    };
                    if (dsLighting) {
                        for (const auto& light : s_sceneLights) shade(&light);
                    } else {
                        for (const auto* light : nearbyLights) shade(light);
                    }
                    for (int channel=0; channel<3; ++channel)
                        rgb[channel] = rgb[channel] * std::fmin(energy[channel], 8.0f);
                }
                in[inN].r = rgb[0]; in[inN].g = rgb[1]; in[inN].b = rgb[2];
				if (v.modulate[0]==0 && v.modulate[1]==0 && v.modulate[2]==0) { modBlack++; batchModBlk++; }
				if (v.modulate[3] < 8) modAlpha0++;
				batchVerts++;
				depthSum += in[inN].tx;
				inN++;
			}
			if (inN < 3) continue;

			VV buf1[24], buf2[24];
			int n1 = clipPlane(in, inN, buf1, 1, 0, 0, -NEAR_Z); /* near */
			if (n1 < 3) { clipNear++; continue; }
			int n2 = clipPlane(buf1, n1, buf2, tanX, -1, 0, 0);  /* left */
			if (n2 < 3) { clipSide++; continue; }
			n1 = clipPlane(buf2, n2, buf1, tanX,  1, 0, 0);      /* right */
			if (n1 < 3) { clipSide++; continue; }
			n2 = clipPlane(buf1, n1, buf2, tanY, 0, -1, 0);      /* top */
			if (n2 < 3) { clipSide++; continue; }
			n1 = clipPlane(buf2, n2, buf1, tanY, 0,  1, 0);      /* bottom */
			if (n1 < 3) { clipSide++; continue; }

			DrawItem di;
			di.tex = tex;
			// Preset alpha above one selects linear lighting in the UI shader while
            // retaining the original alpha-test cutoff.
            di.alphaTest = batchAlphaTest + (litSprite ? 1.0f : 0.0f);
			di.clamp = batchClamp;
            di.relief = hasMaterial && s_shaderMats[matIndex].relief;
            di.pbr = hasMaterial && s_shaderMats[matIndex].pbr;
            di.emissive = hasMaterial && s_shaderMats[matIndex].emissive;
            // All triangles made by wall clipping must use their original
            // surface's UV frame. A clipped triangle offset indexes a
            // different buffer and can point beyond the original quad.
            const size_t originalBase = clipWalls ? triangleOrigins[polyIdx] : size_t(base);
            const polyVert_t *q = source.verts.data() + originalBase;
            di.zone = hasMaterial && s_shaderMats[matIndex].tree && source.numVerts == 4 ?
                DXRT_DarkForest().Palette((q[0].xyz[0]+q[2].xyz[0])*.5f, (q[0].xyz[1]+q[2].xyz[1])*.5f) : 0;
            SpriteSkyUV* skyUV = skyUVs.empty() ? nullptr : &skyUVs[originalBase / source.numVerts];
            if (skyUV && skyUV->slot == -1) RegisterSpriteSky(*skyUV, q, source.numVerts, fd->vieworg, skyLight);
            di.lightUV[0] = di.lightUV[1] = di.viewUV[0] = di.viewUV[1] = 0;
            if ((di.relief || di.pbr) && source.numVerts == 4) {
                // Evaluate incident light in the uncut quad's texture axes.
                vec3_t center, tangent, bitangent;
                VectorAdd(q[0].xyz, q[2].xyz, center);
                VectorScale(center, 0.5f, center);
                VectorSubtract(q[1].xyz, q[0].xyz, tangent);
                VectorSubtract(q[3].xyz, q[0].xyz, bitangent);
                const float width = VectorNormalize(tangent);
                const float height = VectorNormalize(bitangent);
                if (width > 0.01f && height > 0.01f) {
                    vec3_t eye, surfaceNormal;
                    VectorSubtract(fd->vieworg, center, eye);
                    VectorNormalize(eye);
                    CrossProduct(tangent, bitangent, surfaceNormal);
                    const float incidence = std::fabs(DotProduct(eye, surfaceNormal));
                    const float reliefDepth = 3.0f * std::fmin(1.0f, incidence / 0.14f);
                    const float depthScale = reliefDepth / std::fmax(0.22f, incidence);
                    di.viewUV[0] = std::clamp(-DotProduct(eye,tangent) * depthScale *
                        (q[1].st[0]-q[0].st[0])/width, -0.075f, 0.075f);
                    di.viewUV[1] = std::clamp(-DotProduct(eye,bitangent) * depthScale *
                        (q[3].st[1]-q[0].st[1])/height, -0.075f, 0.075f);
                    if (di.pbr) {
                        di.viewUV[0] = DotProduct(eye, tangent) * (q[1].st[0] >= q[0].st[0] ? 1.f : -1.f);
                        di.viewUV[1] = DotProduct(eye, bitangent) * (q[3].st[1] >= q[0].st[1] ? 1.f : -1.f);
                    }
                }
                float weight = 1.0f;
                for (const auto& light : s_sceneLights) {
                    vec3_t direction;
                    VectorSubtract(light.origin, center, direction);
                    float distance = VectorNormalize(direction);
                    if (distance >= light.intensity || (oe2Lighting && SpriteLightBlocked(center, light.origin))) continue;
                    float w = 1.0f - distance / light.intensity;
                    w *= w * (light.color[0]+light.color[1]+light.color[2])/3.0f;
                    if (di.pbr && DotProduct(direction, normal) <= 0) continue;
                    di.lightUV[0] += w * DotProduct(direction,tangent);
                    di.lightUV[1] += w * DotProduct(direction,bitangent);
                    weight += w;
                }
                const float divisor = di.pbr && weight > 1 ? weight - 1 : weight;
                di.lightUV[0] *= (q[1].st[0] >= q[0].st[0] ? 1.f : -1.f) / divisor;
                di.lightUV[1] *= (q[3].st[1] >= q[0].st[1] ? 1.f : -1.f) / divisor;
            }
            di.additive = additive;
			{
				float depth = 0.0f;
				for (int ci = 0; ci < source.numVerts; ++ci) {
					vec3_t relative;
					VectorSubtract(q[ci].xyz, fd->vieworg, relative);
					depth += DotProduct(relative, fd->viewaxis[0]);
				}
				di.depth = depth / source.numVerts;
			}
			di.tris.reserve((n1 - 2) * 3);
			for (int i = 1; i + 1 < n1; i++) {
				int idx[3] = { 0, i, i+1 };
				bool bad = false; DxrtProjectedVertex triangle[3];
				for (int k = 0; k < 3; k++) {
					const VV& v = buf1[idx[k]];
					float invTx = (v.tx > 1e-4f) ? 1.0f / v.tx : 0.0f;
					float sx = xcenter - v.ty * xscale * invTx;
					float sy = ycenter - v.tz * yscale * invTx;
					if (sx < -lim || sx > lim || sy < -lim || sy > lim) { bad = true; break; }
					triangle[k] = {sx, sy, v.tx, v.s, v.t, v.r, v.g, v.b, v.opacity};
					if (skyUV && skyUV->slot >= 0) skyUV->Map(v.s, v.t, triangle[k].skyUV);
				}
				if (!bad) di.tris.insert(di.tris.end(), triangle, triangle + 3);
				else guardBad++;
			}
			if (!di.tris.empty()) { items.push_back(std::move(di)); emittedSub++; batchEmitted++; }
		}
		if (batchEmitted == 0) { zeroBatches++; if(nzb<8){ zbs[nzb].h=(int)p.hShader; zbs[nzb].n=p.numPolys; nzb++; } }
		if (nbb < 12 && batchVerts > 0 && batchModBlk * 4 > batchVerts) { /* >25% */
			bbs[nbb].h=(int)p.hShader; bbs[nbb].blk=batchModBlk; bbs[nbb].tot=batchVerts; bbs[nbb].nm="";
			int tidx = (int)p.hShader - DXRT_TEXTSHADER_HANDLE_BASE;
			if (tidx >= 0 && tidx < (int)s_shaderMats.size() && s_shaderMats[tidx].imageIdx >= 0)
				bbs[nbb].nm = s_shaderImages[s_shaderMats[tidx].imageIdx].name.c_str();
			else {
				int sidx = (int)p.hShader - DXRT_SHADER_HANDLE_BASE;
				if (sidx >= 0 && sidx < (int)s_shaderImages.size()) bbs[nbb].nm = s_shaderImages[sidx].name.c_str();
			}
			nbb++;
		}
	}

	/* Painter's algorithm: draw back-to-front (larger depth = farther). */
	std::stable_sort(items.begin(), items.end(), [](const DrawItem& a, const DrawItem& b) { return a.depth > b.depth; });
	/* Merge adjacent same-texture runs to reduce draw calls while preserving order. */
	std::vector<DrawItem> merged;
	merged.reserve(items.size());
	for (size_t i = 0; i < items.size(); i++) {
		if (items[i].tris.empty()) continue;
		if (!merged.empty() && merged.back().viewUV[0] == items[i].viewUV[0] && merged.back().viewUV[1] == items[i].viewUV[1] && merged.back().lightUV[0] == items[i].lightUV[0] && merged.back().lightUV[1] == items[i].lightUV[1] && merged.back().tex == items[i].tex && fabsf(merged.back().alphaTest - items[i].alphaTest) < 0.01f && merged.back().clamp == items[i].clamp && merged.back().additive == items[i].additive && merged.back().emissive == items[i].emissive && merged.back().zone == items[i].zone) {
			merged.back().tris.insert(merged.back().tris.end(), items[i].tris.begin(), items[i].tris.end());
		} else {
			merged.push_back(std::move(items[i]));
		}
	}
	int addedTris=0, addedCalls=0;
	for (size_t i = 0; i < merged.size(); i++) {
		const auto& batch = merged[i];
		if (batch.tris.empty()) continue;
		GL_AddUITriangles((int)batch.tris.size(), batch.tris.data(), batch.tex, batch.alphaTest,
			batch.clamp, batch.additive, (batch.relief || batch.pbr) ? batch.lightUV : nullptr,
			batch.viewUV, spriteDepth, batch.pbr, batch.emissive, batch.zone);
		addedTris += (int)(batch.tris.size()/3);
		addedCalls++;
	}
	static int _dd=0; if(++_dd<=6) {
		int resFail=0, resWhite=0;
		for(size_t pi=0;pi<s_scenePolys.size()&&pi<64;pi++){ tr_texture* t=DXRT_ResolveTexture(s_scenePolys[pi].hShader); if(!t) resFail++; else if(t==DXRT_WhiteTexture()) resWhite++; }
		FILE* f=fopen("C:\\OE_ClientTest\\dxr_diag.log","a");
		if(f){fprintf(f,"DRAW polys=%d sub=%d emit=%d cN=%d cS=%d g=%d zB=%d items=%d merged=%d added=%d/%d sampRes fail=%d white=%d(of%d) modBlk=%d modA0=%d\n",(int)s_scenePolys.size(),totalSub,emittedSub,clipNear,clipSide,guardBad,zeroBatches,(int)items.size(),(int)merged.size(),addedTris,addedCalls,resFail,resWhite,(int)(s_scenePolys.size()<64?s_scenePolys.size():64),modBlack,modAlpha0);
		if(nzb>0){fprintf(f,"  ZBATCHES:");for(int zi=0;zi<nzb;zi++)fprintf(f," h=%d n=%d",zbs[zi].h,zbs[zi].n);fprintf(f,"\n");}
		for(int bi=0;bi<nbb;bi++) fprintf(f,"  BLK h=%d %d/%d %s\n",bbs[bi].h,bbs[bi].blk,bbs[bi].tot,bbs[bi].nm?bbs[bi].nm:"");
		fclose(f);}
		ri.Printf(PRINT_ALL,"DXRT: DRAW polys=%d sub=%d emit=%d cull(N%d S%d) zB=%d modBlk=%d merged=%d tris=%d\n",(int)s_scenePolys.size(),totalSub,emittedSub,clipNear,clipSide,zeroBatches,modBlack,(int)merged.size(),addedTris);
	}
}

static tr_texture* DXRT_RawImageTexture(qhandle_t h)
{
	int idx = (int)h - DXRT_RAWIMAGE_HANDLE_BASE;
	if (idx < 0 || idx >= (int)s_rawImages.size()) return NULL;
	return GL_GetUITexture(s_rawImages[idx].texId);
}

static tr_texture* DXRT_ShaderTexture(qhandle_t h)
{
	int tidx = (int)h - DXRT_TEXTSHADER_HANDLE_BASE;
	if (tidx >= 0 && tidx < (int)s_shaderMats.size()) {
		int idx = s_shaderMats[tidx].imageIdx;
		if (idx < 0 || idx >= (int)s_shaderImages.size()) return NULL;
		return GL_GetUITexture(s_shaderImages[idx].texId);
	}
	int idx = (int)h - DXRT_SHADER_HANDLE_BASE;
	if (idx < 0 || idx >= (int)s_shaderImages.size()) return NULL;
	return GL_GetUITexture(s_shaderImages[idx].texId);
}

static float DXRT_ShaderAlphaTest(qhandle_t h)
{
	int tidx = (int)h - DXRT_TEXTSHADER_HANDLE_BASE;
	if (tidx >= 0 && tidx < (int)s_shaderMats.size()) return s_shaderMats[tidx].alphaTest;
	return 0.0f;
}

static bool DXRT_ShaderClamp(qhandle_t h)
{
	int tidx = (int)h - DXRT_TEXTSHADER_HANDLE_BASE;
	if (tidx >= 0 && tidx < (int)s_shaderMats.size()) return s_shaderMats[tidx].clamp;
	return false; /* default wrap */
}

static tr_texture* DXRT_WhiteTexture(void)
{
	static tr_texture* cached = NULL;
	if (cached) return cached;
	qhandle_t wh = DXRT_RegisterShaderImage("*white");
	cached = DXRT_ResolveTexture(wh);
	return cached;
}

static tr_texture* DXRT_ResolveTexture(qhandle_t h)
{
	tr_texture* tex = DXRT_RawImageTexture(h);
	if (tex) return tex;
	return DXRT_ShaderTexture(h);
}

static qhandle_t DXRT_UpdateRawImage(const char* name, const byte* rgba, int width, int height, qboolean nearest)
{
	if (!renderer || !name || !name[0] || !rgba || width <= 0 || height <= 0) return 0;

	for (size_t i = 0; i < s_rawImages.size(); i++) {
		if (s_rawImages[i].name == name) {
			GL_QueueRawUpload(s_rawImages[i].texId, rgba, width, height);
			s_rawImages[i].width  = width;
			s_rawImages[i].height = height;
			return (qhandle_t)(DXRT_RAWIMAGE_HANDLE_BASE + (int)i);
		}
	}

	if (s_nextRawTextureId >= DXRT_RAWIMAGE_MAX) return 0;

	dxrtImage_t img;
	img.name   = name;
	img.texId  = s_nextRawTextureId++;
	img.width  = width;
	img.height = height;
	s_rawImages.push_back(img);
	GL_QueueRawUpload(img.texId, rgba, width, height);
	return (qhandle_t)(DXRT_RAWIMAGE_HANDLE_BASE + (int)s_rawImages.size() - 1);
}

static qhandle_t DXRT_UpdateRawImage565(const char* name, const unsigned short* rgb565,
	int width, int height, int texWidth, int texHeight, qboolean nearest)
{
	if (!renderer || !name || !name[0] || !rgb565 ||
		width <= 0 || height <= 0 || width > texWidth || height > texHeight) {
		return 0;
	}
	{
		static bool once = false;
		if (!once) { once = true; ri.Printf(PRINT_ALL, "DXRT: UpdateRawImage565 '%s' %dx%d tex %dx%d\n", name, width, height, texWidth, texHeight); }
	}

	/* The UI shader samples an RGBA8 texture; convert the game's RGB565
	 * screen (only the used width x height part) into a full-size buffer. */
	static std::vector<unsigned> rgba;
	rgba.assign((size_t)texWidth * (size_t)texHeight, 0xFF000000u);

	for (int y = 0; y < height; y++) {
		const unsigned short* src = rgb565 + (size_t)y * texWidth;
		unsigned*             dst = rgba.data() + (size_t)y * texWidth;
		for (int x = 0; x < width; x++) {
			unsigned short c = src[x];
			unsigned r = (unsigned)((c >> 11) & 0x1F);
			unsigned g = (unsigned)((c >>  5) & 0x3F);
			unsigned b = (unsigned)( c        & 0x1F);
			r = (r << 3) | (r >> 2);
			g = (g << 2) | (g >> 4);
			b = (b << 3) | (b >> 2);
			dst[x] = 0xFF000000u | (b << 16) | (g << 8) | r;
		}
	}

	return DXRT_UpdateRawImage(name, (const byte*)rgba.data(), texWidth, texHeight, nearest);
}

/* Minimal TGA loader (type 2 uncompressed, type 10 RLE; 24/32 bpp, BGR[A]). */
static byte* DXRT_LoadTGA(const byte* buf, int len, int* outW, int* outH, bool worker = false)
{
	if (!buf || len < 18 || !outW || !outH) return NULL;
	*outW = 0; *outH = 0;

	int idLen   = buf[0];
	int cmapLen = buf[5] | (buf[6] << 8);
	int imgType = buf[2];
	int w       = buf[12] | (buf[13] << 8);
	int h       = buf[14] | (buf[15] << 8);
	int bpp     = buf[16];
	int desc    = buf[17];
	if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return NULL;
	if ((imgType != 2 && imgType != 10) || (bpp != 24 && bpp != 32)) return NULL;

	int psize = bpp / 8;
	int dataOff = 18 + idLen + cmapLen;
	if (dataOff > len) return NULL;

	byte* out = (byte*)(worker ? malloc(w * h * 4) : ri.Malloc(w * h * 4));
	if (!out) return NULL;

	bool topDown = (desc & 0x20) != 0;
	const byte* src = buf + dataOff;
	int srcLeft = len - dataOff;
	int pixels = w * h;

	for (int i = 0; i < pixels; ) {
		int runLen = 1;
		bool rle = false;
		if (imgType == 10) {
			if (srcLeft < 1) break;
			byte hdr = *src++; srcLeft--;
			rle = (hdr & 0x80) != 0;
			runLen = (hdr & 0x7F) + 1;
		}
		int copies = rle ? 1 : runLen;
		for (int c = 0; c < copies && i < pixels; c++) {
			if (srcLeft < psize) { i = pixels; break; }
			byte b = src[0], g = src[1], r = src[2], a = (psize == 4) ? src[3] : 255;
			src += psize; srcLeft -= psize;
			int reps = rle ? runLen : 1;
			for (int rep = 0; rep < reps && i < pixels; rep++, i++) {
				int x = i % w;
				int row = i / w;
				int y = topDown ? row : (h - 1 - row);
				byte* dst = out + ((size_t)y * w + x) * 4;
				dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = a;
			}
			if (rle) break; /* RLE packet wrote runLen pixels in one go */
		}
	}

	*outW = w; *outH = h;
	return out;
}

static byte* DXRT_LoadImageWIC(const byte* buf, int len, int* outW, int* outH, bool worker = false)
{
	if (!buf || len <= 0 || !outW || !outH) return NULL;
	*outW = 0; *outH = 0;

	const struct ComApartment {
		HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		~ComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }
	} com;
	if (FAILED(com.status) && com.status != RPC_E_CHANGED_MODE) return NULL;

	IWICImagingFactory* factory = NULL;
	HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
		IID_PPV_ARGS(&factory));
	if (FAILED(hr) || !factory) {
		hr = CoCreateInstance(CLSID_WICImagingFactory1, NULL, CLSCTX_INPROC_SERVER,
			IID_PPV_ARGS(&factory));
	}
	if (FAILED(hr) || !factory) return NULL;

	IWICStream* stream = NULL;
	hr = factory->CreateStream(&stream);
	byte* out = NULL;
	if (SUCCEEDED(hr) && stream) {
		hr = stream->InitializeFromMemory((BYTE*)buf, (DWORD)len);
		if (SUCCEEDED(hr)) {
			IWICBitmapDecoder* decoder = NULL;
			hr = factory->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnLoad, &decoder);
			if (SUCCEEDED(hr) && decoder) {
				IWICBitmapFrameDecode* frame = NULL;
				hr = decoder->GetFrame(0, &frame);
				if (SUCCEEDED(hr) && frame) {
					IWICFormatConverter* conv = NULL;
					hr = factory->CreateFormatConverter(&conv);
					if (SUCCEEDED(hr) && conv) {
						hr = conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
							WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
						if (SUCCEEDED(hr)) {
							UINT w = 0, h = 0;
							conv->GetSize(&w, &h);
							if (w > 0 && h > 0 && w <= 4096 && h <= 4096) {
								out = (byte*)(worker ? malloc(w * h * 4) : ri.Malloc(w * h * 4));
								if (out && SUCCEEDED(conv->CopyPixels(NULL, w * 4, w * h * 4, out))) {
									*outW = (int)w; *outH = (int)h;
								} else if (out) {
									if (worker) free(out);
									else ri.Free(out);
									out = NULL;
								}
							}
						}
						conv->Release();
					}
					frame->Release();
				}
				decoder->Release();
			}
		}
		stream->Release();
	}
	factory->Release();
	return out;
}

static byte* DXRT_LoadImageFile(const char* name, int* outW, int* outH)
{
	if (!name || !name[0]) return NULL;

	std::vector<std::string> tries;
	std::string n(name);
	tries.push_back(n);
	/* shader names usually omit the extension */
	const char* dot = strrchr(name, '.');
	if (!dot || strchr(dot, '/') || strchr(dot, '\\')) {
		tries.push_back(n + ".tga");
		tries.push_back(n + ".png");
		tries.push_back(n + ".jpg");
	}

	for (size_t i = 0; i < tries.size(); i++) {
		void* buf = NULL;
		int len = FS_ReadFile(tries[i].c_str(), &buf);
		if (len <= 0 || !buf) continue;
		size_t tnlen = strlen(tries[i].c_str());
		bool isTga = (tnlen >= 4 && !Q_stricmp(tries[i].c_str() + tnlen - 4, ".tga"));
		byte* pixels = NULL;
		if (isTga) {
			pixels = DXRT_LoadTGA((const byte*)buf, len, outW, outH);
		}
		if (!pixels) {
			pixels = DXRT_LoadImageWIC((const byte*)buf, len, outW, outH);
		}
		FS_FreeFile(buf);
		if (pixels) return pixels;
	}
	return NULL;
}

/* World surfaces share the DXR diffuse atlas. Registering happens during
 * map registration, before GL_LoadMegaTexture uploads the atlas on first use. */
static void DXRT_RegisterDsWorldImage(const char* logicalName, const byte* pixels,
	int width, int height, const refDsTexture_t& ds, bool tangentNormal, int maxSize)
{
	if (ds.width <= 0 || ds.height <= 0 || ds.paddedWidth <= 0 || ds.paddedHeight <= 0)
		return;
	const double nativeWidth = double(width) * ds.paddedWidth / ds.width;
	const double nativeHeight = double(height) * ds.paddedHeight / ds.height;
	const double scale = (std::min)(1.0, maxSize / (std::max)(nativeWidth, nativeHeight));
	const int atlasWidth = (std::max)(1, int(std::lround(nativeWidth * scale)));
	const int atlasHeight = (std::max)(1, int(std::lround(nativeHeight * scale)));
	std::vector<byte> padded(size_t(atlasWidth) * atlasHeight * 4);
	// The converted .proc preserves the ROM UVs. Extend the edges to cover
	// padding and reverse the exported PNG's top-down row order.
	DXRT_ParallelFor(atlasHeight, [&](unsigned y) {
		const int sy = height - 1 - (std::min)(height - 1,
			int(uint64_t(y) * ds.paddedHeight * height / (uint64_t(atlasHeight) * ds.height)));
		for (int x = 0; x < atlasWidth; ++x) {
			const int sx = (std::min)(width - 1,
				int(uint64_t(x) * ds.paddedWidth * width / (uint64_t(atlasWidth) * ds.width)));
			byte* dst = padded.data() + (size_t(y) * atlasWidth + x) * 4;
			memcpy(dst, pixels + (size_t(sy) * width + sx) * 4, 4);
			if (tangentNormal) dst[1] = 255 - dst[1];
		}
	});
	GL_RegisterTexture(logicalName, atlasWidth, atlasHeight, padded.data());
}

void DXRT_RegisterWorldTexture(const char* logicalName, const char* imageName,
	const refDsTexture_t* dsTexture, bool tangentNormal)
{
	if (!logicalName || !logicalName[0] || !imageName || !imageName[0]) return;
	if (!s_worldTextureAttempts.emplace(logicalName).second) return;
	int width = 0, height = 0;
	byte* pixels = DXRT_LoadImageFile(imageName, &width, &height);
	if (!pixels || width <= 0 || height <= 0) {
		if (pixels) ri.Free(pixels);
		return;
	}
	if (dsTexture)
		DXRT_RegisterDsWorldImage(logicalName, pixels, width, height, *dsTexture, tangentNormal,
			strcmp(dsTexture->path, imageName) == 0 ? 2048 : 1024);
	else
		GL_RegisterTexture(logicalName, width, height, pixels);
	ri.Free(pixels);
}

bool DXRT_RegisterWorldMaterialMaps(const char* logicalName, const char* const paths[4], float tile[4],
	const refDsTexture_t* dsTexture, bool resampleChannels)
{
	struct Channel {
		std::vector<byte> encoded;
		std::unique_ptr<byte, decltype(&free)> decoded{nullptr, &free};
		int width = 0;
		int height = 0;
	} channels[4];
	// Read and release one engine file at a time. Its filesystem and hunk
	// allocator belong to the main thread, even when decoding runs in parallel.
	for (unsigned i = 0; i < 4; ++i) {
		if (!paths[i] || !paths[i][0]) return false;
		void* file = nullptr;
		const int length = FS_ReadFile(paths[i], &file);
		if (length > 0 && file) {
			const auto* data = static_cast<const byte*>(file);
			channels[i].encoded.assign(data, data + length);
		}
		if (file) FS_FreeFile(file);
	}
	DXRT_ParallelFor(4, [&](unsigned i) {
		auto& channel = channels[i];
		if (channel.encoded.empty()) return;
		const char* ext = strrchr(paths[i], '.');
		if (ext && _stricmp(ext, ".tga") == 0)
			channel.decoded.reset(DXRT_LoadTGA(channel.encoded.data(), (int)channel.encoded.size(),
				&channel.width, &channel.height, true));
		if (!channel.decoded)
			channel.decoded.reset(DXRT_LoadImageWIC(channel.encoded.data(), (int)channel.encoded.size(),
				&channel.width, &channel.height, true));
	});
	int width = 0, height = 0;
	for (unsigned i = 0; i < 4; ++i) {
		auto& channel = channels[i];
		if (!channel.decoded) {
			byte* pixels = DXRT_LoadImageFile(paths[i], &channel.width, &channel.height);
			if (!pixels) return false;
			const size_t bytes = size_t(channel.width) * channel.height * 4;
			channel.decoded.reset(static_cast<byte*>(malloc(bytes)));
			if (channel.decoded) memcpy(channel.decoded.get(), pixels, bytes);
			ri.Free(pixels);
			if (!channel.decoded) return false;
		}
		if (!resampleChannels && (channel.width != channels[0].width || channel.height != channels[0].height))
			return false;
		width = (std::max)(width, channel.width);
		height = (std::max)(height, channel.height);
	}
	// In an MD3 material a constant metallic or AO mask often has a much smaller
	// image than the coat's roughness. All four channels cover the same UV domain.
	std::vector<int> sourceX[4];
	for (unsigned i = 0; i < 4; ++i) {
		if (channels[i].width == width) continue;
		sourceX[i].resize(width);
		for (int x = 0; x < width; ++x)
			sourceX[i][x] = int((2ull*x+1) * channels[i].width / (2ull*width));
	}
	std::vector<byte> packed(size_t(width) * height * 4);
	// Linear channels in RGBA order: roughness, metallic, specular, AO.
	const unsigned rowsPerJob = 32;
	DXRT_ParallelFor((height + rowsPerJob - 1) / rowsPerJob, [&](unsigned job) {
		const unsigned end = (std::min)((job + 1) * rowsPerJob, unsigned(height));
		for (unsigned y = job * rowsPerJob; y < end; ++y) {
			byte* row = packed.data() + size_t(y) * width * 4;
			for (unsigned i = 0; i < 4; ++i) {
				const auto& channel = channels[i];
				const size_t sy = (2ull*y+1) * channel.height / (2ull*height);
				const byte* src = channel.decoded.get() + sy * channel.width * 4;
				if (sourceX[i].empty()) {
					for (int x = 0; x < width; ++x) row[x*4+i] = src[x*4];
				} else {
					for (int x = 0; x < width; ++x) row[x*4+i] = src[sourceX[i][x]*4];
				}
			}
		}
	});
	if (dsTexture)
		DXRT_RegisterDsWorldImage(logicalName, packed.data(), width, height, *dsTexture, false, 1024);
	else
		GL_RegisterTexture(logicalName, width, height, packed.data());
	GL_FindMegaTile(logicalName, tile[0], tile[1], tile[2], tile[3]);
	return tile[0] >= 0 && tile[1] >= 0 && tile[2] > 0 && tile[3] > 0;
}

static int DXRT_FindShaderImage(const char* name)
{
	if (!name) return -1;
	for (size_t i = 0; i < s_shaderImages.size(); i++) {
		if (s_shaderImages[i].name == name) return (int)i;
	}
	return -1;
}

static qhandle_t DXRT_ShaderHandleForIndex(int idx)
{
	if (idx < 0) return 0;
	return (qhandle_t)(DXRT_SHADER_HANDLE_BASE + idx);
}

/* CL_Hw: UploadImageEx uploads "*oetex/<id>" (RGBA), RegisterShaderText makes
 * "*oetex/<id>/<blend>" referencing it.  Make that texture usable as a shader. */
static void DXRT_UploadShaderImageEx(const char* name, const byte* rgba, int width, int height, int flags)
{
	(void)flags;
	if (!renderer || !name || !name[0] || !rgba || width <= 0 || height <= 0) return;

	int idx = DXRT_FindShaderImage(name);
	if (idx >= 0) {
		GL_Upload32(s_shaderImages[idx].texId, (unsigned*)rgba, width, height, 0, 0);
		s_shaderImages[idx].width = width;
		s_shaderImages[idx].height = height;
		return;
	}
	if (s_nextRawTextureId > DXRT_TEXTURE_ID_MAX) return;
	dxrtImage_t img;
	img.name = name; img.texId = s_nextRawTextureId++; img.width = width; img.height = height;
	s_shaderImages.push_back(img);
	GL_Upload32(img.texId, (unsigned*)rgba, width, height, 0, 0);
}

static bool DXRT_StrContainsI(const char* s, const char* needle) {
	if (!s || !needle) return false;
	for (const char* p = s; *p; p++) {
		const char* a = p; const char* b = needle;
		while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
		if (!*b) return true;
	}
	return false;
}

static qhandle_t DXRT_RegisterShaderText(const char* name, const char* text)
{
	if (!name || !name[0]) return 0;
	if (!strncmp(name, "*ds/", 4))
		ri.Printf(PRINT_DEVELOPER, "DXRT: DS shader %s | %.100s\n", name, text ? text : "");

	bool isDsOe = (!strncmp(name, "*oetex/", 7) || !strncmp(name, "*ds/", 4));
	if (isDsOe) {
		/* resolve base image */
		int imgIdx = -1;
		{
			std::string n(name);
			while (n.size() > 5) {
				int idx = DXRT_FindShaderImage(n.c_str());
				if (idx >= 0) { imgIdx = idx; break; }
				size_t sl = n.rfind('/');
				if (sl == std::string::npos || sl <= 4) break;
				n.resize(sl);
			}
		}
		if (imgIdx < 0 && text && DXRT_StrContainsI(text, "$whiteimage")) {
			int widx = DXRT_FindShaderImage("*white");
			if (widx < 0) { qhandle_t wh = DXRT_RegisterShaderImage("*white"); (void)wh; widx = DXRT_FindShaderImage("*white"); }
			imgIdx = widx;
		}
		if (imgIdx < 0) {
			qhandle_t h = DXRT_RegisterShaderImage(name);
			if (h >= (qhandle_t)DXRT_SHADER_HANDLE_BASE && h < (qhandle_t)DXRT_TEXTSHADER_HANDLE_BASE)
				imgIdx = (int)h - DXRT_SHADER_HANDLE_BASE;
			else if (!h) {
				/* retry prefix */
				std::string n(name);
				while (n.size() > 5) {
					int idx = DXRT_FindShaderImage(n.c_str());
					if (idx >= 0) { imgIdx = idx; break; }
					size_t sl = n.rfind('/'); if (sl == std::string::npos || sl <= 4) break; n.resize(sl);
				}
			}
		}
		dxrtShaderMat_t mat;
		mat.tree = strstr(name, "/tree/") != nullptr;
		mat.relief = imgIdx >= 0 && strstr(name, "/relief/") != nullptr &&
            s_shaderImages[imgIdx].name.find("/relief") != std::string::npos;
		mat.pbr = imgIdx >= 0 && strstr(name, "/pbr/") != nullptr &&
            s_shaderImages[imgIdx].name.find("/pbr") != std::string::npos;
		mat.emissive = imgIdx >= 0 && strstr(name, "/emissive/") != nullptr &&
			s_shaderImages[imgIdx].name.find("/emissive") != std::string::npos;
		if (mat.pbr)
			ri.Printf(PRINT_DEVELOPER, "DX12 RTX: projected PBR shader %s\n", name);
		mat.imageIdx = imgIdx;
		mat.blend = 0;
		mat.alphaTest = 0.0f;
		mat.clamp = (text && DXRT_StrContainsI(text, "clampMap")) ? true : false;
		if (text && DXRT_StrContainsI(text, "alphaFunc")) mat.alphaTest = 128.0f/255.0f; /* GE128 */
		if (text && DXRT_StrContainsI(text, "blendFunc")) mat.blend = 2;
        if (text && DXRT_StrContainsI(text,"blendFunc GL_SRC_ALPHA GL_ONE ") ) mat.blend = 3;
		s_shaderMats.push_back(mat);
		return (qhandle_t)(DXRT_TEXTSHADER_HANDLE_BASE + (int)s_shaderMats.size() - 1);
	}

	qhandle_t h = DXRT_RegisterShaderImage(name);
	return h ? h : 1;
}

static qhandle_t DXRT_RegisterShaderImage(const char* name)
{
	if (!name || !name[0]) return 0;
	if (!strncmp(name, "*dsimage/", 9)) return 0;

	{
		int idx = DXRT_FindShaderImage(name);
		if (idx >= 0) return DXRT_ShaderHandleForIndex(idx);
		if (!strncmp(name, "*oetex/", 7) || !strncmp(name, "*ds/", 4)) {
			std::string n(name);
			while (n.size() > 5) {
				idx = DXRT_FindShaderImage(n.c_str());
				if (idx >= 0) return DXRT_ShaderHandleForIndex(idx);
				size_t sl = n.rfind('/');
				if (sl == std::string::npos || sl <= 4) break;
				n.resize(sl);
			}
		}
	}
	if (!renderer) return 0;
	if (s_nextRawTextureId > DXRT_TEXTURE_ID_MAX) return 0;

	int w = 0, h = 0;
	byte* pixels = DXRT_LoadImageFile(name, &w, &h);
	if (!pixels) {
		/* Common placeholders: white image, console font handled separately. */
		if (!Q_stricmp(name, "white") || !Q_stricmp(name, "*white")) {
			unsigned px = 0xFFFFFFFFu;
			dxrtImage_t img; img.name = name; img.texId = s_nextRawTextureId++; img.width = 1; img.height = 1;
			s_shaderImages.push_back(img);
			GL_Upload32(img.texId, &px, 1, 1, 0, 0);
			return (qhandle_t)(DXRT_SHADER_HANDLE_BASE + (int)s_shaderImages.size() - 1);
		}
		if (!strncmp(name, "*ds/", 4) || !strncmp(name, "*oetex/", 7)) return 0; /* will be uploaded later */
		ri.Printf(PRINT_DEVELOPER, "DXRT: RegisterShader '%s' not found\n", name);
		return 0;
	}

	dxrtImage_t img;
	img.name   = name;
	img.texId  = s_nextRawTextureId++;
	img.width  = w;
	img.height = h;
	s_shaderImages.push_back(img);
	GL_Upload32(img.texId, (unsigned*)pixels, w, h, 0, 0);
	ri.Free(pixels);
	return (qhandle_t)(DXRT_SHADER_HANDLE_BASE + (int)s_shaderImages.size() - 1);
}

static void DXRT_RegisterFont(const char* fontName, int pointSize, fontInfo_t* font)
{
	if (!font || !fontName) return;
	memset(font, 0, sizeof(*font));
	if (pointSize <= 0) pointSize = 12;

	char datName[MAX_QPATH];
	Com_sprintf(datName, sizeof(datName), "fonts/fontImage_%i.dat", pointSize);
	void* fileBuf = NULL;
	int len = FS_ReadFile(datName, &fileBuf);
	if (len != (int)sizeof(fontInfo_t) || !fileBuf) {
		if (fileBuf) FS_FreeFile(fileBuf);
		ri.Printf(PRINT_ALL, "DXRT: RegisterFont '%s' size %d - missing %s (%d bytes)\n",
			fontName, pointSize, datName, len);
		return;
	}

	const byte* fd = (const byte*)fileBuf;
	int off = 0;
	auto rdInt = [&]() -> int {
		int v = fd[off] | (fd[off+1] << 8) | (fd[off+2] << 16) | (fd[off+3] << 24);
		off += 4; return v;
	};
	auto rdFloat = [&]() -> float {
		union { byte b[4]; float f; } u;
		u.b[0]=fd[off]; u.b[1]=fd[off+1]; u.b[2]=fd[off+2]; u.b[3]=fd[off+3];
		off += 4; return u.f;
	};

	for (int i = 0; i < GLYPHS_PER_FONT; i++) {
		font->glyphs[i].height      = rdInt();
		font->glyphs[i].top         = rdInt();
		font->glyphs[i].bottom      = rdInt();
		font->glyphs[i].pitch       = rdInt();
		font->glyphs[i].xSkip       = rdInt();
		font->glyphs[i].imageWidth  = rdInt();
		font->glyphs[i].imageHeight = rdInt();
		font->glyphs[i].s           = rdFloat();
		font->glyphs[i].t           = rdFloat();
		font->glyphs[i].s2          = rdFloat();
		font->glyphs[i].t2          = rdFloat();
		font->glyphs[i].glyph       = rdInt();
		memcpy(font->glyphs[i].shaderName, fd + off, 32);
		off += 32;
	}
	font->glyphScale = rdFloat();
	(void)(fd + off); /* original name ignored; use dat path */
	strncpy(font->name, datName, sizeof(font->name) - 1);
	font->name[sizeof(font->name) - 1] = '\0';
	FS_FreeFile(fileBuf);

	for (int i = GLYPH_START; i < GLYPH_END; i++) {
		if (font->glyphs[i].shaderName[0]) {
			font->glyphs[i].glyph = DXRT_RegisterShaderImage(font->glyphs[i].shaderName);
		}
	}
	ri.Printf(PRINT_DEVELOPER, "DXRT: RegisterFont '%s' %dpt loaded (%s, scale %.3f)\n",
		fontName, pointSize, datName, font->glyphScale);
}

/* One-time setup of everything the raytraced frame needs.  This used to be
 * done inside re.RenderScene, but a frame that only draws UI (menus, the
 * phone screen) never calls RenderScene, so EndFrame needs it as well. */
static void DXRT_EnsureRaytracingInit(void)
{
	if (s_raytracingInit || !s_dxrtInited || !renderer) return;

	GL_InitRaytracing(glConfig.vidWidth, glConfig.vidHeight);
	GL_InitClearPass(lightTexture);
	GL_InitUI();
	GL_InitCompositePass(albedoTexture, lightTexture, compositeStagingTexture, compositeTexture, uiTexture, aoTexture, dlssTexture, sceneDepthTexture, motionTexture, temporalHistoryTexture, hudlessTexture);

	/* albedo/light are created in an SRV state by tinydx; GL_Render and
	 * GL_BeginUIFrame expect COPY_SOURCE on entry. */
	GL_WaitForPreviousFrame();
	m_commandAllocator->Reset();
	m_commandList->Reset(m_commandAllocator.Get(), nullptr);
	{
		D3D12_RESOURCE_BARRIER b[2] = {};
		auto srv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		b[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		b[0].Transition.pResource = albedoTexture->dx_resource;
		b[0].Transition.StateBefore = srv;
		b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
		b[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		b[1] = b[0];
		b[1].Transition.pResource = lightTexture->dx_resource;
		m_commandList->ResourceBarrier(2, b);
	}
	m_commandList->Close();
	ID3D12CommandList* cl[] = { m_commandList.Get() };
	m_commandQueue->ExecuteCommandLists(1, cl);
	GL_WaitForPreviousFrame();
	s_raytracingInit = true;
}

refexport_t* GetRefAPI(int apiVersion, refimport_t* rimp) {
	if (apiVersion != REF_API_VERSION) {
		rimp->Printf(PRINT_ALL, "DXRT: version mismatch\n");
		return nullptr;
	}
	ri = *rimp;
	ri.Printf(PRINT_ALL, "DXRT: GetRefAPI v%d\n", apiVersion);
	Com_Memset(&re, 0, sizeof(re));
	re.Shutdown = [](qboolean dw) {
		if (dw) {
			ri.Cmd_RemoveCommand("screenshot");
			ri.Cmd_RemoveCommand("screenshotJPEG");
			GLimp_Shutdown();
		}
	};
	re.BeginRegistration = [](glconfig_t* cfg) {
		ri.Cmd_AddCommand("screenshot", DXRT_Screenshot_f);
		ri.Cmd_AddCommand("screenshotJPEG", DXRT_ScreenshotJPEG_f);
		glConfig = *cfg;
		ri.Printf(PRINT_ALL, "DXRT: BeginReg %dx%d\n", cfg->vidWidth, cfg->vidHeight);
		int w = cfg->vidWidth, h = cfg->vidHeight;
		if (w <= 0) w = glConfig.vidWidth;
		if (h <= 0) h = glConfig.vidHeight;
        const int configuredWidth = ri.Cvar_Get("r_width","0",CVAR_ARCHIVE)->integer;
        const int configuredHeight = ri.Cvar_Get("r_height","0",CVAR_ARCHIVE)->integer;
        if (configuredWidth > 0 && configuredHeight > 0) {
            w = configuredWidth;
            h = configuredHeight;
        }
		if (w <= 0) w = 1280;
		if (h <= 0) h = 720;
		if (!DXRT_EnsureWindow(w, h)) {
			ri.Error(ERR_FATAL, "DXRT: failed to create the render window (SDL): %s", SDL_GetError());
		}
        SDL_GetWindowSize(s_sdlWindow, &w, &h);
		glConfig.vidWidth = w;
		glConfig.vidHeight = h;
		if (!DXRT_CreateDeviceAndSwapChain(w, h)) {
			ri.Error(ERR_FATAL, "DXRT: D3D12/swapchain initialization failed. Check GPU/DXR support, drivers, and window.");
		}
		if (!s_worldTextureAtlasInitialized) {
			GL_InitMegaTextures();
			s_worldTextureAtlasInitialized = true;
		}
		/* report the real size back to the client (GL does the same) */
		*cfg = glConfig;
	};
	re.RegisterModel = [](const char* name) -> qhandle_t {
		if (!name || !name[0]) return 0;
		const char* ext = strrchr(name, '.');
		if (tr.numModels < 1) tr.numModels = 1; /* slot 0 reserved */
		for (int h = 1; h < tr.numModels && h < MAX_MOD_KNOWN; h++) {
			model_t* m = tr.models[h];
			if (m && !strcmp(m->name, name)) return (m->type == MOD_BAD) ? 0 : h;
		}
		if (tr.numModels >= MAX_MOD_KNOWN) {
			ri.Printf(PRINT_ALL, "DXRT: RegisterModel '%s' - MAX_MOD_KNOWN\n", name);
			return 0;
		}
		model_t* mod = (model_t*)calloc(1, sizeof(model_t));
		if (!mod) return 0;
		strncpy(mod->name, name, MAX_QPATH - 1);
		mod->name[MAX_QPATH - 1] = 0;
		mod->index = tr.numModels;
		mod->type = MOD_BAD;
		/* Minimal MD3 -> DXR mesh/BLAS (frame 0). BSP/world/submodels still TODO. */
		{
			bool tryMd3 = (ext && (!Q_stricmp(ext, ".md3")));
			char tryName[MAX_QPATH];
			strncpy(tryName, name, sizeof(tryName)-1); tryName[sizeof(tryName)-1]=0;
			void* buf = NULL;
			int len = FS_ReadFile(tryName, &buf);
			if (len <= 0 && !tryMd3 && !ext) {
				Com_sprintf(tryName, sizeof(tryName), "%s.md3", name);
				len = FS_ReadFile(tryName, &buf);
				tryMd3 = true;
			}
			if (len > 0 && buf) {
				md3Header_t* md3 = (md3Header_t*)buf;
				bool isMd3 = (md3->ident == MD3_IDENT);
				if (!isMd3) {
					/* also try .md3 if we loaded something else by name */
					FS_FreeFile(buf); buf = NULL;
					if (!tryMd3) {
						Com_sprintf(tryName, sizeof(tryName), "%s.md3", name);
						len = FS_ReadFile(tryName, &buf);
						if (len > 0 && buf) { md3 = (md3Header_t*)buf; isMd3 = (md3->ident == MD3_IDENT); }
					}
				}
				if (isMd3 && md3->version == MD3_VERSION) {
                    mod->type = (modtype_t)MOD_MESH;
					mod->md3[0] = md3; /* keep buffer alive */
					mod->numLods = 1;
					mod->dataSize = len;
					void* dxr = GL_LoadMD3RaytracedMesh(md3, 0);
					if (dxr) {
						mod->dxrMesh[0] = dxr;
						r_invalidateDXRData = 1;
						ri.Printf(PRINT_ALL, "DXRT: RegisterModel MD3 '%s' -> hModel %d (frame0 DXR mesh)\n", name, tr.numModels);
					} else {
						ri.Printf(PRINT_ALL, "DXRT: RegisterModel MD3 '%s' loaded but DXR mesh failed\n", name);
					}
				} else if (buf) {
					FS_FreeFile(buf); /* not an MD3 we can use yet (BSP/MDR/other) */
				}
			}
		}
		if (mod->type == MOD_BAD) {
            /* Keep handle valid for callers; TLAS guards skip MOD_BAD/null dxrMesh. */
			ri.Printf(PRINT_DEVELOPER, "DXRT: RegisterModel '%s' -> hModel %d (no DXR mesh/BLAS)\n", name, tr.numModels);
		}
		tr.models[tr.numModels] = mod;
		const qhandle_t handle = (qhandle_t)tr.numModels++;
		return mod->type == MOD_BAD && ext && !Q_stricmp(ext, ".md3") ? 0 : handle;
	};
	re.RegisterSkin = [](const char*) -> qhandle_t { return 0; };
	re.RegisterShader = [](const char* name) -> qhandle_t {
		qhandle_t h = DXRT_RegisterShaderImage(name);
		return h ? h : 1;
	};
	re.RegisterShaderNoMip = [](const char* name) -> qhandle_t {
		qhandle_t h = DXRT_RegisterShaderImage(name);
		return h ? h : 1;
	};
	re.LoadWorld = [](const char* n) {
		ri.Printf(PRINT_ALL, "DXRT: LoadWorld '%s'\n", n ? n : "");
		if (n) { strncpy(map_name, n, sizeof(map_name) - 1); map_name[sizeof(map_name) - 1] = 0; }
		extern void DXRT_LoadWorld(const char* name);
		DXRT_LoadWorld(n);
		r_invalidateDXRData = 1;
	};
	re.SetWorldVisData = [](const byte*) {};
	re.EndRegistration = []() {};
	re.ClearScene = []() {
		memset(&tr.dxr_refdef, 0, sizeof(tr.dxr_refdef));
		tr.dxr_refdef.entities = tr.dxr_entities;
		tr.dxr_refdef.num_entities = 0;
		s_scenePolys.clear();
		s_sceneLights.clear();
	};
	re.AddRefEntityToScene = [](const refEntity_t* ent) {
		if (!ent) return;
		if (tr.dxr_refdef.num_entities >= MAX_REFENTITIES_DXR) return;
		trRefEntity_t* dxr = &tr.dxr_entities[tr.dxr_refdef.num_entities++];
		memset(dxr, 0, sizeof(*dxr));
		dxr->e = *ent;
		tr.dxr_refdef.entities = tr.dxr_entities;
	};
	re.AddPolyToScene = [](qhandle_t hShader, int numVerts, const polyVert_t* verts, int num) {
		if (!verts || numVerts < 3 || num < 1) return;
		int total = numVerts * num;
		if (total > 65536) total = 65536;
		dxrtPoly_t p; p.hShader = hShader; p.numVerts = numVerts; p.numPolys = num;
		p.verts.assign(verts, verts + total);
		s_scenePolys.push_back(std::move(p));
		static int _aps=0; if(++_aps<=3) { FILE* f=fopen("C:\\OE_ClientTest\\dxr_diag.log","a"); if(f){fprintf(f,"APS nv=%d num=%d tot=%d h=%d\n",numVerts,num,total,(int)hShader);fclose(f);} }
	};
	re.LightForPoint = [](vec3_t, vec3_t ambient, vec3_t directed, vec3_t direction) -> int {
		VectorClear(ambient);
		VectorClear(directed);
		VectorClear(direction);
		return 0;
	};
	auto addSceneLight = [](const vec3_t origin, float intensity, float r, float g, float b) {
		if (!origin || intensity <= 0.0f || !std::isfinite(intensity)) return;
		if (s_sceneLights.size() >= 256) return;
		dxrtSceneLight_t light = {};
		VectorCopy(origin, light.origin);
		light.intensity = intensity;
		light.color[0] = r;
		light.color[1] = g;
		light.color[2] = b;
		s_sceneLights.push_back(light);
	};
	re.AddLightToScene = addSceneLight;
	re.AddAdditiveLightToScene = addSceneLight;
	re.RenderScene = [](const refdef_t* fd) {
		if (!s_dxrtInited) {
			if (!s_hwnd) s_hwnd = GetActiveWindow();
			if (!s_hwnd) s_hwnd = GetForegroundWindow();
			if (s_hwnd && glConfig.vidWidth > 0) DXRT_CreateDeviceAndSwapChain(glConfig.vidWidth, glConfig.vidHeight);
		}
		if (!s_dxrtInited || !fd) return;
		DXRT_EnsureRaytracingInit();
		if (!s_raytracingInit) return;
		/* minimal refdef plumbing -> tr.dxr_refdef (DXR path reads view/entities from it) */
		tr.refdef = *fd;
		tr.dxr_refdef.x = fd->x; tr.dxr_refdef.y = fd->y;
		tr.dxr_refdef.width = fd->width; tr.dxr_refdef.height = fd->height;
		tr.dxr_refdef.fov_x = fd->fov_x; tr.dxr_refdef.fov_y = fd->fov_y;
		VectorCopy(fd->vieworg, tr.dxr_refdef.vieworg);
		memcpy(tr.dxr_refdef.viewaxis, fd->viewaxis, sizeof(tr.dxr_refdef.viewaxis));
		tr.dxr_refdef.time = fd->time;
		tr.dxr_refdef.rdflags = fd->rdflags;
		memcpy(tr.dxr_refdef.areamask, fd->areamask, sizeof(tr.dxr_refdef.areamask));
		tr.dxr_refdef.floatTime = fd->time * 0.001f;
		tr.dxr_refdef.entities = tr.dxr_entities;
		DXRT_SubmitIdTech4Lights();
		/* The DXR light list is rebuilt from the static map lights on every
		 * frame. Append this frame's engine lights before GL_Render builds it. */
		for (size_t i = 0; i < s_sceneLights.size(); ++i) {
			const dxrtSceneLight_t& light = s_sceneLights[i];
			GL_RegisterWorldLight(NULL,
				light.origin[0], light.origin[1], light.origin[2], light.intensity,
				0, light.color[0], light.color[1], light.color[2], LD_INFINITE);
		}
		if (fd->width > 0) {
			sky_map_x = (float)fd->x / (float)fd->width;
			sky_map_y = (float)fd->y / (float)fd->height;
			sky_map_w = (float)fd->width  / (float)(glConfig.vidWidth  > 0 ? glConfig.vidWidth  : fd->width);
			sky_map_h = (float)fd->height / (float)(glConfig.vidHeight > 0 ? glConfig.vidHeight : fd->height);
		}
		int bx = 0, by = 0, bw = glConfig.vidWidth, bh = glConfig.vidHeight;
        const bool clHwOnly = (fd->rdflags & RDF_NOWORLDMODEL) && tr.dxr_refdef.num_entities == 0 && !s_scenePolys.empty();
        g_clHwOnlyFrame = clHwOnly;
        spriteSkyReceivers.clear();
        // CPU-only projection overlaps the previous dispatch. Resolve new world
        // resources after the fence on the first frame of a map.
        const bool projectEarly = !clHwOnly && !r_invalidateDXRData;
        if (projectEarly) DXRT_DrawScenePolys(fd);
        GL_BeginRendering(&bx, &by, &bw, &bh);
        if (!clHwOnly) {
            if (r_invalidateDXRData) {
                extern void GL_FinishDXRLoading();
                GL_FinishDXRLoading();
                r_invalidateDXRData = 0;
            }
            if (!projectEarly) DXRT_DrawScenePolys(fd);
            GL_Render(fd->vieworg[0], fd->vieworg[1], fd->vieworg[2], (vec_t (*)[3])fd->viewaxis);
		} else {
			/* CL_Hw/OE path: geometry is rasterized as UI polys below. Skip ray dispatch
			 * but satisfy albedo/light state transitions expected by GL_EndRendering. */
			r_invalidateDXRData = 0;
			extern tr_texture* albedoTexture; extern tr_texture* lightTexture;
			extern ComPtr<ID3D12GraphicsCommandList4> m_commandList;
			if (m_commandList && albedoTexture && lightTexture) {
				D3D12_RESOURCE_BARRIER b[2] = {};
				b[0].Transition.pResource = albedoTexture->dx_resource;
				b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
				b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
				b[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
				b[1] = b[0];
				b[1].Transition.pResource = lightTexture->dx_resource;
				b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
				b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
				m_commandList->ResourceBarrier(2, b);
			}
		}
		/* CL_Hw/OE mode: polys added via AddPolyToScene (no Q3 world model in DXR).
		 * Rasterize projected to screen and draw as UI-layer geometry (before overlay). */
		if (clHwOnly) {
			DXRT_DrawScenePolys(fd);
		}
		/* the frame is finished (UI + composite + present) in re.EndFrame */
		s_sceneRendered = true;
	};
	re.SetColor = [](const float* rgba) {
		if (rgba) {
			s_uiColor[0] = rgba[0]; s_uiColor[1] = rgba[1];
			s_uiColor[2] = rgba[2]; s_uiColor[3] = rgba[3];
		} else {
			s_uiColor[0] = s_uiColor[1] = s_uiColor[2] = s_uiColor[3] = 1.0f;
		}
	};
	re.DrawStretchPic = [](float x, float y, float w, float h,
		float s1, float t1, float s2, float t2, qhandle_t hShader) {
		tr_texture* tex = DXRT_ResolveTexture(hShader);
		if (!tex) return;
		GL_AddUITexturedQuad(x, y, w, h, s1, t1, s2, t2, tex, s_uiColor);
	};
	re.DrawStretchRaw = [](int, int, int, int, int, int, const byte*, int, qboolean) {};
	re.UpdateRawImage = [](const char* name, const byte* rgba, int texWidth, int texHeight, qboolean nearest) -> qhandle_t {
		return DXRT_UpdateRawImage(name, rgba, texWidth, texHeight, nearest);
	};
	re.UpdateRawImage565 = [](const char* name, const unsigned short* rgb565, int width, int height,
		int texWidth, int texHeight, qboolean nearest) -> qhandle_t {
		return DXRT_UpdateRawImage565(name, rgb565, width, height, texWidth, texHeight, nearest);
	};
	re.UploadCinematic = [](int, int, int, int, const byte*, int, qboolean) {};
	re.UploadImageEx = [](const char* name, const byte* rgba, int width, int height, int flags) {
		/* CL_Hw/CL_Ds upload *oetex/<id> or *ds/<sh>/<var> for use by RegisterShaderText */
		if (name && (!strncmp(name, "*oetex/", 7) || !strncmp(name, "*ds/", 4))) {
			DXRT_UploadShaderImageEx(name, rgba, width, height, flags);
			return;
		}
		if (name && rgba && width > 0 && height > 0) DXRT_UpdateRawImage(name, rgba, width, height, qfalse);
	};
	re.RegisterShaderText = [](const char* name, const char* text) -> qhandle_t {
		return DXRT_RegisterShaderText(name, text);
	};
	re.LoadImageRGBA = [](const char* name, byte** pic, int* width, int* height) {
		if (pic) *pic = NULL;
		if (width) *width = 0;
		if (height) *height = 0;
		if (!name) return;
		byte* pixels = DXRT_LoadImageFile(name, width, height);
		if (pic) *pic = pixels;
	};
	re.RegisterFont = [](const char* fontName, int pointSize, fontInfo_t* font) {
		DXRT_RegisterFont(fontName, pointSize, font);
	};
	re.RemapShader = [](const char*, const char*, const char*) {};
	re.GetEntityToken = [](char* token, int size) -> qboolean {
		return DXRT_IdTech4EntityToken(token, size) ? qtrue : qfalse;
	};
	re.inPVS = [](const vec3_t a, const vec3_t b) -> qboolean {
		if (g_engineAPI.inPVS) return g_engineAPI.inPVS(a, b);
		return qtrue;
	};
	re.BeginFrame = [](stereoFrame_t) {
		/* The client starts drawing 2D (the phone screen, menus, console) right
		 * after BeginFrame, before RenderScene is ever called.  The UI pipeline
		 * and vertex pool must exist by then, so set the renderer up here. */
		if (s_dxrtInited) {
			DXRT_EnsureRaytracingInit();
		}
		g_clHwOnlyFrame = false;
		s_sceneRendered = false;
	};
	re.EndFrame = [](int*, int*) {
		if (!s_dxrtInited) return;
		DXRT_EnsureRaytracingInit();
		if (!s_raytracingInit) return;
		if (!s_sceneRendered) {
			/* UI-only frame: menus, the phone screen, the console.  No rays. */
			GL_BeginUIFrame();
		}
		GL_EndRendering();
		s_sceneRendered = false;
	};
	re.SetClipRegion = [](const float*) {};
	re.TakeVideoFrame = [](int, int, byte*, byte*, qboolean) {};
	re.MarkFragments = [](int, const vec3_t*, const vec3_t, int, vec3_t, int, markFragment_t*) -> int { return 0; };
	re.LerpTag = [](orientation_t* out, qhandle_t handle, int start, int end, float frac, const char* name) -> int {
		if (!out || !name || handle <= 0 || handle >= tr.numModels) return 0;
		const model_t* model = tr.models[handle];
		const md3Header_t* md3 = model && model->type == MOD_MESH ? model->md3[0] : nullptr;
		if (!md3 || md3->numFrames <= 0 || md3->numTags <= 0 || md3->ofsTags < 0 ||
		    md3->ofsTags > model->dataSize || size_t(md3->numFrames) * md3->numTags >
		    size_t(model->dataSize - md3->ofsTags) / sizeof(md3Tag_t)) return 0;
		const auto* tags = reinterpret_cast<const md3Tag_t*>(reinterpret_cast<const byte*>(md3) + md3->ofsTags);
		start = (std::clamp)(start, 0, md3->numFrames-1);
		end = (std::clamp)(end, 0, md3->numFrames-1);
		for (int i=0; i<md3->numTags; ++i) {
			const auto& a = tags[start*md3->numTags+i];
			const auto& b = tags[end*md3->numTags+i];
			if (strncmp(a.name, name, sizeof(a.name)) || strncmp(b.name, name, sizeof(b.name))) continue;
			for (int j=0; j<3; ++j) {
				out->origin[j] = a.origin[j] + frac*(b.origin[j]-a.origin[j]);
				for (int k=0; k<3; ++k)
					out->axis[j][k] = a.axis[j][k] + frac*(b.axis[j][k]-a.axis[j][k]);
				VectorNormalize(out->axis[j]);
			}
			return 1;
		}
		return 0;
	};
	re.ModelBounds = [](qhandle_t handle, vec3_t mins, vec3_t maxs) {
		VectorClear(mins);
		VectorClear(maxs);
		if (handle <= 0 || handle >= tr.numModels) return;
		const auto* model = tr.models[handle];
		if (!model || !model->md3[0] || model->dataSize < sizeof(md3Header_t) + sizeof(md3Frame_t)) return;
		const auto* header = model->md3[0];
		if (header->numFrames <= 0 || header->ofsFrames < sizeof(*header) ||
		    size_t(header->ofsFrames) > size_t(model->dataSize) - sizeof(md3Frame_t)) return;
		const auto* frame = reinterpret_cast<const md3Frame_t*>(
			reinterpret_cast<const byte*>(header) + header->ofsFrames);
		VectorCopy(frame->bounds[0], mins);
		VectorCopy(frame->bounds[1], maxs);
	};
	ri.Printf(PRINT_ALL, "DXRT: GetRefAPI complete\n");
	return &re;
}
