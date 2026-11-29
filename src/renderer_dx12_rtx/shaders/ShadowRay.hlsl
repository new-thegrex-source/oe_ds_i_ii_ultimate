// #DXR Extra - Another ray type

// Ray payload for the shadow rays
struct ShadowHitInfo
{
	bool isHit;
	float4 vertinfo;
	uint vertexBase;
	uint instance;
	float2 baryUV;
};

struct Attributes
{
	float2 uv;
};

[shader( "closesthit" )]
void ShadowClosestHit( inout ShadowHitInfo hit,	Attributes bary )
{
	hit.isHit = true;
	hit.vertexBase = 3 * PrimitiveIndex();
	hit.instance = InstanceID();
	hit.baryUV = bary.uv;
	hit.vertinfo.xyz = WorldRayOrigin() + RayTCurrent() * WorldRayDirection();
}

[shader( "miss" )]
void ShadowMiss( inout ShadowHitInfo hit : SV_RayPayload )
{
	hit.isHit = false;
}