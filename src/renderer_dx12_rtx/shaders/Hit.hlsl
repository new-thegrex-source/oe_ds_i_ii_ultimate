#include "Common.hlsl"

struct sceneLightInfo_t
{
	float4 origin_radius;
	float4 light_color;
	float4 light_clamp;
	float4 light_color2;
};

#include "CameraParams.hlsli"

// *INDENT-OFF*
StructuredBuffer<STriVertex> BTriVertex : register( t0 );
Texture2D<float4> MegaTexture : register( t1 );
StructuredBuffer<SInstanceProperties> BInstanceProperties : register( t2 );
RaytracingAccelerationStructure SceneBVH : register( t3 );
StructuredBuffer<sceneLightInfo_t> lightInfo : register( t4 );
Texture2D<float4> MegaTextureNormal : register( t5 );
#include "FurCoverage.hlsli"
#include "SkyVisibility.hlsli"
// *INDENT-ON*

float3 QuakeCoords( float3 xyz )
{
	return float3( xyz.x, -xyz.z, xyz.y );
}

float attenuation( float r, float f, float d, float3 normal, float3 dir )
{
	float angle = dot( dir, normal );

	return ( ( r * 3 ) / pow( d, 1.45 ) ) * angle;
}
float attenuation_arealight( float r, float f, float d, float3 normal, float3 dir )
{
	float angle = dot( dir, normal );
	return ( r / pow( d, 1.3 ) ) * angle;
}

// Utility function to get a vector perpendicular to an input vector
//    (from "Efficient Construction of Perpendicular Vectors Without Branching")
float3 getPerpendicularVector( float3 u )
{
	float3 a = abs( u );
	uint xm = ( ( a.x - a.y ) < 0 && ( a.x - a.z ) < 0 ) ? 1 : 0;
	uint ym = ( a.y - a.z ) < 0 ? ( 1 ^ xm ) : 0;
	uint zm = 1 ^ ( xm | ym );
	return cross( u, float3( xm, ym, zm ) );
}

// Generates a seed for a random number generator from 2 inputs plus a backoff
uint initRand( uint val0, uint val1, uint backoff = 16 )
{
	uint v0 = val0, v1 = val1, s0 = 0;

	[unroll]
	for( uint n = 0; n < backoff; n++ )
	{
		s0 += 0x9e3779b9;
		v0 += ( ( v1 << 4 ) + 0xa341316c ) ^ ( v1 + s0 ) ^ ( ( v1 >> 5 ) + 0xc8013ea4 );
		v1 += ( ( v0 << 4 ) + 0xad90777d ) ^ ( v0 + s0 ) ^ ( ( v0 >> 5 ) + 0x7e95761e );
	}
	return v0;
}

// Takes our seed, updates it, and returns a pseudorandom float in [0..1]
float nextRand( inout uint s )
{
	s = ( 1664525u * s + 1013904223u );
	return float( s & 0x00FFFFFF ) / float( 0x01000000 );
}

// Get a cosine-weighted random vector centered around a specified normal direction.
float3 getCosHemisphereSample( inout uint randSeed, float3 hitNorm )
{
	// Get 2 random numbers to select our sample with
	float2 randVal = float2( nextRand( randSeed ), nextRand( randSeed ) );

	// Cosine weighted hemisphere sample from RNG
	float3 bitangent = getPerpendicularVector( hitNorm );
	float3 tangent = cross( bitangent, hitNorm );
	float r = sqrt( randVal.x );
	float phi = 2.0f * 3.14159265f * randVal.y;

	// Get our cosine-weighted hemisphere lobe sample direction
	return tangent * ( r * cos( phi ).x ) + bitangent * ( r * sin( phi ) ) + hitNorm.xyz * sqrt( 1 - randVal.x );
}


bool IsLightShadowed( float3 worldOrigin, float3 lightDir, float distance, float3 normal )
{
	// Fire a shadow ray. The direction is hard-coded here, but can be fetched
	// from a constant-buffer
	RayDesc ray;
	ray.Origin = worldOrigin;
	ray.Direction = lightDir;
	ray.TMin = 0.01;
	ray.TMax = distance;
	bool hit = true;

	// Initialize the ray payload
	ShadowHitInfo shadowPayload;
	shadowPayload.isHit = false;

	// Trace the ray
	TraceRay(
		// Acceleration structure
		SceneBVH,
		// Flags can be used to specify the behavior upon hitting a surface
		RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_CULL_FRONT_FACING_TRIANGLES,
		// Instance inclusion mask, which can be used to mask out some geometry to
		// this ray by and-ing the mask with a geometry mask. The 0xFF flag then
		// indicates no geometry will be masked
		0x80,
		// Depending on the type of ray, a given object can have several hit
		// groups attached (ie. what to do when hitting to compute regular
		// shading, and what to do when hitting to compute shadows). Those hit
		// groups are specified sequentially in the SBT, so the value below
		// indicates which offset (on 4 bits) to apply to the hit groups for this
		// ray. In this sample we only have one hit group per object, hence an
		// offset of 0.
		1,
		// The offsets in the SBT can be computed from the object ID, its instance
		// ID, but also simply by the order the objects have been pushed in the
		// acceleration structure. This allows the application to group shaders in
		// the SBT in the same order as they are added in the AS, in which case
		// the value below represents the stride (4 bits representing the number
		// of hit groups) between two consecutive objects.
		0,
		// Index of the miss shader to use in case several consecutive miss
		// shaders are present in the SBT. This allows to change the behavior of
		// the program when no geometry have been hit, for example one to return a
		// sky color for regular rendering, and another returning a full
		// visibility value for shadow rays. This sample has only one miss shader,
		// hence an index 0
		1,
		// Ray information to trace
		ray,
		// Payload associated to the ray, which will be used to communicate
		// between the hit/miss shaders and the raygen
		shadowPayload );

	if( !shadowPayload.isHit )
	{
		return false;
	}

	float world_dist = length( shadowPayload.vertinfo.xyz - worldOrigin );
	return world_dist < distance - 2;
}

