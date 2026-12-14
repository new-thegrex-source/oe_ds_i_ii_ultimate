// Test the closest intersection, including alpha-tested geometry. A ray which
// escapes through a gap in the level has no source of irradiance.
float Id4SkyVisibility(float3 origin, float4 source, int quality)
{
    const uint samples = source.w > 0 ? (uint)clamp(quality, 1, 4) : 1;
    const float3 axis = source.xyz;
    const float3 up = abs(axis.z) < 0.9 ? float3(0,0,1) : float3(0,1,0);
    const float3 u = normalize(cross(axis, up)) * source.w * 0.707107;
    const float3 v = cross(axis, u);
    float visible = 0;
    RayDesc ray;
    ray.Origin = origin;
    ray.TMin = 0.005;
    ray.TMax = 100000;
    for (uint i = 0; i < samples; ++i) {
        ray.Direction = axis;
        if (samples > 1) {
            float s, c;
            sincos(0.39 + 6.2831853 * i / samples, s, c);
            ray.Direction = normalize(axis + c * u + s * v);
        }
        SkyVisibilityHit hit = (SkyVisibilityHit)0;
        TraceRay(SceneBVH, RAY_FLAG_NONE, 0x80, 3, 0, 3, ray, hit);
        if (hit.visible) ++visible;
    }
    return visible / samples;
}
