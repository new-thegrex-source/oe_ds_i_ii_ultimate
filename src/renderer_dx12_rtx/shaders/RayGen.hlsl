#include "Common.hlsl"

// *INDENT-OFF*
#include "CameraParams.hlsli"
#include "Brazier.hlsli"

Texture2D<float4> MegaTexture :
register( t1 );

// Raytracing output texture, accessed as a UAV
RWTexture2D<float4> gOutput : register( u0 );
RWTexture2D<float4> gLightOutput : register( u1 );
RWTexture2D<float> gModelDepth : register(u2);
RWTexture2D<float> gSceneDepth : register(u3);
RWTexture2D<float2> gMotion : register(u4);

// Raytracing acceleration structure, accessed as a SRV
RaytracingAccelerationStructure SceneBVH : register( t0 );
#include "SkyVisibility.hlsli"
struct SpriteSkyReceiver { float4 corners[4]; float4 energy; };
StructuredBuffer<SpriteSkyReceiver> spriteSkyReceivers : register(t2);
RWTexture2D<float4> spriteSkyTexture : register(u5);
// *INDENT-ON*

float3 clouds( float3 rd )
{
	rd = float3( rd.x, rd.z, -rd.y );

	int t = timeViewOrg[0];
	float ctime = t / 14.0;
	float2 uv = rd.xz / ( rd.y + 0.6 );
	float u, v;

	u = frac( uv.x * 2 ) / 4096;
	v = frac( uv.y * 2 ) / 4096;

	u = u * ( skyInfo.z / 2 );
	v = v * skyInfo.w;

	u = u + ( skyInfo.x / 4096 );
	v = v + ( skyInfo.y / 4096 );

	//u += frac(t * 409 / (skyInfo.z * 2));
	//float r= fbm(float3(uv.yx * 1.4 + float2(ctime, 0.0), ctime)) * 1.5;
	//float3 clouds = float3(r, r, r);
	//
	//
	//clouds = pow(clouds, float3(4.0, 4.0, 4.0));

	return MegaTexture.Load( int3( u * 4096, v * 4096, 0 ) ).rgb;
}

float3 ViewModelColor(float3 color, uint flags)
{
    if ((flags & 4) != 0) color = lerp(color, float3(1.0, 0.09, 0.05), 0.28);
    return color / sceneExposure;
}