ShadowHitInfo TraceId4Visibility(float3 origin, float3 direction, float distance)
{
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = direction;
	ray.TMin = 0.01;
	ray.TMax = distance;
	ShadowHitInfo hit = (ShadowHitInfo)0;
	TraceRay(SceneBVH, RAY_FLAG_CULL_NON_OPAQUE, 0x80, 1, 0, 1, ray, hit);
	return hit;
}

bool Id4Blocked(float3 origin, float3 direction, float distance)
{
    RayDesc ray = {origin, .01, direction, distance};
    ShadowHitInfo hit = (ShadowHitInfo)0;
    hit.isHit = true;
    TraceRay(SceneBVH, RAY_FLAG_CULL_NON_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH |
        RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, 0x80, 1, 0, 1, ray, hit);
    return hit.isHit;
}

float3 Id4DirectSpecular(float3 n, float3 l, float3 eye, float nl, float nv,
    float alpha2, float3 f0, float stoneScale, bool fur, float3 fiberDirection, float3 linearAlbedo)
{
    float3 h = (l + eye) * rsqrt(max(dot(l + eye, l + eye), 1e-6));
    if (fur && dot(fiberDirection, fiberDirection) > 0.5) {
        float th = dot(fiberDirection, h);
        float fiberLobe = pow(saturate(1.0 - th * th), 10.0);
        float rim = pow(1.0 - nv, 2.0);
        return lerp(0.06, 0.28, rim) * fiberLobe * sqrt(linearAlbedo);
    }
    float nh = saturate(dot(n, h)), vh = saturate(dot(eye, h));
    float d = 1.0 + nh * nh * (alpha2 - 1.0);
    float visibility = 0.5 / max(0.001, nl * sqrt(alpha2 + (1 - alpha2) * nv * nv) +
        nv * sqrt(alpha2 + (1 - alpha2) * nl * nl));
    return visibility * alpha2 / (d * d) * (f0 + (1.0 - f0) * pow(1.0 - vh, 5.0)) * stoneScale;
}

// The original game shares tree texels across green, violet and autumn palettes.
float3 ForestColor(float3 rgb, int zone)
{
    if (!zone) return rgb;
    float foliage = smoothstep(.0, .13, rgb.g - min(rgb.r, rgb.b)) * smoothstep(-.04, .045, rgb.g-rgb.r);
    float3 pigment = zone == 1 ? float3(.97,.36,1.22) : float3(1.24,.72,.24);
    return lerp(rgb, pigment * rgb.g + rgb.b * .14, foliage);
}

// Estimate outgoing diffuse radiance at the secondary hit. Evaluate the
// strongest incident lamp and check the segment back to it for occlusion.
float3 Id4DiffuseBounce(ShadowHitInfo hit, float3 incoming)
{
    uint index = BInstanceProperties[hit.instance].startVertex + hit.vertexBase;
    STriVertex a = BTriVertex[index], b = BTriVertex[index+1], c = BTriVertex[index+2];
    if (a.vtinfo.x < 0) return 0;
    float3 n = normalize(a.normal);
    if (dot(n,incoming)>0) n = -n;
    float3 origin = hit.vertinfo.xyz + n*0.5;
    float best = 0, bestDistance = 0;
    float3 energy = 0, direction = 0;
    for (int i=0; i<(int)sceneLightCount; ++i) {
        float radius = lightInfo[i].origin_radius.w;
        float3 delta = lightInfo[i].origin_radius.xyz-origin;
        float d2 = dot(delta,delta);
        if (radius<=0 || d2>=radius*radius || d2<0.001) continue;
        float dist = sqrt(d2);
        float3 l = delta/dist;
        float q = d2/(radius*radius);
        float window = 1-q*q;
        float3 incident = lightInfo[i].light_color.rgb *
            (saturate(dot(n,l))*1024*window*window/(d2+256));
        float strength = dot(incident,float3(0.2126,0.7152,0.0722));
        if (strength>best) {
            best=strength; energy=incident; direction=l; bestDistance=dist;
        }
    }
    if (best<=0) return 0;
    if (Id4Blocked(origin,direction,bestDistance-0.01)) return 0;
    float2 uv = a.st.xy + hit.baryUV.x*(b.st.xy-a.st.xy) + hit.baryUV.y*(c.st.xy-a.st.xy);
    float3 albedo = MegaTexture.Load(int3(a.vtinfo.xy+frac(uv)*a.vtinfo.zw,0)).rgb;
    return energy*pow(saturate(ForestColor(albedo, BInstanceProperties[hit.instance].forestPalette)),2.2);
}

// Cosine hemisphere and distance weighting adapted from neuralDOOM
// neo/shaders/rt/ambient_occlusion.cs.hlsl (GPL-3.0-or-later).
float Id4AmbientVisibility(float3 position, float3 normal, uint sampleCount, bool sampleBounce, out float3 indirect)
{
	const float radius = 64.0;

	const float3 up = abs(normal.z) < 0.9 ? float3(0, 0, 1) : float3(0, 1, 0);
	const float3 tangent = normalize(cross(up, normal));
	const float3 bitangent = cross(normal, tangent);
	float blocked = 0.0;
    indirect = 0;
	for (uint i = 0; i < sampleCount; ++i)
	{
		float r = sqrt((i + 0.5) / sampleCount);
		float phi = i * 2.39996323;
		const float3 origin = position + normal * 0.5;
		const float3 direction = tangent * (r * cos(phi)) + bitangent * (r * sin(phi)) + normal * sqrt(1 - r * r);
		ShadowHitInfo hit = TraceId4Visibility(origin, direction, sampleBounce ? 192.0 : radius);
		if (hit.isHit) {
            if (sampleBounce) indirect += Id4DiffuseBounce(hit,direction) / sampleCount;
            blocked += 1.0 - saturate(length(hit.vertinfo.xyz - origin) / radius);
        }
	}
	return saturate(1.0 - 0.8 * blocked / sampleCount);
}

