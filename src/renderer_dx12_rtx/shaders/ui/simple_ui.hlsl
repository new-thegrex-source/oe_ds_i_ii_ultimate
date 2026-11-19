cbuffer UniformBlock0 :
register( b0 )
{
	float4x4 mvp;
};

struct VSOutput
{
	float4 Position : SV_POSITION;
	noperspective float3 TexCoord : TEXCOORD; /* (s/w, t/w, 1/w) for perspective-correct sampling */
	float4 Color : COLOR; /* rgb = modulate, a = alphaTest threshold (GE128=~0.5, else 0) */
};

VSOutput VSMain( float4 Position : POSITION, float3 TexCoord : TEXCOORD0, float4 Color : COLOR )
{
	VSOutput result;
	result.Position = mul( mvp, Position );
	result.TexCoord = TexCoord;
	result.Color = Color;
	return result;
}

Texture2D uTex0 : register( t1 );
SamplerState uSampler0 : register( s2 );

float4 PSMain( VSOutput input ) : SV_TARGET
{
	float invw = max(input.TexCoord.z, 1e-6);
	float2 uv = input.TexCoord.xy / invw;
	float4 albedo = uTex0.Sample( uSampler0, uv );
	clip(albedo.a - input.Color.a);
	albedo.xyz = albedo.xyz * input.Color.xyz;
	return albedo;
}