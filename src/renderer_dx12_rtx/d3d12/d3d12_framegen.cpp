#ifdef OE_HAS_STREAMLINE_SDK
#include <sl_dlss_g.h>
#include <sl_pcl.h>
#include <sl_reflex.h>
#include <sl_security.h>

namespace {
struct FrameGeneration {
    HMODULE module = nullptr;
    ComPtr<ID3D12Device5> deviceProxy;
    PFun_slShutdown* shutdown = nullptr;
    PFun_slGetNewFrameToken* newToken = nullptr;
    PFun_slSetConstants* setConstants = nullptr;
    PFun_slSetTagForFrame* tag = nullptr;
    PFun_slDLSSGSetOptions* setOptions = nullptr;
    PFun_slDLSSGGetState* getState = nullptr;
    PFun_slReflexSleep* sleep = nullptr;
    PFun_slReflexSetOptions* reflexOptions = nullptr;
    PFun_slPCLSetMarker* marker = nullptr;
    sl::FrameToken* token = nullptr;
    sl::Constants constants{};
    bool initialized = false;
    bool enabled = false;
    bool supported = false;
    bool failed = false;
    HWND window = nullptr;
    Uint32 sceneStart = 0, lastScene = 0;
    bool warmingUp = false;
    UINT minDimension = 0;
    UINT width = 0, height = 0;
    int lastTime = 0;
    UINT presented = 0, rendered = 0;
    bool generated = false;
};
FrameGeneration fg;
const sl::ViewportHandle frameGenViewport(0);

template<typename Function>
Function* SlExport(const char* name)
{
    return reinterpret_cast<Function*>(GetProcAddress(fg.module, name));
}

template<typename Function>
Function* SlFeature(PFun_slGetFeatureFunction* get, sl::Feature feature, const char* name)
{
    void* function = nullptr;
    return get(feature, name, function) == sl::Result::eOk
        ? reinterpret_cast<Function*>(function) : nullptr;
}

void ClearFrameGenerationStats()
{
    fg.lastTime = 0;
    fg.presented = fg.rendered = 0;
    fg.generated = false;
    ri.Cvar_Set("r_dlssGeneratedFPS", "0");
}

void StopFrameGeneration()
{
    if (fg.initialized)
        fg.shutdown();
    fg.initialized = fg.supported = fg.enabled = false;
    ClearFrameGenerationStats();
    ri.Cvar_Set("r_dlssFrameGenSupported", "0");
}

void ReleaseFrameGeneration()
{
    fg.deviceProxy.Reset();
    if (fg.module)
        FreeLibrary(fg.module);
    fg = {};
}

bool FrameGenerationDirectory(IDXGIAdapter1* adapter, wchar_t (&directory)[MAX_PATH])
{
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc)) || desc.VendorId != 0x10de)
        return false;
    const DWORD length = GetModuleFileNameW(nullptr, directory, MAX_PATH);
    if (!length || length >= MAX_PATH)
        return false;
    wchar_t* name = wcsrchr(directory, L'\\');
    if (!name)
        return false;
    *name = 0;
    const std::wstring path = std::wstring(directory) + L"\\sl.interposer.dll";
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool CanTryFrameGeneration(IDXGIAdapter1* adapter)
{
    wchar_t directory[MAX_PATH] = {};
    return FrameGenerationDirectory(adapter, directory);
}