float3 FireSecondRay( float3 worldOrigin, float distance, float3 normal )
{
	// Fire a shadow ray. The direction is hard-coded here, but can be fetched
	// from a constant-buffer
	RayDesc ray;
	ray.Origin = worldOrigin;
	ray.Direction = normal;
	ray.TMin = 3.0;
	ray.TMax = distance;
	bool hit = true;

	// Initialize the ray payload
	SecondHitInfo payload;
	payload.payload_color = float4( 0, 0, 0, 0 );

	// Trace the ray
	TraceRay(
		// Acceleration structure
		SceneBVH,
		// Flags can be used to specify the behavior upon hitting a surface
		RAY_FLAG_NONE,
		// Instance inclusion mask, which can be used to mask out some geometry to
		// this ray by and-ing the mask with a geometry mask. The 0xFF flag then
		// indicates no geometry will be masked
		0x80,
		// Depending on the type of ray, a given object can have several hit
		// groups attached (ie. what to do when hitting to compute regular
		// shading, and what to do when hitting to compute shadows). Those hit
		// groups are specified sequentially in the SBT, so the value below
		// indicates which offset (on 4 bits) to apply to the hit groups for this
		// ray. In this sample we only have one hit group per object, hence an
		// offset of 0.
		2,
		// The offsets in the SBT can be computed from the object ID, its instance
		// ID, but also simply by the order the objects have been pushed in the
		// acceleration structure. This allows the application to group shaders in
		// the SBT in the same order as they are added in the AS, in which case
		// the value below represents the stride (4 bits representing the number
		// of hit groups) between two consecutive objects.
		0,
		// Index of the miss shader to use in case several consecutive miss
		// shaders are present in the SBT. This allows to change the behavior of
		// the program when no geometry have been hit, for example one to return a
		// sky color for regular rendering, and another returning a full
		// visibility value for shadow rays. This sample has only one miss shader,
		// hence an index 0
		2,
		// Ray information to trace
		ray,
		// Payload associated to the ray, which will be used to communicate
		// between the hit/miss shaders and the raygen
		payload );

	if( payload.payload_color.w == 0 ) // Missed.
	{
		return float3( 0, 0, 0 );
	}

	uint bounceVertId = BInstanceProperties[int( payload.payload_vert_info.y )].startVertex + ( payload.payload_vert_info.x );
	float3 bounceNormal = BTriVertex[bounceVertId].normal;
	float3 bounceWorldOrigin = payload.payload_color.xyz;
	float3 result = float3( 0, 0, 0 );
	int numLights = 0;
	for( int i = 0; i < 80; i++ )
	{
		if( lightInfo[i].origin_radius.w == 0 )
		{
			continue;
		}

		if( abs( lightInfo[i].origin_radius.w ) > 400 )
		{
			continue;
		}

		float r = 0;
		if( lightInfo[i].origin_radius.w > 0 ) // point lights
		{
			float3 lightPos = ( lightInfo[i].origin_radius.xyz );
			float3 centerLightDir = lightPos - bounceWorldOrigin;
			float lightDistance = length( centerLightDir );

			float angle = dot( normalize( centerLightDir ), bounceNormal );

			r = ( lightInfo[i].origin_radius.w / pow( lightDistance, 1.3 ) ) - 1.0;
			//r = r * angle;
		}
		else // area lights
		{
			float3 lightPos = ( lightInfo[i].origin_radius.xyz );
			float3 centerLightDir = lightPos - bounceWorldOrigin;
			float lightDistance = length( centerLightDir );

			float angle = dot( normalize( centerLightDir ), bounceNormal );

			r = ( -lightInfo[i].origin_radius.w / pow( lightDistance, 1.7 ) ) * angle;
			//r = r * angle;
		}

		r = clamp( r, 0.0, 1.0 );

		result += float3( r, r, r ) * lightInfo[i].light_color2.xyz;
		numLights++;
	}

	return result;
}

// better noise function available at https://github.com/ashima/webgl-noise
float rand( float2 co )
{
	return frac( sin( dot( co.xy, float2( 12.9898, 78.233 ) ) ) * 43758.5453 );
}

float DistributionGGX( float3 N, float3 H, float roughness )
{
	float a      = roughness * roughness;
	float a2     = a * a;
	float NdotH  = max( dot( N, H ), 0.0 );
	float NdotH2 = NdotH * NdotH;
	float PI = 3.14159265359;


	float num   = a2;
	float denom = ( NdotH2 * ( a2 - 1.0 ) + 1.0 );
	denom = PI * denom * denom;

	return num / denom;
}

float GeometrySchlickGGX( float NdotV, float roughness )
{
	float r = ( roughness + 1.0 );
	float k = ( r * r ) / 8.0;

	float num   = NdotV;
	float denom = NdotV * ( 1.0 - k ) + k;

	return num / denom;
}
float GeometrySmith( float3 N, float3 V, float3 L, float roughness )
{
	float NdotV = max( dot( N, V ), 0.0 );
	float NdotL = max( dot( N, L ), 0.0 );
	float ggx2  = GeometrySchlickGGX( NdotV, roughness );
	float ggx1  = GeometrySchlickGGX( NdotL, roughness );

	return ggx1 * ggx2;
}

float3 fresnelSchlick( float cosTheta, float3 F0 )
{
	return F0 + ( 1.0 - F0 ) * pow( 1.0 - cosTheta, 5.0 );
}

