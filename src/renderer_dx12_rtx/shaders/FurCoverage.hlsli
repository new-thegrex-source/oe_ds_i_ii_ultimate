// The four channels contain progressively wider averages of strand coverage.
// Estimate the ray's texel footprint from the projected triangle. This keeps
// subpixel hairs soft when the internal render resolution or view angle changes.
float FurCoverage(STriVertex a, STriVertex b, STriVertex c, float2 uv)
{
    const float4 tile = a.binormal;
    if (tile.z <= 0 || tile.w <= 0)
        return MegaTexture.Load(int3(a.vtinfo.xy + frac(uv)*a.vtinfo.zw, 0)).a;
    float3 edge1 = mul((float3x3)ObjectToWorld3x4(), b.vertex-a.vertex);
    float3 edge2 = mul((float3x3)ObjectToWorld3x4(), c.vertex-a.vertex);
    float2 st1 = (b.st.xy-a.st.xy)*tile.zw, st2 = (c.st.xy-a.st.xy)*tile.zw;
    float texelArea = abs(st1.x*st2.y-st1.y*st2.x);
    float worldArea = abs(dot(cross(edge1,edge2), normalize(WorldRayDirection())));
    float pixelWidth = 1.4*RayTCurrent()*length(WorldRayDirection()) / DispatchRaysDimensions().y;
    float lod = clamp(log2(max(1.0, pixelWidth*sqrt(texelArea/max(worldArea,1e-8))))-.45, 0.0, 3.0);
    float2 texel = clamp(frac(uv)*tile.zw-.5, 0.0, tile.zw-1.001);
    int2 base = int2(tile.xy) + int2(texel);
    float2 f = frac(texel);
    float4 levels = lerp(lerp(MegaTexture.Load(int3(base,0)), MegaTexture.Load(int3(base+int2(1,0),0)), f.x),
                         lerp(MegaTexture.Load(int3(base+int2(0,1),0)), MegaTexture.Load(int3(base+1,0)), f.x), f.y);
    uint lo = (uint)lod;
    return lerp(levels[lo], levels[min(lo+1,3u)], frac(lod));
}
