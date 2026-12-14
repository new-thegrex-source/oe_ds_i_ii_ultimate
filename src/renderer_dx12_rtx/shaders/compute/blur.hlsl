#define KERNEL_SIZE         13
#define HALF_KERNEL_SIZE    3

#define NUM_THREADS_X       1024
#define NUM_THREADS_Y       1
#define NUM_THREADS_Z       1

static const float k_sample_weights[KERNEL_SIZE] =
{
	0.002216,
	0.008764,
	0.026995,
	0.064759,
	0.120985,
	0.176033,
	0.199471,
	0.176033,
	0.120985,
	0.064759,
	0.026995,
	0.008764,
	0.002216,
};

// *INDENT-OFF*
Texture2D<float4>   BufferIn  : register( t0 );
Texture2D<float4>   AlbedoBufferIn  : register( t1 );
RWTexture2D<float4> BufferOut : register( u2 );

cbuffer UniformBlock0 : register( b3 )
{
	
    int fxaa;
    int uiOnly;
    int ao;
    int scaled;
    int upscaled;
    int inputWidth;
    int inputHeight;
    int reserved;
    int4 aoViewport;
    float sceneExposure;
};

Texture2D<float4>   uiTextureBuffer  : register( t4 );
Texture2D<float4>   aoBuffer : register(t5);
Texture2D<float4>   dlssBuffer : register(t6);
Texture2D<float> currentDepth : register(t7);
Texture2D<float2> motionVectors : register(t8);
Texture2D<float4> temporalHistory : register(t9);
RWTexture2D<float4> sceneWithoutHud : register(u10);
cbuffer TemporalSettings : register(b11)
{
    float2 temporalJitter;
    int2 temporalInputSize;
    int4 temporalViewport;
    int validHistory;
};
// *INDENT-ON*

groupshared float4  g_shared_input[NUM_THREADS_X];

//! @fn hblur_main
//!
//!
[numthreads( NUM_THREADS_X, NUM_THREADS_Y, NUM_THREADS_Z )]
void hblur_main( uint3 gid : SV_GroupID, uint gindex : SV_GroupIndex, uint3 dispatchThreadId : SV_DispatchThreadID )
{
    uint width, height;
    BufferIn.GetDimensions(width, height);
    const int2 coord = int2(gid.x * NUM_THREADS_X + gindex, gid.y);
    g_shared_input[gindex] = BufferIn.Load(int3(min(coord.x, int(width)-1), coord.y, 0));
    GroupMemoryBarrierWithGroupSync();
    if (coord.x >= int(width)) return;

    float4 value = 0;
    for (int offset = -HALF_KERNEL_SIZE; offset < HALF_KERNEL_SIZE; ++offset) {
        const int local = int(gindex) + offset;
        value += (local >= 0 && local < NUM_THREADS_X)
            ? g_shared_input[local]
            : BufferIn.Load(int3(clamp(coord.x+offset,0,int(width)-1), coord.y, 0));
    }
    BufferOut[coord] = value / (HALF_KERNEL_SIZE * 2);
}

float3 ApplyFXAA(Texture2D<float4> source, int2 coord, float3 color)
{
    const float3 luma = float3(.299,.587,.114);
    float3 colors[4];
    colors[0] = source.Load(int3(coord+int2(-1,-1),0)).rgb;
    colors[1] = source.Load(int3(coord+int2(1,-1),0)).rgb;
    colors[2] = source.Load(int3(coord+int2(-1,1),0)).rgb;
    colors[3] = source.Load(int3(coord+int2(1,1),0)).rgb;
    float4 lum = float4(dot(colors[0],luma),dot(colors[1],luma),dot(colors[2],luma),dot(colors[3],luma));
    float center = dot(color,luma);
    float lo = min(center,min(min(lum.x,lum.y),min(lum.z,lum.w)));
    float hi = max(center,max(max(lum.x,lum.y),max(lum.z,lum.w)));
    if (hi-lo > max(.0312,hi*.125)) {
        float2 direction = float2(-lum.x-lum.y+lum.z+lum.w,lum.x+lum.z-lum.y-lum.w);
        int2 edge = abs(direction.x)>abs(direction.y) ? int2(1,0) : int2(0,1);
        float3 adjacent = .5*(source.Load(int3(coord-edge,0)).rgb + source.Load(int3(coord+edge,0)).rgb);
        color = lerp(color,adjacent,.40);
    }
    return color;
}