float3 CalcPBR( float3 cameraVector, float3 N, float3 L, float roughness, float3 Cd, float3 metallic )
{
	float3 V = normalize( cameraVector );
	float3 H = normalize( V + L );

	float3 F0 = float3( 0.04, 0.04, 0.04 );
	F0 = lerp( F0, Cd.xyz, metallic.xyz );

	// cook-torrance brdf
	float NDF = DistributionGGX( N, H, roughness );
	float G   = GeometrySmith( N, V, L, roughness );
	float3 F    = fresnelSchlick( max( dot( H, V ), 0.0 ), F0 );

	float3 kS = F;
	float3 kD = float3( 1.0, 1.0, 1.0 ) - kS;
	kD *= 1.0 - metallic;

	float3 numerator    = NDF * G * F;
	float denominator = 4.0 * max( dot( N, V ), 0.0 ) * max( dot( N, L ), 0.0 );
	return numerator / max( denominator, 0.001 );
}

int sideOfPlane( float3 p, float3 pc, float3 pn )
{
	if( dot( p - pc, pn ) >= 0.0 )
	{
		return 1;
	}
	else
	{
		return 0;
	}
}

// Intersect the view ray with a shallow height field inside this atlas tile.
float2 Id4ParallaxUV(STriVertex a, STriVertex b, STriVertex c, float2 uv, float3 ray,
    int layers, float depthScale)
{
    float3 ab=b.vertex-a.vertex, ac=c.vertex-a.vertex;
    float3 face=cross(ab,ac);
    float area=length(face);
    if (area<1e-5) return uv;
    float3 normal=face/area;
    ray = normalize(ray);
    float incidence=abs(dot(ray,normal));
    float reliefFade = smoothstep(0.12, 0.35, incidence);
    if (reliefFade <= 0) return uv;
    float2 rayUV=(dot(ray,cross(ac,normal))*(b.st.xy-a.st.xy)
                 +dot(ray,cross(normal,ab))*(c.st.xy-a.st.xy))/area;
    float2 span=clamp(rayUV*(depthScale/max(incidence,0.2)), -0.06, 0.06) * reliefFade;
    // Stay within the current repeat to avoid borrowing relief from the far
    // edge of the adjacent wall tile at a seam.
    float2 fraction = frac(uv);
    span = clamp(span, -fraction, max(0, 0.99999-fraction));
    float previous=0;
    for (int i=0;i<=layers;++i) {
        float depth=float(i)/layers;
        float2 sampleUV=uv+span*depth;
        float height=MegaTexture.Load(int3(a.binormal.xy+frac(sampleUV)*a.binormal.zw,0)).r;
        float gap=1-height-depth;
        if (gap<=0) {
            float residual=(i>0) ? saturate(-gap/max(previous-gap,0.00001))/layers : 0;
            return uv+span*(depth-residual);
        }
        previous=gap;
    }
    return uv+span;
}

// Interpolate inside a repeating atlas subimage without bleeding from neighbouring materials.
float4 Id4ViewTexture(float4 tile, float2 uv)
{
    const int2 size = int2(tile.zw);
    const float2 texel = frac(uv) * tile.zw - 0.5;
    const int2 a = (int2(floor(texel)) + size) % size;
    const int2 b = (a + 1) % size;
    const int2 base = int2(tile.xy);
    const float2 f = frac(texel);
    return lerp(lerp(MegaTexture.Load(int3(base + a, 0)), MegaTexture.Load(int3(base + int2(b.x,a.y), 0)), f.x),
                lerp(MegaTexture.Load(int3(base + int2(a.x,b.y), 0)), MegaTexture.Load(int3(base + b, 0)), f.x), f.y);
}

#include "SkyCube.hlsli"

// Low-frequency clumps and short fibres in the undercoat share the V flow of
// the normal map. The larger tufts at the silhouette are separate geometry.
float CoatHash(uint2 cell)
{
    uint h = cell.x * 1597334677u ^ cell.y * 3812015801u;
    h = (h ^ (h >> 16)) * 2246822519u;
    return (h >> 8) * (1.0 / 16777216.0);
}

float CoatNoise(float2 p)
{
    uint2 cell = (uint2)(int2)floor(p);
    float2 f = frac(p);
    f = f*f*(3.0-2.0*f);
    return lerp(lerp(CoatHash(cell), CoatHash(cell+uint2(1,0)), f.x),
                lerp(CoatHash(cell+uint2(0,1)), CoatHash(cell+uint2(1,1)), f.x), f.y);
}

