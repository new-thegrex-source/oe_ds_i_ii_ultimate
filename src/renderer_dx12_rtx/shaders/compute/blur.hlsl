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
};

Texture2D<float4>   uiTextureBuffer  : register( t4 );
Texture2D<float4>   aoBuffer : register(t5);
Texture2D<float4>   dlssBuffer : register(t6);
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
    float4 scene = upscaled ? dlssBuffer.Load(int3(coord, 0)) : AlbedoBufferIn.Load(int3(scenePixel, 0));
    if (fxaa && !scaled && ui.a < 0.001)
        scene.rgb = ApplyFXAA(AlbedoBufferIn, coord, scene.rgb);
    if (ao && all(scenePixel >= aoViewport.xy) && all(scenePixel < aoViewport.xy + aoViewport.zw))
        scene.rgb *= lerp(1.0, aoBuffer.Load(int3(scenePixel, 0)).r, 0.45);

    BufferOut[coord] = light * 3.5 * scene * (1.0 - ui.a) + ui;

}
