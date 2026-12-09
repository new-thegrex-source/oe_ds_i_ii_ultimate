#include "d3d12_local.h"

#ifdef OE_HAS_HBAO_SDK
#include <GFSDK_SSAO.h>
#endif
#ifdef OE_HAS_NGX_SDK
#include <nvsdk_ngx_helpers.h>
#endif

namespace {
constexpr auto nvidiaShaderRead = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
tr_texture *sceneDepthTexture, *motionTexture, *aoTexture, *dlssTexture, *temporalHistoryTexture, *hudlessTexture;
struct NvidiaFrame {
    UINT width, height;
    UINT x, y, viewWidth, viewHeight;
    float jitterX, jitterY;
    bool rayScene, dlss, temporal, upscaled, useAo, ao;
    bool Scaled() const { return dlss || temporal; }
};
NvidiaFrame nvidiaFrame{};
DirectX::XMMATRIX previousNvidiaViewProjection;
bool nvidiaHistory = false;
unsigned nvidiaSampleIndex = 0;
int previousReconstruction = 0;
#ifdef OE_HAS_HBAO_SDK
HMODULE aoModule;
GFSDK_SSAO_Context_D3D12* aoContext;
ComPtr<ID3D12DescriptorHeap> aoSrvHeap, aoRtvHeap;
bool aoAttempted, aoReady, aoTargetSampled;
#endif
#ifdef OE_HAS_NGX_SDK
NVSDK_NGX_Parameter* ngxParams;
NVSDK_NGX_Handle* dlssFeature;
bool ngxAttempted, ngxInitialized, ngxAvailable, ngxFailed, ngxLogged;
UINT dlssWidth, dlssHeight;
int dlssQuality = -1;
const char* const dlssQualityNames[] = { "Quality", "Balanced", "Performance" };
#endif

void NvidiaBarrier(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    const auto transition = CD3DX12_RESOURCE_BARRIER::Transition(resource, before, after);
    m_commandList->ResourceBarrier(1, &transition);
}

void InitNvidiaTextures(UINT width, UINT height)
{
    const auto storage = tr_texture_usage_sampled_image | tr_texture_usage_storage_image;
    tr_create_texture_2d(renderer, width, height, tr_sample_count_1, tr_format_r32_float,
        1, nullptr, false, storage, &sceneDepthTexture);
    tr_create_texture_2d(renderer, width, height, tr_sample_count_1, tr_format_r16g16_float,
        1, nullptr, false, storage, &motionTexture);
    tr_create_texture_2d(renderer, width, height, tr_sample_count_1, tr_format_r8g8b8a8_unorm,
        1, nullptr, false, tr_texture_usage_sampled_image | tr_texture_usage_color_attachment, &aoTexture);
    tr_create_texture_2d(renderer, width, height, tr_sample_count_1, tr_format_r8g8b8a8_unorm,
        1, nullptr, false, storage, &dlssTexture);
    tr_create_texture_2d(renderer, width, height, tr_sample_count_1, tr_format_r8g8b8a8_unorm,
        1, nullptr, false, tr_texture_usage_sampled_image, &temporalHistoryTexture);
    tr_create_texture_2d(renderer, width, height, tr_sample_count_1, tr_format_r8g8b8a8_unorm,
        1, nullptr, false, storage, &hudlessTexture);
}

void ResetNvidiaHistory()
{
    nvidiaHistory = false;
    nvidiaSampleIndex = 0;
}

void ShutdownNvidiaPasses()
{
#ifdef OE_HAS_NGX_SDK
    if (dlssFeature) NVSDK_NGX_D3D12_ReleaseFeature(dlssFeature);
    if (ngxParams) NVSDK_NGX_D3D12_DestroyParameters(ngxParams);
    if (ngxInitialized) NVSDK_NGX_D3D12_Shutdown1(m_device.Get());
    dlssFeature = nullptr;
    ngxParams = nullptr;
    ngxAttempted = ngxInitialized = ngxAvailable = ngxFailed = ngxLogged = false;
    dlssQuality = -1;
#endif
#ifdef OE_HAS_HBAO_SDK
    if (aoContext) aoContext->Release();
    aoContext = nullptr;
    aoSrvHeap.Reset();
    aoRtvHeap.Reset();
    if (aoModule) FreeLibrary(aoModule);
    aoModule = nullptr;
    aoAttempted = aoReady = aoTargetSampled = false;
#endif
    if (renderer) {
        for (auto* texture : { sceneDepthTexture, motionTexture, aoTexture, dlssTexture, temporalHistoryTexture, hudlessTexture })
            if (texture) tr_destroy_texture(renderer, texture);
    }
    sceneDepthTexture = motionTexture = aoTexture = dlssTexture = temporalHistoryTexture = hudlessTexture = nullptr;
    nvidiaFrame = {};
    previousReconstruction = 0;
    ResetNvidiaHistory();
}

#ifdef OE_HAS_HBAO_SDK
bool InitHbao()
{
    aoModule = LoadLibraryExW(L"GFSDK_SSAO_D3D12.win64.dll", nullptr,
        LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!aoModule) return false;
    const auto createContext = reinterpret_cast<decltype(&GFSDK_SSAO_CreateContext_D3D12)>(
        GetProcAddress(aoModule, "GFSDK_SSAO_CreateContext_D3D12"));
    if (!createContext) return false;
    D3D12_DESCRIPTOR_HEAP_DESC desc = {};
    desc.NumDescriptors = GFSDK_SSAO_NUM_DESCRIPTORS_CBV_SRV_UAV_HEAP_D3D12 + 1;
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&aoSrvHeap)))) return false;
    desc.NumDescriptors = GFSDK_SSAO_NUM_DESCRIPTORS_RTV_HEAP_D3D12 + 1;
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(m_device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&aoRtvHeap)))) return false;

    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    m_device->CreateShaderResourceView(sceneDepthTexture->dx_resource, &srv, aoSrvHeap->GetCPUDescriptorHandleForHeapStart());
    m_device->CreateRenderTargetView(aoTexture->dx_resource, nullptr, aoRtvHeap->GetCPUDescriptorHandleForHeapStart());
    GFSDK_SSAO_DescriptorHeaps_D3D12 heaps;
    heaps.CBV_SRV_UAV.pDescHeap = aoSrvHeap.Get();
    heaps.CBV_SRV_UAV.BaseIndex = 1;
    heaps.RTV.pDescHeap = aoRtvHeap.Get();
    heaps.RTV.BaseIndex = 1;
    return createContext(m_device.Get(), 1, heaps, &aoContext, nullptr, GFSDK_SSAO_Version()) == GFSDK_SSAO_OK;
}