HitInfo FirePrimaryRay()
{
	// Initialize the ray payload
	HitInfo payload = (HitInfo)0;
	payload.colorAndDistance = float4( 0, 0, 0, 0 );
	payload.lightColor = float4( 0, 0, 0, 0 );

	// Get the location within the dispatched 2D grid of work items
	// (often maps to pixels, so this could represent a pixel coordinate).
	uint2 launchIndex = DispatchRaysIndex().xy;
	float2 dims = float2( DispatchRaysDimensions().xy );
    const float2 samplePixel = float2(launchIndex) + 0.5 + frameSampling.xy;
    const float2 outputPixel = samplePixel * frameSampling.zw / dims;
    float2 d = samplePixel / dims * 2 - 1;
    if (id4Lighting.x != 0)
        d = (outputPixel - skyInfo.xy) / max(skyInfo.zw, 1.0) * 2 - 1;
    // Define a ray, consisting of origin, direction, and the min-max distance
	// values
	// #DXR Extra: Perspective Camera
	float aspectRatio = dims.x / dims.y;

	RayDesc ray;
	float4 target = mul( projectionI, float4( d.x, d.y, 1, 1 ) );

	ray.Origin = mul( viewI, float4( 0, 0, 0, 1 ) );
	ray.Direction = mul( viewI, float4( target.xyz, 0 ) );
	ray.TMin = 0;
	ray.TMax = 100000;

    // The view weapon receives scene lighting, with its own first-person depth range.
    bool foreground = false;
    HitInfo coatHit = (HitInfo)0;
    float coatCoverage = 0;
    const uint flags = (uint)historyFlags.w;
    // Screen-door transparency lets both ray-traced scenery and later rasterized sprites show through.
    bool covered = (flags & 8) == 0 || ((launchIndex.x + 3u * launchIndex.y) & 7u) < 3u;
    if ((flags & 2) != 0 && covered && all(abs(d) <= 1)) {
        payload.worldNormal.w = ViewModelRay;
        TraceRay(SceneBVH, RAY_FLAG_NONE, 0x02, 0, 0, 0, ray, payload);
        if (id4Lighting.x != 0 && payload.lightColor.w == -8 && payload.worldOrigin.w < .995) {
            // Resolve fine fur against the actual nearest skin, hand or world.
            // Only pixels covered by a partially transparent tuft need this ray.
            coatHit = payload;
            coatCoverage = saturate(coatHit.worldOrigin.w);
            payload = (HitInfo)0;
            payload.worldNormal.w = UndercoatRay;
            TraceRay(SceneBVH, RAY_FLAG_NONE, 0x02, 0, 0, 0, ray, payload);
            // Inside the silhouette the skin already contains the dense undercoat.
            // Outside it, account for the translucency of overlapping loose fibres.
            if (payload.colorAndDistance.w <= 0) {
                HitInfo transmission = (HitInfo)0;
                transmission.worldNormal.w = CoatTransmissionRay;
                transmission.lightColor.x = 1;
                TraceRay(SceneBVH, RAY_FLAG_SKIP_CLOSEST_HIT_SHADER, 0x02, 0, 0, 0, ray, transmission);
                coatCoverage = max(coatCoverage, 1.0-transmission.lightColor.x);
            }
        }
        if (payload.colorAndDistance.w > 0) {
            payload.worldNormal.w = ViewModelRay;
            foreground = true;
        } else payload = (HitInfo)0;
    }
	// Trace the ray
	if (!foreground) TraceRay(
		// Parameter name: AccelerationStructure
		// Acceleration structure
		SceneBVH,

		// Parameter name: RayFlags
		// Flags can be used to specify the behavior upon hitting a surface
		id4Lighting.x != 0 ? RAY_FLAG_NONE : RAY_FLAG_CULL_FRONT_FACING_TRIANGLES,

		// Parameter name: InstanceInclusionMask
		// Instance inclusion mask, which can be used to mask out some geometry to
		// this ray by and-ing the mask with a geometry mask. The 0xFF flag then
		// indicates no geometry will be masked
		0xFD,

		// Parameter name: RayContributionToHitGroupIndex
		// Depending on the type of ray, a given object can have several hit
		// groups attached (ie. what to do when hitting to compute regular
		// shading, and what to do when hitting to compute shadows). Those hit
		// groups are specified sequentially in the SBT, so the value below
		// indicates which offset (on 4 bits) to apply to the hit groups for this
		// ray. In this sample we only have one hit group per object, hence an
		// offset of 0.
		0,

		// Parameter name: MultiplierForGeometryContributionToHitGroupIndex
		// The offsets in the SBT can be computed from the object ID, its instance
		// ID, but also simply by the order the objects have been pushed in the
		// acceleration structure. This allows the application to group shaders in
		// the SBT in the same order as they are added in the AS, in which case
		// the value below represents the stride (4 bits representing the number
		// of hit groups) between two consecutive objects.
		0,

		// Parameter name: MissShaderIndex
		// Index of the miss shader to use in case several consecutive miss
		// shaders are present in the SBT. This allows to change the behavior of
		// the program when no geometry have been hit, for example one to return a
		// sky color for regular rendering, and another returning a full
		// visibility value for shadow rays. This sample has only one miss shader,
		// hence an index 0
		0,

		// Parameter name: Ray
		// Ray information to trace
		ray,

		// Parameter name: Payload
		// Payload associated to the ray, which will be used to communicate
		// between the hit/miss shaders and the raygen
		payload
	);

    const bool sky = payload.lightColor.w == SkyPortalSurface;
	if (sky || (id4Lighting.x != 0 && (payload.colorAndDistance.w > 0 || coatCoverage > 0))) {
        // Resolve per-pixel material lighting before the legacy light-buffer blur.
        float3 color = payload.colorAndDistance.rgb * payload.lightColor.rgb;
        if (sky) color /= sceneExposure;
        // The view weapon uses calibrated albedo. Compensate for the legacy world texture gain.
        if (foreground) color = ViewModelColor(color, flags);
        if (coatCoverage > 0) {
            float3 furColor = ViewModelColor(coatHit.colorAndDistance.rgb * coatHit.lightColor.rgb, flags);
            color = pow(lerp(pow(max(color,0),2.2), pow(max(furColor,0),2.2), coatCoverage),1.0/2.2);
            if (coatCoverage >= .5 || payload.colorAndDistance.w <= 0) {
                payload = coatHit;
                payload.worldNormal.w = ViewModelRay;
            }
        }
        if (!foreground && brazierCount > 0)
            color = BrazierLight(color, ray.Origin, normalize(ray.Direction), length(payload.worldOrigin.xyz-ray.Origin));
        // The compositor uses alpha to keep nearby light blur and screen-space AO off the sky.
        gOutput[launchIndex] = float4(color, sky ? coatCoverage : 1);
        gLightOutput[launchIndex] = float4(1,1,1,1);
        return payload;
    }
    gOutput[launchIndex] = float4( payload.colorAndDistance.rgb, 1.f );
	gLightOutput[launchIndex] += float4( payload.lightColor.rgb, 1.f );

	return payload;
}