bool InitFrameGeneration(IDXGIAdapter1* adapter, ComPtr<IDXGIFactory4>& factory)
{
    wchar_t directory[MAX_PATH] = {};
    if (!FrameGenerationDirectory(adapter, directory))
        return false;
    DXGI_ADAPTER_DESC1 desc{};
    if (FAILED(adapter->GetDesc1(&desc)))
        return false;
    const std::wstring path = std::wstring(directory) + L"\\sl.interposer.dll";
    if (!sl::security::verifyEmbeddedSignature(path.c_str()))
        return false;
    fg.module = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!fg.module)
        return false;

    auto init = SlExport<PFun_slInit>("slInit");
    fg.shutdown = SlExport<PFun_slShutdown>("slShutdown");
    auto supported = SlExport<PFun_slIsFeatureSupported>("slIsFeatureSupported");
    auto setDevice = SlExport<PFun_slSetD3DDevice>("slSetD3DDevice");
    auto upgrade = SlExport<PFun_slUpgradeInterface>("slUpgradeInterface");
    auto getFunction = SlExport<PFun_slGetFeatureFunction>("slGetFeatureFunction");
    fg.newToken = SlExport<PFun_slGetNewFrameToken>("slGetNewFrameToken");
    fg.setConstants = SlExport<PFun_slSetConstants>("slSetConstants");
    fg.tag = SlExport<PFun_slSetTagForFrame>("slSetTagForFrame");
    if (!init || !fg.shutdown || !supported || !setDevice || !upgrade || !getFunction ||
        !fg.newToken || !fg.setConstants || !fg.tag)
        return false;

    const sl::Feature features[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };
    const wchar_t* paths[] = { directory };
    sl::Preferences preferences{};
    preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking |
        sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    preferences.featuresToLoad = features;
    preferences.numFeaturesToLoad = _countof(features);
    preferences.pathsToPlugins = paths;
    preferences.numPathsToPlugins = _countof(paths);
    preferences.engine = sl::EngineType::eCustom;
    preferences.engineVersion = "OrcsAndElves";
    preferences.projectId = "35d44f65-3288-4e02-b8ac-68485f09e573";
    if (ri.Cvar_Get("r_dxrtProfile", "0", 0)->integer)
        preferences.pathToLogsAndData = directory;
    const auto initResult = init(preferences, sl::kSDKVersion);
    if (initResult != sl::Result::eOk) {
        ri.Printf(PRINT_WARNING, "DXRT: Streamline initialization failed (%d)\n", int(initResult));
        return false;
    }
    fg.initialized = true;
    sl::AdapterInfo adapterInfo{};
    adapterInfo.deviceLUID = reinterpret_cast<uint8_t*>(&desc.AdapterLuid);
    adapterInfo.deviceLUIDSizeInBytes = sizeof(desc.AdapterLuid);
    for (const auto feature : features) {
        const auto result = supported(feature, adapterInfo);
        if (result != sl::Result::eOk) {
            ri.Printf(PRINT_WARNING, "DXRT: Streamline feature %u unavailable (%d)\n", feature, int(result));
            return false;
        }
    }
    if (setDevice(m_device.Get()) != sl::Result::eOk)
        return false;
    fg.setOptions = SlFeature<PFun_slDLSSGSetOptions>(getFunction, sl::kFeatureDLSS_G, "slDLSSGSetOptions");
    fg.getState = SlFeature<PFun_slDLSSGGetState>(getFunction, sl::kFeatureDLSS_G, "slDLSSGGetState");
    fg.reflexOptions = SlFeature<PFun_slReflexSetOptions>(getFunction, sl::kFeatureReflex, "slReflexSetOptions");
    fg.sleep = SlFeature<PFun_slReflexSleep>(getFunction, sl::kFeatureReflex, "slReflexSleep");
    fg.marker = SlFeature<PFun_slPCLSetMarker>(getFunction, sl::kFeaturePCL, "slPCLSetMarker");
    if (!fg.setOptions || !fg.getState || !fg.reflexOptions || !fg.sleep || !fg.marker)
        return false;
    sl::DLSSGState state{};
    if (fg.getState(frameGenViewport, state, nullptr) != sl::Result::eOk || !state.numFramesToGenerateMax)
        return false;
    fg.minDimension = state.minWidthOrHeight;
    if (UINT(glConfig.vidWidth) < fg.minDimension || UINT(glConfig.vidHeight) < fg.minDimension) {
        ri.Printf(PRINT_WARNING, "DXRT: DLSS Frame Generation needs at least %u pixels per axis\n", fg.minDimension);
        return false;
    }
    void* device = m_device.Get();
    if (upgrade(&device) != sl::Result::eOk || device == m_device.Get())
        return false;
    fg.deviceProxy.Attach(static_cast<ID3D12Device5*>(device));
    void* proxyFactory = factory.Get();
    if (upgrade(&proxyFactory) != sl::Result::eOk || proxyFactory == factory.Get())
        return false;
    factory.Attach(static_cast<IDXGIFactory4*>(proxyFactory));
    fg.supported = true;
    ri.Cvar_Set("r_dlssFrameGenSupported", "1");
    ri.Printf(PRINT_ALL, "DXRT: NVIDIA DLSS Frame Generation available\n");
    return true;
}