void RunHbao(float fovX, float fovY)
{
    if (!aoAttempted) {
        aoAttempted = true;
        aoReady = InitHbao();
        if (!aoReady) ri.Printf(PRINT_WARNING, "DXRT: NVIDIA HBAO+ unavailable\n");
    }
    if (!aoReady) return;
    GFSDK_SSAO_InputData_D3D12 input;
    auto& depth = input.DepthData;
    depth.FullResDepthTextureSRV.pResource = sceneDepthTexture->dx_resource;
    depth.FullResDepthTextureSRV.GpuHandle = aoSrvHeap->GetGPUDescriptorHandleForHeapStart().ptr;
    depth.MetersToViewSpaceUnits = 32.0f;
    depth.Viewport.Enable = true;
    depth.Viewport.TopLeftX = nvidiaFrame.x;
    depth.Viewport.TopLeftY = nvidiaFrame.y;
    depth.Viewport.Width = nvidiaFrame.viewWidth;
    depth.Viewport.Height = nvidiaFrame.viewHeight;
    const float yRadians = DirectX::XMConvertToRadians(fovY);
    const float aspect = tanf(DirectX::XMConvertToRadians(fovX) * 0.5f) / tanf(yRadians * 0.5f);
    const auto projection = DirectX::XMMatrixPerspectiveFovLH(yRadians, aspect, 0.1f, 1000.0f);
    memcpy(&depth.ProjectionMatrix.Data, &projection, sizeof(projection));

    GFSDK_SSAO_Parameters settings;
    settings.Radius = 0.85f;
    settings.Bias = 0.18f;
    settings.PowerExponent = 1.5f;
    settings.Blur.Enable = true;
    settings.Blur.Radius = GFSDK_SSAO_BLUR_RADIUS_4;
    GFSDK_SSAO_RenderTargetView_D3D12 target;
    target.pResource = aoTexture->dx_resource;
    target.CpuHandle = aoRtvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
    GFSDK_SSAO_Output_D3D12 output;
    output.pRenderTargetView = &target;
    if (aoTargetSampled)
        NvidiaBarrier(target.pResource, nvidiaShaderRead, D3D12_RESOURCE_STATE_RENDER_TARGET);
    const auto result = aoContext->RenderAO(m_commandQueue.Get(), m_commandList.Get(), input, settings, output);
    NvidiaBarrier(target.pResource, D3D12_RESOURCE_STATE_RENDER_TARGET, nvidiaShaderRead);
    if (!aoTargetSampled && result == GFSDK_SSAO_OK)
        ri.Printf(PRINT_ALL, "DXRT: NVIDIA HBAO+ pass active\n");
    aoTargetSampled = true;
    nvidiaFrame.ao = result == GFSDK_SSAO_OK;
    if (!nvidiaFrame.ao) {
        aoReady = false;
        ri.Printf(PRINT_WARNING, "DXRT: NVIDIA HBAO+ failed (%d)\n", int(result));
    }
}
#endif