float3 CalculateClouds()
{
	uint2 launchIndex = DispatchRaysIndex().xy;
	float2 dims = float2( DispatchRaysDimensions().xy );
	float2 d = ( ( ( launchIndex.xy + 0.5f ) / dims.xy ) * 2.f - 1.f );

	float4 target = mul( projectionI, float4( d.x, d.y, 1, 1 ) );
	float3 Origin = mul( viewI, float4( 0, 0, 0, 1 ) );
	float3 Direction = mul( viewI, float4( target.xyz, 0 ) );

	float3 sky = clouds( Direction );
	return sky;
}

float getFogFactor( float d )
{
	const float FogMax = fogInfo.x;
	const float FogMin = fogInfo.y;

	return clamp( 1 - ( FogMax - d ) / ( FogMax - FogMin ), 0.0, 1.0 );
}

[shader( "raygeneration" )]
void RayGen()
{
    uint2 launchIndex = DispatchRaysIndex().xy;
    const uint2 dimensions = DispatchRaysDimensions().xy;
    // Sample the projected sprite quads in their own world planes. The small
    // visibility grids are independent of render resolution and camera depth.
    for (uint i = launchIndex.y * dimensions.x + launchIndex.x; i < (uint)spriteSkyCount * 64;
         i += dimensions.x * dimensions.y) {
        const uint slot = i / 64;
        const uint2 cell = uint2(i % 8, (i / 8) % 8);
        const float2 uv = float2(cell) / 7;
        SpriteSkyReceiver sprite = spriteSkyReceivers[slot];
        const float3 p = lerp(lerp(sprite.corners[0].xyz, sprite.corners[1].xyz, uv.x),
                              lerp(sprite.corners[3].xyz, sprite.corners[2].xyz, uv.x), uv.y);
        const float visibility = Id4SkyVisibility(p, skyLightDirection, (int)id4Lighting.w);
        spriteSkyTexture[uint2(slot % 64, slot / 64) * 8 + cell] = float4(sprite.energy.rgb * visibility, 1);
    }
	HitInfo hit = FirePrimaryRay();
    const bool surface = hit.colorAndDistance.w > 0;
    const bool sky = hit.lightColor.w == SkyPortalSurface;
    const float4 world = sky ? float4(hit.worldOrigin.xyz - timeViewOrg.yzw, 0) : float4(hit.worldOrigin.xyz, 1);
    const float4 clip = surface ? mul(currentViewProjection, world) : 0;
    if (historyFlags.z != 0) {
        const float viewDepth = surface && !sky ? max(clip.w, 0.1) : 1000.0;
        // Encode non-reversed D3D depth from the positive camera-space distance.
        gSceneDepth[launchIndex] = saturate((1 - 0.1 / viewDepth) * (1000.0 / 999.9));
    }
    float modelDepth = 0;
    const bool foreground = surface && hit.worldNormal.w == 2;
    if (foreground) modelDepth = 0.1;
    // A portal has infinite scenery depth but still masks sprites behind its opening.
    else if (surface && (sky || ((uint)historyFlags.w & 1) != 0 || (id4Lighting.z != 0 && hit.worldNormal.w == 1))) {
        const float3 forwardView = mul(projectionI, float4(0, 0, 1, 1)).xyz;
        const float3 forward = normalize(mul(viewI, float4(forwardView, 0)).xyz);
        modelDepth = dot(hit.worldOrigin.xyz - timeViewOrg.yzw, forward);
    }
    if (historyFlags.x != 0) {
        float2 motion = 0;
        if (surface && !foreground && clip.w > 0.1 && historyFlags.y != 0) {
            const float4 previous = mul(previousViewProjection, world);
            if (previous.w > 0.1)
                motion = (previous.xy / previous.w - clip.xy / clip.w) *
                    (0.5 * skyInfo.zw * DispatchRaysDimensions().xy / frameSampling.zw);
        }
        gMotion[launchIndex] = motion;
        // Keep sprite occlusion at the output resolution, independent of the ray dispatch size.
        const float2 scale = frameSampling.zw / DispatchRaysDimensions().xy;
        const uint2 first = uint2(ceil(float2(launchIndex) * scale));
        const uint2 last = min(uint2(frameSampling.zw), uint2(ceil(float2(launchIndex + 1) * scale)));
        for (uint y = first.y; y < last.y; ++y)
            for (uint x = first.x; x < last.x; ++x)
                gModelDepth[uint2(x, y)] = modelDepth;
    } else {
        gModelDepth[launchIndex] = modelDepth;
    }

	if( hit.colorAndDistance.w == -1 )
	{
		float3 sky = id4Lighting.x != 0 ? float3(0,0,0) : CalculateClouds();
		gOutput[launchIndex] = float4( sky.x, sky.y, sky.z, 1.0 );
		gLightOutput[launchIndex] = float4( 1, 1, 1, 1 );
		gLightOutput[launchIndex] = float4( 1, 1, 1, 1 );
	}
	else if( hit.lightColor.w == 5 )
	{
		float2 dims = float2( DispatchRaysDimensions().xy );
		float2 d = ( ( ( launchIndex.xy + 0.5f ) / dims.xy ) * 2.f - 1.f );
		float4 target = mul( projectionI, float4( d.x, d.y, 1, 1 ) );
		float4 Direction = mul( viewI, float4( target.xyz, 0 ) );

		RayDesc ray;
		HitInfo payload;
		payload.colorAndDistance = float4( 0, 0, 0, 0 );

		ray.Origin = hit.worldOrigin + ( hit.worldNormal * 10 );
		ray.Direction = reflect( Direction, hit.worldNormal );
		ray.TMin = 0;
		ray.TMax = 100000;

		// Trace the ray
		TraceRay(
			// Parameter name: AccelerationStructure
			// Acceleration structure
			SceneBVH,

			// Parameter name: RayFlags
			// Flags can be used to specify the behavior upon hitting a surface
			RAY_FLAG_NONE,

			// Parameter name: InstanceInclusionMask
			// Instance inclusion mask, which can be used to mask out some geometry to
			// this ray by and-ing the mask with a geometry mask. The 0xFF flag then
			// indicates no geometry will be masked
			0xFD,

			// Parameter name: RayContributionToHitGroupIndex
			// Depending on the type of ray, a given object can have several hit
			// groups attached (ie. what to do when hitting to compute regular
			// shading, and what to do when hitting to compute shadows). Those hit
			// groups are specified sequentially in the SBT, so the value below
			// indicates which offset (on 4 bits) to apply to the hit groups for this
			// ray. In this sample we only have one hit group per object, hence an
			// offset of 0.
			0,

			// Parameter name: MultiplierForGeometryContributionToHitGroupIndex
			// The offsets in the SBT can be computed from the object ID, its instance
			// ID, but also simply by the order the objects have been pushed in the
			// acceleration structure. This allows the application to group shaders in
			// the SBT in the same order as they are added in the AS, in which case
			// the value below represents the stride (4 bits representing the number
			// of hit groups) between two consecutive objects.
			0,

			// Parameter name: MissShaderIndex
			// Index of the miss shader to use in case several consecutive miss
			// shaders are present in the SBT. This allows to change the behavior of
			// the program when no geometry have been hit, for example one to return a
			// sky color for regular rendering, and another returning a full
			// visibility value for shadow rays. This sample has only one miss shader,
			// hence an index 0
			0,

			// Parameter name: Ray
			// Ray information to trace
			ray,

			// Parameter name: Payload
			// Payload associated to the ray, which will be used to communicate
			// between the hit/miss shaders and the raygen
			payload );

		//if(payload.colorAndDistance.w == -1)
		//{
		//	//float3 sky = clouds(ray.Direction);
		//	// gOutput[launchIndex] = lerp(gOutput[launchIndex], float4(sky, 1.f), 0.3);
		//	//gLightOutput[launchIndex] = lerp(gLightOutput[launchIndex], float4(sky, 1.f), 0.3);
		//}
		//else if(hit.lightColor.w == 3)
		//{
		//	    gOutput[launchIndex] = lerp(gOutput[launchIndex], float4(payload.colorAndDistance.rgb, 1.f), 1);
		//	gLightOutput[launchIndex] = lerp(gLightOutput[launchIndex], float4(payload.lightColor.rgb, 1.f), 1);
		//}
		//else
		{
			//gOutput[launchIndex].xyz = lerp(gOutput[launchIndex], float4(payload.colorAndDistance.rgb, 1.f), 0.3);
			float spec_contrib = 0.5;
			gLightOutput[launchIndex].xyz = lerp( gLightOutput[launchIndex], float4( payload.colorAndDistance.rgb * payload.lightColor.rgb * 8 * spec_contrib, 1.f ), 0.3 );
		}
	}

	// Fog
	if( hit.colorAndDistance.w != -1 && false )
	{
		float3 viewPos = float3( timeViewOrg.y, timeViewOrg.z, timeViewOrg.w );
		float fog = getFogFactor( length( hit.worldOrigin.xyz - viewPos ) );
		if( fogInfo.z == 1 )
		{
			gOutput[launchIndex].xyz = lerp( gOutput[launchIndex].xyz, float3( 0.0, 0.0, 1.0 ), fog );
		}
		else if( fogInfo.z == 2 )
		{
			gOutput[launchIndex].xyz = lerp( gOutput[launchIndex].xyz, float3( 1.0, 0.0, 0.0 ), fog );
		}
		else if( fogInfo.z == 3 )
		{
			gOutput[launchIndex].xyz = lerp( gOutput[launchIndex].xyz, float3( 0.0, 1.0, 0.0 ), fog );
		}
		else
		{
			gOutput[launchIndex].xyz = lerp( gOutput[launchIndex].xyz, float3( 0.0, 0.0, 0.0 ), fog );
		}
		//gLightOutput[launchIndex].xyz = lerp(gLightOutput[launchIndex].xyz, float3(0.0, 0.0, 0.0), fog);
	}
}

