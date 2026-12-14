// Quake III skyParms face orientation. The atlas contains rt, lf, bk / ft, up, dn.
// The half-texel inset keeps bilinear filtering on its selected face.
float2 SkyCubeUV(float3 direction, float2 atlasSize)
{
    const float3 a = abs(direction);
    uint face;
    float2 st;
    if (a.x >= a.y && a.x >= a.z) {
        face = direction.x >= 0 ? 0 : 1;
        st = float2(face == 0 ? -direction.y : direction.y, -direction.z) / a.x;
    } else if (a.y >= a.z) {
        face = direction.y >= 0 ? 2 : 3;
        st = float2(face == 2 ? direction.x : -direction.x, -direction.z) / a.y;
    } else {
        face = direction.z >= 0 ? 4 : 5;
        st = float2(-direction.y, face == 4 ? direction.x : -direction.x) / a.z;
    }
    const float2 layout = float2(3, 2);
    const float2 inset = 0.5 * layout / atlasSize;
    const float2 localUV = clamp(0.5 + 0.5 * st, inset, 1.0 - inset);
    return (float2(face % 3, face / 3) + localUV) / layout;
}
