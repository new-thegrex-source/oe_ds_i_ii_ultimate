#include "Common.hlsl"
#include "CameraParams.hlsli"

StructuredBuffer<STriVertex> BTriVertex : register(t0);
StructuredBuffer<SInstanceProperties> BInstanceProperties : register(t2);

[shader("closesthit")]
void SkyClosestHit(inout SkyVisibilityHit hit, Attributes attrib)
{
	const uint index = BInstanceProperties[InstanceID()].startVertex + 3 * PrimitiveIndex();
	const STriVertex endpoint = BTriVertex[index];
	hit.visible = endpoint.st.z == SkyPortalSurface && all(endpoint.vtinfo.xy == skyLightAtlasOrigin);
}

[shader("miss")]
void SkyMiss(inout SkyVisibilityHit hit) { hit.visible = false; }

[shader( "closesthit" )]
void ShadowClosestHit( inout ShadowHitInfo hit,	Attributes bary )
{
	hit.isHit = true;
	hit.vertexBase = 3 * PrimitiveIndex();
	hit.instance = InstanceID();
	hit.baryUV = bary.bary;
	hit.vertinfo.xyz = WorldRayOrigin() + RayTCurrent() * WorldRayDirection();
}

[shader( "miss" )]
void ShadowMiss( inout ShadowHitInfo hit : SV_RayPayload )
{
	hit.isHit = false;
}