//! @fn vblur_main
//!
//!
[numthreads( NUM_THREADS_X, NUM_THREADS_Y, NUM_THREADS_Z )]
void vblur_main( uint3 gid : SV_GroupID, uint gindex : SV_GroupIndex, uint3 dispatchThreadId : SV_DispatchThreadID )
{
    uint width, height;
    BufferOut.GetDimensions(width, height);
    const int2 coord = int2(gid.x, gid.y * NUM_THREADS_X + gindex);
    g_shared_input[gindex] = (uiOnly || scaled) ? 0 : BufferIn.Load(int3(coord.x, min(coord.y,int(height)-1), 0));
    GroupMemoryBarrierWithGroupSync();
    if (uiOnly) {
        if (coord.y >= int(height)) return;
        float4 base = uiTextureBuffer.Load(int3(coord,0));
        BufferOut[coord] = float4(ApplyFXAA(uiTextureBuffer, coord, base.rgb), base.a);
        return;
    }

    if (coord.y >= int(height)) return;

    float4 light = 1.0;
    int2 scenePixel = coord;
    if (scaled)
        scenePixel = min(int2(float2(coord + 0.5) * float2(inputWidth, inputHeight) / float2(width, height)),
            int2(inputWidth - 1, inputHeight - 1));
    else {
        light = 0;
        for (int offset = -HALF_KERNEL_SIZE; offset < HALF_KERNEL_SIZE; ++offset) {
            const int local = int(gindex) + offset;
            light += (local >= 0 && local < NUM_THREADS_X)
                ? g_shared_input[local]
                : BufferIn.Load(int3(coord.x, clamp(coord.y+offset,0,int(height)-1), 0));
        }
        light /= HALF_KERNEL_SIZE * 2;
    }

    const float4 ui = uiTextureBuffer.Load(int3(coord, 0));
    const float4 surface = AlbedoBufferIn.Load(int3(scenePixel, 0));
    float4 scene = upscaled ? dlssBuffer.Load(int3(coord, 0)) : surface;
    if (fxaa && !scaled && ui.a < 0.001)
        scene.rgb = ApplyFXAA(AlbedoBufferIn, coord, scene.rgb);
    if (ao && all(scenePixel >= aoViewport.xy) && all(scenePixel < aoViewport.xy + aoViewport.zw))
        scene.rgb *= lerp(1.0, aoBuffer.Load(int3(scenePixel, 0)).r, 0.45 * surface.a);

    light = lerp(1.0, light, surface.a);
    BufferOut[coord] = light * sceneExposure * float4(scene.rgb, 1) * (1.0 - ui.a) + ui;

}

[numthreads(8, 8, 1)]
void scaled_composite_main(uint3 thread : SV_DispatchThreadID)
{
    uint width, height;
    BufferOut.GetDimensions(width, height);
    if (thread.x >= width || thread.y >= height)
        return;
    const int2 coord = thread.xy;
    const int2 scenePixel = min(int2(float2(coord + 0.5) * float2(inputWidth, inputHeight) / float2(width, height)),
        int2(inputWidth - 1, inputHeight - 1));
    const float4 surface = AlbedoBufferIn.Load(int3(scenePixel, 0));
    float3 scene = upscaled ? dlssBuffer.Load(int3(coord, 0)).rgb : surface.rgb;
    if (ao && all(scenePixel >= aoViewport.xy) && all(scenePixel < aoViewport.xy + aoViewport.zw))
        scene *= lerp(1.0, aoBuffer.Load(int3(scenePixel, 0)).r, 0.45 * surface.a);
    scene = saturate(scene * sceneExposure);
    if (reserved)
        sceneWithoutHud[coord] = float4(scene, 1);
    const float4 ui = uiTextureBuffer.Load(int3(coord, 0));
    BufferOut[coord] = float4(scene * (1.0 - ui.a) + ui.rgb, 1);
}

[numthreads(8, 8, 1)]
void temporal_main(uint3 thread : SV_DispatchThreadID)
{
    uint width, height;
    BufferOut.GetDimensions(width, height);
    if (thread.x >= width || thread.y >= height)
        return;

    const float2 scale = float2(temporalInputSize) / float2(width, height);
    const float2 inputPixel = (float2(thread.xy) + 0.5) * scale - 0.5;
    const int2 low = max(int2(0, 0), temporalViewport.xy);
    const int2 high = min(temporalInputSize, temporalViewport.xy + temporalViewport.zw) - 1;
    const int2 nearest = int2(inputPixel + 0.5);
    if (any(nearest < low) || any(nearest > high)) {
        BufferOut[thread.xy] = float4(0, 0, 0, 1);
        return;
    }
    const float2 samplePixel = inputPixel - temporalJitter;
    const int2 base = int2(floor(samplePixel));
    const float2 f = frac(samplePixel);
    const float3 a = AlbedoBufferIn.Load(int3(clamp(base, low, high), 0)).rgb;
    const float3 b = AlbedoBufferIn.Load(int3(clamp(base + int2(1, 0), low, high), 0)).rgb;
    const float3 c = AlbedoBufferIn.Load(int3(clamp(base + int2(0, 1), low, high), 0)).rgb;
    const float3 d = AlbedoBufferIn.Load(int3(clamp(base + 1, low, high), 0)).rgb;
    float3 color = lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);

    // Logarithmic depth leaves enough precision in the history texture's alpha channel.
    const float z = currentDepth.Load(int3(nearest, 0));
    const float depth = log2(1.0 + 0.1 / max(1.0 - z * 0.9999, 0.0001)) * 0.10;
    if (validHistory) {
        const float2 motion = motionVectors.Load(int3(nearest, 0));
        const float2 previous = float2(thread.xy) + motion / scale;
        if (all(previous >= 0) && all(previous <= float2(width - 1, height - 1))) {
            const float4 history = temporalHistory.Load(int3(int2(previous + 0.5), 0));
            const float3 lo = min(min(a, b), min(c, d));
            const float3 hi = max(max(a, b), max(c, d));
            const float weight = 0.85 * saturate(1.0 - abs(history.a - depth) * 32.0)
                * saturate(1.0 - length(motion) * 0.08);
            color = lerp(color, clamp(history.rgb, lo - 0.035, hi + 0.035), weight);
        }
    }
    BufferOut[thread.xy] = float4(color, depth);
}