void StartFrameGeneration(IDXGIAdapter1* adapter, ComPtr<IDXGIFactory4>& factory, HWND window)
{
    fg.window = window;
    if (!InitFrameGeneration(adapter, factory)) {
        StopFrameGeneration();
        ReleaseFrameGeneration();
    }
}

ID3D12Device5* FrameGenerationQueueDevice()
{
    return fg.deviceProxy ? fg.deviceProxy.Get() : m_device.Get();
}

void SetFrameGeneration(bool enabled, UINT width = 0, UINT height = 0)
{
    if (!enabled)
        fg.warmingUp = false;
    if (!fg.supported || (fg.enabled == enabled && (!enabled || (fg.width == width && fg.height == height))))
        return;
    sl::ReflexOptions reflex{};
    reflex.mode = enabled ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff;
    if (fg.reflexOptions(reflex) != sl::Result::eOk && enabled) {
        fg.failed = true;
        return;
    }
    sl::DLSSGOptions options{};
    options.mode = enabled ? sl::DLSSGMode::eOn : sl::DLSSGMode::eOff;
    options.numBackBuffers = FrameCount;
    options.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
    options.enableUserInterfaceRecomposition = sl::Boolean::eTrue;
    const auto result = fg.setOptions(frameGenViewport, options);
    if (result == sl::Result::eOk) {
        fg.enabled = enabled;
        fg.width = width;
        fg.height = height;
        ClearFrameGenerationStats();
    } else {
        fg.failed = true;
        ri.Printf(PRINT_WARNING, "DXRT: DLSS Frame Generation option failed (%d)\n", int(result));
    }
}

void FrameGenMark(sl::PCLMarker marker)
{
    if (fg.token)
        fg.marker(marker, *fg.token);
}

void BeginFrameGeneration()
{
    fg.token = nullptr;
    if (!fg.supported || fg.newToken(fg.token, nullptr) != sl::Result::eOk)
        return;
    if (fg.enabled)
        fg.sleep(*fg.token);
    FrameGenMark(sl::PCLMarker::eSimulationStart);
}

