#include "Common.hlsl"

StructuredBuffer<STriVertex> BTriVertex :
register( t0 );
Texture2D<float4> MegaTexture :
register( t1 );
StructuredBuffer<SInstanceProperties> BInstanceProperties :
register( t2 );
#include "FurCoverage.hlsli"

float2 CalcUV( int vertId, Attributes attrib )
{
	float3 barycentrics = float3( 1.f - attrib.bary.x - attrib.bary.y, attrib.bary.x, attrib.bary.y );

	float u = 0, v = 0;
	for( int i = 0; i < 3; i++ )
	{
		u += BTriVertex[vertId + i].st.x * barycentrics[i];
		v += BTriVertex[vertId + i].st.y * barycentrics[i];
	}

	u = frac( u ) / 16384;
	v = frac( v ) / 16384;

	u = u * BTriVertex[vertId + 0].vtinfo.z;
	v = v * BTriVertex[vertId + 0].vtinfo.w;

	u = u + ( BTriVertex[vertId + 0].vtinfo.x / 16384 );
	v = v + ( BTriVertex[vertId + 0].vtinfo.y / 16384 );

	return float2( u, v );
}

[shader("anyhit")]
void SkyCoverageAnyHit(inout SkyVisibilityHit payload, Attributes attrib)
{
	const uint index = BInstanceProperties[InstanceID()].startVertex + 3 * PrimitiveIndex();
	const STriVertex a = BTriVertex[index];
	if (a.st.z == SkyPortalSurface || a.vtinfo.x < 0 || any(a.vtinfo.zw <= 0)) return;
	const STriVertex b = BTriVertex[index + 1], c = BTriVertex[index + 2];
	const float2 uv = a.st.xy + (b.st.xy - a.st.xy) * attrib.bary.x + (c.st.xy - a.st.xy) * attrib.bary.y;
	const float coverage = a.st.z == FurCardSurface ? FurCoverage(a, b, c, uv) :
		MegaTexture.Load(int3(a.vtinfo.xy + frac(uv) * a.vtinfo.zw, 0)).a;
	if (coverage < 0.5) IgnoreHit();
}

[shader( "anyhit" )]
void InteractionAnyHit( inout HitInfo payload, Attributes attrib )
{
	uint vertId = BInstanceProperties[InstanceID()].startVertex + ( 3 * PrimitiveIndex() );

	STriVertex first = BTriVertex[vertId];
	if (payload.worldNormal.w == CoatTransmissionRay && first.st.z != FurCardSurface) {
		IgnoreHit();
		return;
	}
	if (first.st.z == SkyPortalSurface) return;
	if (first.st.z == FurCardSurface) {
		if (payload.worldNormal.w == UndercoatRay) { IgnoreHit(); return; }
		STriVertex b = BTriVertex[vertId+1], c = BTriVertex[vertId+2];
		float2 uv = first.st.xy + (b.st.xy-first.st.xy)*attrib.bary.x + (c.st.xy-first.st.xy)*attrib.bary.y;
		float coverage = FurCoverage(first,b,c,uv);
		if (payload.worldNormal.w == CoatTransmissionRay) {
			payload.lightColor.x *= 1.0-coverage;
			if (payload.lightColor.x < .015) { AcceptHitAndEndSearch(); return; }
			IgnoreHit();
			return;
		}
		// World actors use filtered cutouts, including at the scale of a distant rat.
		// The separate near-camera coat pass composites continuous coverage itself.
		float cutoff = payload.worldNormal.w >= ViewModelRay ? .035 : .42;
		if (coverage < cutoff) { IgnoreHit(); return; }
		return;
	}

	float u, v;
	float2 result;
	result = CalcUV( vertId, attrib );
	u = result.x;
	v = result.y;

	float4 megaColor = MegaTexture.Load( int3( u * 16384, v * 16384, 0 ) ); //normalize(BTriVertex[vertId + 0].vertex) * 4;
	if (frac(first.st.z) == 0.625) {
		if (megaColor.a < 0.5) IgnoreHit();
		return;
	}
	// Photo-derived view models carry small quantisation errors in solid texels
	// (Bob's eyes are 251..254). Accumulating each near-opaque intersection
	// as a translucent layer washes them out and reveals the surface behind.
	if (payload.worldNormal.w >= ViewModelRay && megaColor.a >= 250.5 / 255.0)
		return;
	if( megaColor.w != 1 )
	{
		payload.colorAndDistance += float4( megaColor.xyz, 1.0 ) * megaColor.w;
		IgnoreHit();
		return;
	}

	// Let traversal find the closest opaque intersection.
}