float Halton(unsigned sample, unsigned base)
{
    float value = 0, factor = 1;
    for (; sample; sample /= base) {
        factor /= base;
        value += factor * (sample % base);
    }
    return value;
}

#ifdef OE_HAS_NGX_SDK
bool InitNgx()
{
    wchar_t ngxPath[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, ngxPath, MAX_PATH)) return false;
    wchar_t* name = wcsrchr(ngxPath, L'\\');
    if (!name) return false;
    *name = 0;
    const wchar_t* paths[] = { ngxPath };
    NVSDK_NGX_FeatureCommonInfo common = {};
    common.PathListInfo.Path = paths;
    common.PathListInfo.Length = 1;
    auto result = NVSDK_NGX_D3D12_Init_with_ProjectID("35d44f65-3288-4e02-b8ac-68485f09e573",
        NVSDK_NGX_ENGINE_TYPE_CUSTOM, "OrcsAndElves", ngxPath, m_device.Get(), &common);
    if (NVSDK_NGX_FAILED(result)) {
        ri.Printf(PRINT_WARNING, "DXRT: NGX initialization failed (0x%x)\n", unsigned(result));
        return false;
    }
    ngxInitialized = true;
    result = NVSDK_NGX_D3D12_GetCapabilityParameters(&ngxParams);
    int available = 0;
    if (NVSDK_NGX_FAILED(result) ||
        NVSDK_NGX_FAILED(ngxParams->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &available)) || !available)
        return false;
    return true;
}

bool CreateDlss(UINT width, UINT height, int preset)
{
    if (dlssFeature)
        NVSDK_NGX_D3D12_ReleaseFeature(dlssFeature);
    dlssFeature = nullptr;
    ngxLogged = false;
    const NVSDK_NGX_PerfQuality_Value qualities[] = {
        NVSDK_NGX_PerfQuality_Value_MaxQuality,
        NVSDK_NGX_PerfQuality_Value_Balanced,
        NVSDK_NGX_PerfQuality_Value_MaxPerf
    };
    const auto quality = qualities[preset];
    UINT maxWidth, maxHeight, minWidth, minHeight;
    float sharpness;
    auto result = NGX_DLSS_GET_OPTIMAL_SETTINGS(ngxParams, width, height, quality,
        &dlssWidth, &dlssHeight, &maxWidth, &maxHeight, &minWidth, &minHeight, &sharpness);
    if (NVSDK_NGX_FAILED(result) || !dlssWidth || !dlssHeight || dlssWidth > width || dlssHeight > height)
        return false;

    NVSDK_NGX_DLSS_Create_Params create = {};
    create.Feature = { dlssWidth, dlssHeight, width, height, quality };
    create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
    result = NGX_D3D12_CREATE_DLSS_EXT(m_commandList.Get(), 1, 1, &dlssFeature, ngxParams, &create);
    if (NVSDK_NGX_FAILED(result)) {
        ri.Printf(PRINT_WARNING, "DXRT: DLSS feature creation failed (0x%x)\n", unsigned(result));
        return false;
    }
    return true;
}