void SetFrameGenerationCamera(const DirectX::XMMATRIX& view, const DirectX::XMMATRIX& projection,
    const DirectX::XMMATRIX& current, const DirectX::XMMATRIX& previous, float fovX, float fovY)
{
    if (!fg.supported || !nvidiaFrame.dlss)
        return;
    auto& c = fg.constants;
    const auto inverseProjection = DirectX::XMMatrixInverse(nullptr, projection);
    const auto reprojection = DirectX::XMMatrixInverse(nullptr, current) * previous;
    const auto inverseReprojection = DirectX::XMMatrixInverse(nullptr, reprojection);
    const auto inverseView = DirectX::XMMatrixInverse(nullptr, view);
    const auto viewPosition = tr.dxr_refdef.vieworg;
    memcpy(&c.cameraViewToClip, &projection, sizeof(projection));
    memcpy(&c.clipToCameraView, &inverseProjection, sizeof(inverseProjection));
    memcpy(&c.clipToPrevClip, &reprojection, sizeof(reprojection));
    memcpy(&c.prevClipToClip, &inverseReprojection, sizeof(inverseReprojection));
    c.cameraPos = { viewPosition[0], viewPosition[1], viewPosition[2] };
    const auto axis = [](DirectX::FXMVECTOR v) {
        return sl::float3(DirectX::XMVectorGetX(v), DirectX::XMVectorGetY(v), DirectX::XMVectorGetZ(v));
    };
    c.cameraRight = axis(inverseView.r[0]);
    c.cameraUp = axis(DirectX::XMVectorNegate(inverseView.r[1]));
    c.cameraFwd = axis(DirectX::XMVectorNegate(inverseView.r[2]));
    c.cameraNear = 0.1f;
    c.cameraFar = 1000.0f;
    c.cameraFOV = DirectX::XMConvertToRadians(fovY);
    c.cameraAspectRatio = tanf(DirectX::XMConvertToRadians(fovX) * 0.5f) / tanf(c.cameraFOV * 0.5f);
    c.cameraPinholeOffset = {0, 0};
    c.jitterOffset = {-nvidiaFrame.jitterX, -nvidiaFrame.jitterY};
    c.mvecScale = {1.0f / nvidiaFrame.width, 1.0f / nvidiaFrame.height};
    c.depthInverted = sl::Boolean::eFalse;
    c.cameraMotionIncluded = sl::Boolean::eTrue;
    c.motionVectors3D = sl::Boolean::eFalse;
    c.reset = nvidiaHistory ? sl::Boolean::eFalse : sl::Boolean::eTrue;
}

bool PrepareFrameGeneration()
{
    const bool wanted = fg.supported && !fg.failed && fg.token && nvidiaFrame.dlss && nvidiaFrame.upscaled &&
        ri.Cvar_Get("r_useDLSSFrameGen", "0", CVAR_ARCHIVE)->integer &&
        GetForegroundWindow() == fg.window && !IsIconic(fg.window);
    if (!wanted) {
        SetFrameGeneration(false);
        return false;
    }
    // Let focus and the real frame cadence settle after a loading screen or
    // alt-tab. Otherwise the swap chain can toggle interpolation on every flip.
    if (!fg.enabled) {
        const Uint32 now = SDL_GetTicks();
        if (!fg.warmingUp || now - fg.lastScene > 100)
            fg.sceneStart = now;
        fg.warmingUp = true;
        fg.lastScene = now;
        if (now - fg.sceneStart < 500)
            return false;
        fg.constants.reset = sl::Boolean::eTrue;
    }
    SetFrameGeneration(true, nvidiaFrame.width, nvidiaFrame.height);
    if (!fg.enabled)
        return false;
    if (fg.setConstants(fg.constants, *fg.token, frameGenViewport) == sl::Result::eOk)
        return true;
    SetFrameGeneration(false);
    return false;
}

void TagFrameGeneration(tr_texture* hudless, tr_texture* ui)
{
    const sl::Extent renderExtent = { 0, 0, nvidiaFrame.width, nvidiaFrame.height };
    const sl::Extent outputExtent = { 0, 0, UINT(glConfig.vidWidth), UINT(glConfig.vidHeight) };
    sl::Resource depth(sl::ResourceType::eTex2d, sceneDepthTexture->dx_resource, nvidiaShaderRead);
    sl::Resource motion(sl::ResourceType::eTex2d, motionTexture->dx_resource, nvidiaShaderRead);
    sl::Resource color(sl::ResourceType::eTex2d, hudless->dx_resource, nvidiaShaderRead);
    sl::Resource overlay(sl::ResourceType::eTex2d, ui->dx_resource, nvidiaShaderRead);
    const auto keep = sl::ResourceLifecycle::eValidUntilPresent;
    const sl::ResourceTag tags[] = {
        { &depth, sl::kBufferTypeDepth, keep, &renderExtent },
        { &motion, sl::kBufferTypeMotionVectors, keep, &renderExtent },
        { &color, sl::kBufferTypeHUDLessColor, keep, &outputExtent },
        { &overlay, sl::kBufferTypeUIColorAndAlpha, keep, &outputExtent },
        { nullptr, sl::kBufferTypeBackbuffer, keep, &outputExtent }
    };
    const auto result = fg.tag(*fg.token, frameGenViewport, tags, _countof(tags), m_commandList.Get());
    if (result != sl::Result::eOk) {
        ri.Printf(PRINT_WARNING, "DXRT: DLSS Frame Generation resource tagging failed (%d)\n", int(result));
        SetFrameGeneration(false);
    }
}