[shader( "closesthit" )]
void ClosestHit( inout HitInfo payload, Attributes attrib )
{
	float3 barycentrics = float3( 1.f - attrib.bary.x - attrib.bary.y, attrib.bary.x, attrib.bary.y );

	float3 viewPos = float3( timeViewOrg.y, timeViewOrg.z, timeViewOrg.w );

	uint vertId = BInstanceProperties[InstanceID()].startVertex + ( 3 * PrimitiveIndex() );
	float3 hitColor = float3( 1, 0, 0 );

	// Find the world - space hit position
	float3 worldOrigin = WorldRayOrigin() + RayTCurrent() * WorldRayDirection();

	float3 ndotl = float3( 0.0, 0.0, 0.0 );
	float3 debug = float3( 1, 1, 1 );
	float3 hitNormalMap = float3( 1, 1, 1 );

    STriVertex first=BTriVertex[vertId], second=BTriVertex[vertId+1], third=BTriVertex[vertId+2];
    if (first.st.z == SkyPortalSurface) {
        const float2 skyUV = SkyCubeUV(WorldRayDirection(), first.vtinfo.zw);
        payload.colorAndDistance += float4(Id4ViewTexture(first.vtinfo, skyUV).rgb, 1);
        payload.lightColor = float4(1, 1, 1, SkyPortalSurface);
        payload.worldOrigin = float4(worldOrigin, 0);
        payload.worldNormal = 0;
        return;
    }
    float2 surfaceUV=first.st.xy*barycentrics.x+second.st.xy*barycentrics.y+third.st.xy*barycentrics.z;
    const float material = id4Lighting.x != 0 ? floor(first.st.z) : first.st.z;
    const bool grass = id4Lighting.x != 0 && material == -7;
    const float finish = frac(first.st.z);
    const bool fur = id4Lighting.x != 0 && InstanceID() != 0 && finish == 0.125;
    const bool furCard = fur && material == -8;
    const bool autumnFloor = finish == .8125;
    const bool dryFloor = finish == 0.75 || autumnFloor;
    const bool bandedStone = finish == 0.875;
    const int quality = (int)id4Lighting.w;
    const uint lightSamples = quality >= 4 ? 6 : (quality >= 2 ? (uint)quality : 1);
    const uint ambientSamples = quality >= 4 ? 8 : (quality >= 2 ? (1u << (quality - 1)) : (uint)quality);
    const int parallaxLayers = quality == 4 ? 40 : (quality == 3 ? 24 : (quality == 2 ? 12 : 0));
    if (id4Lighting.x != 0 && parallaxLayers > 0 && (material == -5 || material == -6))
        surfaceUV = Id4ParallaxUV(first, second, third, surfaceUV, ObjectRayDirection(),
            parallaxLayers, fur ? 0.003 : (InstanceID() != 0 ? 0.025 : (bandedStone ? 0.8 : 2.0)));
    float2 wrappedUV=frac(surfaceUV);
    const bool viewWeapon = payload.worldNormal.w >= ViewModelRay && InstanceID() != 0;
    if (viewWeapon && all(first.vtinfo.zw > 0) && first.vtinfo.x != -1)
        hitColor = Id4ViewTexture(first.vtinfo, wrappedUV).rgb;
    else
        hitColor=first.vtinfo.x!=-1 ? MegaTexture.Load(int3(first.vtinfo.xy+wrappedUV*first.vtinfo.zw,0)).rgb : float3(wrappedUV,0);
    if (grass) {
        const float bladeHeight = dot(float3(first.tangent.y, second.tangent.y, third.tangent.y), barycentrics);
        const float3 bladeColor = lerp(float3(.12,.34,.075), float3(.46,.51,.155), first.tangent.x);
        const float3 stalk = lerp(bladeColor * float3(.37,.32,.24), bladeColor, smoothstep(0,.84,bladeHeight));
        hitColor = (stalk + float3(.09,.08,.025)*bladeHeight*bladeHeight) * lerp(.75,1.18,hitColor.r);
    }

    int zone = autumnFloor || (grass && first.tangent.z > 0) ? 2 : BInstanceProperties[InstanceID()].forestPalette;
    hitColor = ForestColor(hitColor, zone);
    const bool hasMaterialMaps = id4Lighting.x != 0 && all(first.materialTile.zw > 0);
    float alpha2 = furCard ? 0.52 : (finish == 0.25 ? 0.11 : (bandedStone ? 0.36 : (finish == 0.50 ? 0.16 : 0.24)));
    float metalness = 0;
    float3 specularF0 = furCard ? 0.018 : 0.04;
    float ambientOcclusion = 1;
    if (hasMaterialMaps) {
        const int2 texel = int2(first.materialTile.xy) +
            min(int2(wrappedUV * first.materialTile.zw), int2(first.materialTile.zw) - 1);
        const float4 maps = viewWeapon ? Id4ViewTexture(first.materialTile, wrappedUV) : MegaTexture.Load(int3(texel, 0));
        const float roughness = clamp(maps.r, 0.30, 1.0);
        const float alpha = roughness * roughness;
        alpha2 = alpha * alpha;
        metalness = maps.g;
        // Specular intensity scales the dielectric F0 and the metal's reflectance.
        // Keep the weathered metal's tint while allowing for the dark baked diffuse.
        const float3 metalTint = viewWeapon ? lerp(float3(0.06, 0.08, 0.17), 1.0, hitColor) :
            lerp(1.0, hitColor / max(0.05, max(hitColor.r, max(hitColor.g, hitColor.b))), 0.35);
        specularF0 = lerp(maps.b * 0.16, metalTint * lerp(0.35, 0.75, maps.b), metalness);
        ambientOcclusion = maps.a;
    }
    float coatGrain = 0;
    if (fur && !furCard) {
        float2 p = wrappedUV * first.vtinfo.zw;
        p.x += 6.5 * sin(p.y*.022 + p.x*.028) + 2.1 * sin(p.y*.066 - p.x*.013);
        float locks = CoatNoise(p*float2(.18,.024));
        float fibres = CoatNoise(p*float2(.43,.071) + float2(37,13));
        coatGrain = (1.30*(locks-.5) + .70*(fibres-.5)) * smoothstep(.08,.30,alpha2);
        hitColor *= 1.0 + .28*coatGrain;
    }
    const float3 linearAlbedo = pow(saturate(hitColor), 2.2);

	float3 vnormal = float3( 0, 0, 0 );
	for( int i = 0; i < 3; i++ )
	{
		vnormal.x += BTriVertex[vertId + i].normal.x * barycentrics[i];
		vnormal.y += BTriVertex[vertId + i].normal.y * barycentrics[i];
		vnormal.z += BTriVertex[vertId + i].normal.z * barycentrics[i];
	}

	float4 vtangent = float4( 0, 0, 0, 1 );
	for( int i = 0; i < 3; i++ )
	{
		vtangent.x += BTriVertex[vertId + i].tangent.x * barycentrics[i];
		vtangent.y += BTriVertex[vertId + i].tangent.y * barycentrics[i];
		vtangent.z += BTriVertex[vertId + i].tangent.z * barycentrics[i];
	}

	float4 vbinormal = float4( 0, 0, 0, 1 );
	for( int i = 0; i < 3; i++ )
	{
		vbinormal.x += BTriVertex[vertId + i].binormal.x * barycentrics[i];
		vbinormal.y += BTriVertex[vertId + i].binormal.y * barycentrics[i];
		vbinormal.z += BTriVertex[vertId + i].binormal.z * barycentrics[i];
	}

    const bool modelHit = id4Lighting.x != 0 && InstanceID() != 0;
    float3 geometricNormal = 0;
    if (modelHit) {
        const float3x3 objectToWorld = (float3x3)ObjectToWorld3x4();
        const float3 edge1 = mul(objectToWorld, second.vertex - first.vertex);
        const float3 edge2 = mul(objectToWorld, third.vertex - first.vertex);
        geometricNormal = normalize(cross(edge1, edge2));
        if (dot(geometricNormal, WorldRayDirection()) > 0)
            geometricNormal = -geometricNormal;

        vnormal = mul(vnormal, (float3x3)WorldToObject3x4());
        if (dot(vnormal, vnormal) <= 1e-8)
            vnormal = geometricNormal;
        else if (!furCard && dot(vnormal, geometricNormal) < 0)
            vnormal = -vnormal;
    }
    float3 normal = normalize( vnormal );
	float3 orig_normal = normalize( vnormal );
	bool isBackFacing = dot( normal, WorldRayDirection() ) > 0.f;
	if( isBackFacing && !modelHit )
	{
		normal = -normal;
	}

	float3 tangent = normalize( vtangent );
	float3 binormal = normalize( vbinormal );

    float3 shadingNormal = normal;
    float3 fiberDirection = 0;
    if (furCard) {
        // The card is two-sided. Its vertex normals follow the coat underneath,
        // while increasing texture V runs along the groom from root to tip.
        float2 ab = second.st.xy - first.st.xy, ac = third.st.xy - first.st.xy;
        float3 strand = mul((float3x3)ObjectToWorld3x4(),
            (third.vertex-first.vertex)*ab.x - (second.vertex-first.vertex)*ac.x);
        fiberDirection = strand * rsqrt(max(dot(strand,strand), 1e-12));
    }
    if (grass)
        shadingNormal = normalize(float3(normal.xy * 0.43, abs(normal.z) * 0.43 + 0.57));
    if (material == -4 || material == -5) {
        STriVertex a=BTriVertex[vertId], b=BTriVertex[vertId+1], c=BTriVertex[vertId+2];
        float2 uv=wrappedUV;
        const float3 encoded = viewWeapon ? Id4ViewTexture(a.tangent, uv).rgb : MegaTexture.Load(int3(a.tangent.xy + uv*a.tangent.zw,0)).rgb;
        float3 n=encoded*2-1;
        n.xy *= bandedStone ? 0.38 : 0.70; // Preserve joints without exaggerating fine stone grain.
        n.x += coatGrain * .30;
        float2 ab=b.st.xy-a.st.xy, ac=c.st.xy-a.st.xy;
        float det=ab.x*ac.y-ab.y*ac.x;
        if (abs(det)>1e-8) {
            float3 abWorld=mul((float3x3)ObjectToWorld3x4(), b.vertex-a.vertex);
            float3 acWorld=mul((float3x3)ObjectToWorld3x4(), c.vertex-a.vertex);
            float3 t=(abWorld*ac.y-acWorld*ab.y)/det;
            t-=normal*dot(t,normal);
            if (dot(t,t)>1e-8 && dot(n,n)>1e-8) {
                t=normalize(t);
                float3 bitangent=cross(normal,t);
                float3 dv=(acWorld*ab.x-abWorld*ac.x)/det;
                fiberDirection=bitangent*sign(dot(bitangent,dv)); // groom follows the V direction
                shadingNormal=normalize(t*n.x+bitangent*sign(dot(bitangent,dv))*n.y+normal*n.z);
            }
        }
    }
	// 2 is emissive
	float spec_contrib = 0.0;
	float emissive = 1;
	float3 spec_lit = 0;
	if (material == -9) {
		ndotl = id4Lighting.x != 0 ? 2.8 : 1.0;
	}
	else if( BTriVertex[vertId + 0].st.z != 2 && BTriVertex[vertId + 0].st.z != 3 )
	{
        const float3 eye = -normalize(WorldRayDirection());
        const float nv = max(0.001, dot(shadingNormal, eye));
        const float stoneScale = bandedStone && !hasMaterialMaps ? 0.30 : 1.0;
        if (skyLightColor.w > 0) {
            const float3 l = skyLightDirection.xyz;
            const float3 face = modelHit ? geometricNormal : normal;
            float nl = saturate(dot(shadingNormal, l));
            if (!grass && !furCard) nl *= smoothstep(0.0, 0.12, dot(face, l));
            if (nl > 0) {
                const float vis = Id4SkyVisibility(worldOrigin + face * 0.015, skyLightDirection, quality);
                const float3 direct = skyLightColor.rgb * (skyLightColor.w * nl * vis);
                ndotl += direct;
                if (!dryFloor && !grass)
                    spec_lit += direct * Id4DirectSpecular(shadingNormal, l, eye, nl, nv, alpha2, specularF0,
                        stoneScale, fur, fiberDirection, linearAlbedo);
            }
        }
		for( int i = 0; i < (int)sceneLightCount; i++ )
		{
			if( lightInfo[i].origin_radius.w == 0 )
			{
				continue;
			}

			if( lightInfo[i].origin_radius.w > 0 ) // point lights
			{
				if (id4Lighting.x != 0)
				{
                    // Offset model rays along the actual triangle, including on smooth curved surfaces.
                    const float3 origin = modelHit ? worldOrigin + geometricNormal * 0.05
                                                   : worldOrigin + normal * 0.5;
					float3 toLight = lightInfo[i].origin_radius.xyz - origin;
                    // Wall fixtures in BREW can lie directly in the receiving plane.
                    float separation = dot(toLight,normal);
                    if (!modelHit && !bandedStone && id4Lighting.z == 0 && abs(normal.z)<0.1 && abs(separation)<6)
                        toLight += normal*(8-separation);
					const float radius = lightInfo[i].origin_radius.w;
					const float d2 = dot(toLight,toLight);
					if (d2 <= .0004 || d2 >= radius*radius || dot(toLight,shadingNormal) < -4)
						continue;
                    const float distance = sqrt(d2);
					// Sample a small luminous disk facing the receiver. Fixed quadrature
                    // keeps stationary penumbrae stable without a history buffer.
                    const float3 axis = toLight / distance;
                    const float3 basis = abs(axis.z) < 0.9 ? float3(0,0,1) : float3(0,1,0);
                    const float emitterRadius = min(4.0, radius * 0.025);
                    const float3 u = normalize(cross(axis, basis)) * emitterRadius;
                    const float3 v = cross(axis, u);
                    const float range = distance / radius;
                    const float cutoff = saturate(1.0 - range*range*range*range);
                    // Legacy light power is calibrated per 64-unit game tile.
                    const float3 energy = lightInfo[i].light_color.rgb *
                        (1024.0 * cutoff * cutoff / (distance*distance + 256.0)) / lightSamples;
                    for (uint sampleIndex = 0; sampleIndex < lightSamples; ++sampleIndex) {
                        float3 offset = 0;
                        if (lightSamples > 1) {
                            const float angle = (6.2831853 / lightSamples) * sampleIndex;
                            offset = cos(angle) * u + sin(angle) * v;
                        }
                        float3 path = toLight + offset;
                        float len = length(path);
                        if (len <= 0.03) continue;
                        float3 l = path / len;
                        float nl = saturate(dot(shadingNormal,l));
                        if (modelHit && !grass && !furCard)
                            nl *= smoothstep(0.0, 0.12, dot(geometricNormal, l));
                        if (nl <= 0) continue;
                        if (Id4Blocked(origin,l,len-0.02)) continue;
                        ndotl += energy * nl;
                        // Dry floors retain diffuse lamp lighting without a specular lobe.
                        if (dryFloor || grass) continue;
                        spec_lit += energy * nl * Id4DirectSpecular(shadingNormal, l, eye, nl, nv, alpha2,
                            specularF0, stoneScale, fur, fiberDirection, linearAlbedo);
                    }
                    continue;
				}
				float3 lightPos = ( lightInfo[i].origin_radius.xyz );
				float3 centerLightDir = lightPos - worldOrigin;
				float3 shadowLightDir = ( worldOrigin + ( normal * 5 ) ) - lightPos;
				float shadowDistance = length( shadowLightDir );
				float lightDistance = length( centerLightDir );
				float falloff = attenuation( lightInfo[i].origin_radius.w, 1.0, lightDistance, normal, normalize( centerLightDir ) );
				float attentype = lightInfo[i].light_color.w;

				falloff = falloff - 0.1;

				falloff = clamp( falloff, 0.0, 1.0 );

				//bool isShadowed = dot(normal, centerLightDir) < 0;
				//if(!isShadowed)
				if( falloff > 0 )
				{
					if( !IsLightShadowed( lightPos, normalize( shadowLightDir ), shadowDistance, normal ) )
					{
						float3 V = viewPos - worldOrigin;
						float spec = CalcPBR( V, normal, normalize( centerLightDir ), 0.5, float3( 1, 1, 1 ), float3( 0.5, 0.5, 0.5 ) );
						ndotl += lightInfo[i].light_color.xyz * falloff * 2; // normalize(centerLightDir); //max(0.f, dot(normal, normalize(centerLightDir)));
						spec_contrib += spec * falloff * 4;
					}
				}
			}
			else // area lights
			{
				// Project the point on our plane.
				float3 v = worldOrigin - lightInfo[i].origin_radius.xyz; // origin_radius is the center of our plane.
				float dist = dot( v, normal.xyz ); // lightInfo[i].light_color.xyz is the normal, temp hack!
				float3 plane_point = worldOrigin - dist * normal.xyz;

				float3 plane_normal = lightInfo[i].light_color.xyz;

				float x_sign = sign( normal[0] );
				float y_sign = sign( normal[1] );
				float z_sign = sign( normal[2] );

				// Clamp the point within the distance of the plane.
				float3 plane_point_dist = plane_point - lightInfo[i].origin_radius.xyz;
				plane_point_dist[0] = clamp( plane_point_dist[0], -lightInfo[i].light_clamp[0] * 0.5, lightInfo[i].light_clamp[0] * 0.5 ) * x_sign;
				plane_point_dist[1] = clamp( plane_point_dist[1], -lightInfo[i].light_clamp[1] * 0.5, lightInfo[i].light_clamp[1] * 0.5 ) * y_sign;
				plane_point_dist[2] = clamp( plane_point_dist[2], -lightInfo[i].light_clamp[2] * 0.5, lightInfo[i].light_clamp[2] * 0.5 ) * z_sign;

				float3 clamped_point = lightInfo[i].origin_radius.xyz + plane_point_dist;

				float3 centerLightDir = clamped_point - worldOrigin;
				float3 areaLightDir;
				areaLightDir.x = dot( tangent, centerLightDir );
				areaLightDir.y = dot( binormal, centerLightDir );
				areaLightDir.z = dot( orig_normal, centerLightDir );

				float lightDistance = length( centerLightDir );

				float falloff = 0;

				if( BTriVertex[vertId + 0].st.z == 0 )
				{
					falloff = attenuation_arealight( -lightInfo[i].origin_radius.w, 1.0, lightDistance, hitNormalMap, normalize( areaLightDir ) ) - 0.05;
				}
				else
				{
					falloff = attenuation_arealight( -lightInfo[i].origin_radius.w, 1.0, lightDistance, normal, normalize( centerLightDir ) ) - 0.05;
				}
				falloff = clamp( falloff, 0.0, 1.0 );

				if( falloff > 0 )
				{
					if( !IsLightShadowed( worldOrigin, normalize( centerLightDir ), lightDistance, normal ) )
					{
						float3 v_old = viewPos - worldOrigin;
						float3 V;
						V.x = dot( tangent, v_old );
						V.y = dot( binormal, v_old );
						V.z = dot( normal, v_old );

						ndotl += clamp( falloff, 0.0, 1.0 ) * lightInfo[i].light_color2.xyz;

						if( BTriVertex[vertId + 0].st.z == 0 )
						{
							float spec = CalcPBR( V, hitNormalMap, normalize( areaLightDir ), 0.5, float3( 1, 1, 1 ), float3( 0.5, 0.5, 0.5 ) );
							spec_lit += spec * falloff * pow( lightInfo[i].light_color2.xyz, 2 );
						}
					}
				}
			}
		}
		if (id4Lighting.x != 0 && (!modelHit || grass || id4Lighting.y != 0) && dot(vnormal, vnormal) > 1e-8)
        {
            float3 indirect = 0;
            float visibility = 1;
            if (!modelHit && ambientSamples != 0)
                visibility = Id4AmbientVisibility(worldOrigin, normal, ambientSamples,
                    !dryFloor && !bandedStone && quality >= 2, indirect);
            float ambient = (0.05 + 0.10 * saturate(dot(shadingNormal, normalize(float3(-0.45, 0.35, 0.82))))) * visibility;
            float fill = ambient * (id4Lighting.y != 0 ? id4Lighting.y : 1.0);
            // Replace sparse directional bounce on the banded stone with a neutral fill.
            if (dryFloor) fill = max(fill, 0.04 * visibility);
            else if (bandedStone) fill = max(fill, 0.018 * visibility);
            ndotl += (fill + indirect) * ambientOcclusion;
        }
		else
			ndotl += 0.05;
	}
	else
	{
		ndotl = float3( 1, 1, 1 ) / 3.5;
		emissive = 1;
	}

	if( id4Lighting.x == 0 && BTriVertex[vertId + 0].st.z >= 0 )
	{
		for( int i = 4; i < 9; i++ )
		{
			uint2 pixIdx = DispatchRaysIndex().xy;
			uint randSeed = initRand( pixIdx.x + pixIdx.y * 1920, 0 );
			int r = length( float3( worldOrigin.x + worldOrigin.y, worldOrigin.x + worldOrigin.y, worldOrigin.x + worldOrigin.y ) ) * i;
			float3 worldDir = getCosHemisphereSample( r, normal );
			if( IsLightShadowed( worldOrigin + ( normal * 10 ), worldDir, 5 * ( i * 0.1 ), normal ) )
			{
				ndotl *= 0.1;
			}
		}
	}




	// Fire the secondary bounce
	//{
	//	int r = 1;
	//	float3 bounce = float3(0, 0, 0);
	//	for(int i = 1; i < 10; i++)
	//	{
	//		float3 worldDir = getCosHemisphereSample(r , orig_normal);
	//		bounce += FireSecondRay(worldOrigin, 250, worldDir);
	//	}
	//	if(length(bounce) > 0)
	//	{
	//		ndotl += (bounce / 10);
	//	}
	//	//ndotl += FireSecondRay(worldOrigin, 500, orig_normal);
	//}

	//hitColor = float3(InstanceID(), 0, 0);
// float3 spec_final = pow(spec_lit, 0.5);
	//ndotl = lerp(ndotl, spec_final, length(spec_final) * 1.5);
	//ndotl = max(ndotl, 0.1);
	//ndotl *= float3(227.0 / 255.0, 107.0 / 255.0, 0.0);

    if (id4Lighting.x != 0) {
        float3 linearColor = linearAlbedo * ndotl * (1.0 - 0.88 * metalness) + spec_lit;
        if (viewWeapon && (hasMaterialMaps || furCard)) {
            // A roughness-filtered ceiling reflection supplies broad highlights between punctual lights.
            const float3 eye = -normalize(WorldRayDirection());
            const float3 reflection = reflect(-eye, shadingNormal);
            const float sky = saturate(reflection.z * 0.5 + 0.5);
            const float3 side = mul((float3x3)viewI, float3(1, 0, 0));
            const float3 opening = normalize(0.65 * eye - 0.55 * side + float3(0, 0, 0.85));
            const float rough = sqrt(sqrt(alpha2));
            const float width = lerp(0.1, 0.44, rough);
            const float band = (reflection.z - 0.47) / width;
            const float ceiling = (0.25 + 0.75 * saturate(dot(reflection, opening))) * exp2(-band * band);
            const float highlight = pow(saturate(dot(reflection, opening)), lerp(45.0, 5.0, rough));
            const float irradiance = 0.12 + 0.46 * saturate(dot(shadingNormal, opening));
            const float radiance = 0.055 + 0.44 * sky * sky + (1.0 - rough) * (2.6 * ceiling + 3.2 * highlight);
            const float ambientScale = id4Lighting.y > 0 ? id4Lighting.y : 1.0;
            linearColor += (linearAlbedo * (1.0 - metalness) * irradiance +
                specularF0 * radiance) * ambientOcclusion * ambientScale;
            if (fur)
                linearColor += 0.085 * sqrt(linearAlbedo) * pow(1.0-saturate(dot(shadingNormal,eye)),3.0) *
                    ambientOcclusion * ambientScale;
        }
        float luminance = dot(linearColor,float3(0.2126,0.7152,0.0722));
        hitColor = pow(saturate(linearColor / (1.0 + luminance)),1.0/2.2);
        ndotl = 1.0;
    }
	payload.colorAndDistance += float4( hitColor, 1.0 ); //float4(hitColor * ndotl * debug, RayTCurrent());
	payload.lightColor += float4( ndotl, material );
	payload.worldOrigin.xyz = worldOrigin.xyz;
	payload.worldOrigin.w = furCard && viewWeapon ? FurCoverage(first,second,third,surfaceUV) : spec_contrib;

	payload.worldNormal.x = normal.x;
	payload.worldNormal.y = normal.y;
	payload.worldNormal.z = normal.z;
    payload.worldNormal.w = InstanceID() != 0 ? 1.0 : 0.0;
}