void RunDlss(ID3D12Resource* color)
{
    auto* output = dlssTexture->dx_resource;
    NvidiaBarrier(output, nvidiaShaderRead, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    NVSDK_NGX_D3D12_DLSS_Eval_Params eval = {};
    eval.Feature.pInColor = color;
    eval.Feature.pInOutput = output;
    eval.pInDepth = sceneDepthTexture->dx_resource;
    eval.pInMotionVectors = motionTexture->dx_resource;
    eval.InJitterOffsetX = -nvidiaFrame.jitterX;
    eval.InJitterOffsetY = -nvidiaFrame.jitterY;
    eval.InReset = !nvidiaHistory;
    eval.InRenderSubrectDimensions = { nvidiaFrame.width, nvidiaFrame.height };
    const auto result = NGX_D3D12_EVALUATE_DLSS_EXT(m_commandList.Get(), dlssFeature, ngxParams, &eval);
    NvidiaBarrier(output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nvidiaShaderRead);
    nvidiaFrame.upscaled = !NVSDK_NGX_FAILED(result);
    if (!nvidiaFrame.upscaled) {
        ngxFailed = true;
        ri.Printf(PRINT_WARNING, "DXRT: DLSS evaluation failed (0x%x), restoring native resolution\n", unsigned(result));
    } else if (!ngxLogged) {
        ngxLogged = true;
        ri.Printf(PRINT_ALL, "DXRT: NVIDIA DLSS %s %ux%u -> %dx%d active\n",
            dlssQualityNames[dlssQuality], nvidiaFrame.width, nvidiaFrame.height, glConfig.vidWidth, glConfig.vidHeight);
    }
}
#endif

void PrepareNvidiaFrame(bool id4, int x, int y, int viewWidth, int viewHeight)
{
    const UINT outputWidth = glConfig.vidWidth, outputHeight = glConfig.vidHeight;
    nvidiaFrame = {};
    nvidiaFrame.rayScene = true;
    nvidiaFrame.width = outputWidth;
    nvidiaFrame.height = outputHeight;
#ifdef OE_HAS_HBAO_SDK
    nvidiaFrame.useAo = (!aoAttempted || aoReady) &&
        ri.Cvar_Get("r_useHBAOplus", "0", CVAR_ARCHIVE)->integer != 0;
#endif
#ifdef OE_HAS_NGX_SDK
    if (id4 && ri.Cvar_Get("r_useDLSS", "0", CVAR_ARCHIVE)->integer) {
        if (!ngxAttempted) {
            ngxAttempted = true;
            ngxAvailable = InitNgx();
            if (!ngxAvailable) {
                ngxFailed = true;
                ri.Printf(PRINT_WARNING, "DXRT: NVIDIA DLSS unavailable, using native resolution\n");
            }
        }
        const int quality = std::clamp(ri.Cvar_Get("r_dlssQuality", "0", CVAR_ARCHIVE)->integer, 0, 2);
        if (ngxAvailable && dlssQuality != quality) {
            dlssQuality = quality;
            ngxFailed = !CreateDlss(outputWidth, outputHeight, quality);
            ResetNvidiaHistory();
        }
        if (!ngxFailed) {
            nvidiaFrame.dlss = true;
            nvidiaFrame.width = dlssWidth;
            nvidiaFrame.height = dlssHeight;
        }
    }
#endif
    if (id4 && !nvidiaFrame.dlss && ri.Cvar_Get("r_useTAA", "0", CVAR_ARCHIVE)->integer) {
        nvidiaFrame.temporal = true;
        nvidiaFrame.width = (outputWidth * 2 + 2) / 3;
        nvidiaFrame.height = (outputHeight * 2 + 2) / 3;
    }
    const int reconstruction = nvidiaFrame.dlss ? 1 : nvidiaFrame.temporal ? 2 : 0;
    if (!reconstruction || reconstruction != previousReconstruction)
        ResetNvidiaHistory();
    previousReconstruction = reconstruction;
    if (nvidiaFrame.Scaled()) {
        const unsigned sample = nvidiaSampleIndex++ % 16 + 1;
        nvidiaFrame.jitterX = Halton(sample, 2) - 0.5f;
        nvidiaFrame.jitterY = Halton(sample, 3) - 0.5f;
    }
    if (id4) {
        nvidiaFrame.x = std::clamp(x, 0, int(outputWidth) - 1) * nvidiaFrame.width / outputWidth;
        nvidiaFrame.y = std::clamp(y, 0, int(outputHeight) - 1) * nvidiaFrame.height / outputHeight;
        const UINT right = std::clamp(x + viewWidth, 1, int(outputWidth)) * nvidiaFrame.width / outputWidth;
        const UINT bottom = std::clamp(y + viewHeight, 1, int(outputHeight)) * nvidiaFrame.height / outputHeight;
        nvidiaFrame.viewWidth = (std::max)(right, nvidiaFrame.x + 1) - nvidiaFrame.x;
        nvidiaFrame.viewHeight = (std::max)(bottom, nvidiaFrame.y + 1) - nvidiaFrame.y;
    } else {
        nvidiaFrame.viewWidth = outputWidth;
        nvidiaFrame.viewHeight = outputHeight;
    }
}
}