void SubmitFrameGeneration(ID3D12CommandList* const* lists, UINT count)
{
    FrameGenMark(sl::PCLMarker::eSimulationEnd);
    FrameGenMark(sl::PCLMarker::eRenderSubmitStart);
    m_commandQueue->ExecuteCommandLists(count, lists);
    FrameGenMark(sl::PCLMarker::eRenderSubmitEnd);
}

void PresentFrameGeneration()
{
    FrameGenMark(sl::PCLMarker::ePresentStart);
    ThrowIfFailed(m_swapChain->Present(0, 0));
    FrameGenMark(sl::PCLMarker::ePresentEnd);
    if (!fg.enabled)
        return;
    sl::DLSSGState state{};
    if (fg.getState(frameGenViewport, state, nullptr) != sl::Result::eOk)
        return;
    if (state.status != sl::DLSSGStatus::eOk) {
        ri.Printf(PRINT_WARNING, "DXRT: DLSS Frame Generation stopped (status 0x%x)\n", unsigned(state.status));
        SetFrameGeneration(false);
        fg.failed = true;
        return;
    }
    if (state.numFramesActuallyPresented > 1 && !fg.generated) {
        ri.Printf(PRINT_ALL, "DXRT: NVIDIA DLSS Frame Generation active (%u presents per rendered frame)\n",
            state.numFramesActuallyPresented);
        fg.generated = true;
    }
    const int now = SDL_GetTicks();
    if (!fg.lastTime)
        fg.lastTime = now;
    fg.presented += state.numFramesActuallyPresented;
    ++fg.rendered;
    if (now - fg.lastTime >= 500) {
        char value[16];
        const unsigned fps = fg.presented * 1000 / (now - fg.lastTime);
        snprintf(value, sizeof(value), "%u", fg.generated ? fps : 0);
        ri.Cvar_Set("r_dlssGeneratedFPS", value);
        if (ri.Cvar_Get("r_dxrtProfile", "0", 0)->integer)
            ri.Printf(PRINT_ALL, "DXRT: DLSS FG %.1f rendered FPS / %u presented FPS (%u/%u)\n",
                fg.rendered * 1000.0 / (now - fg.lastTime), fps, fg.presented, fg.rendered);
        fg.presented = fg.rendered = 0;
        fg.lastTime = now;
    }
}
}
#else
namespace {
bool CanTryFrameGeneration(IDXGIAdapter1*) { return false; }
void StartFrameGeneration(IDXGIAdapter1*, ComPtr<IDXGIFactory4>&, HWND) {}
void StopFrameGeneration() {}
void ReleaseFrameGeneration() {}
ID3D12Device5* FrameGenerationQueueDevice() { return m_device.Get(); }
void BeginFrameGeneration() {}
void SetFrameGeneration(bool) {}
void SetFrameGenerationCamera(const DirectX::XMMATRIX&, const DirectX::XMMATRIX&,
    const DirectX::XMMATRIX&, const DirectX::XMMATRIX&, float, float) {}
bool PrepareFrameGeneration() { return false; }
void TagFrameGeneration(tr_texture*, tr_texture*) {}
void SubmitFrameGeneration(ID3D12CommandList* const* lists, UINT count)
{
    m_commandQueue->ExecuteCommandLists(count, lists);
}
void PresentFrameGeneration() { ThrowIfFailed(m_swapChain->Present(0, 0)); }
}
#endif
