cbuffer UniformBlock0 :
register( b0 )
{
	float4x4 mvp;
};

struct VSOutput
{
	float4 Position : SV_POSITION;
	noperspective float3 TexCoord : TEXCOORD; /* (s/w, t/w, 1/w) for perspective-correct sampling */
	float2 reliefLight : TEXCOORD1;
    nointerpolation float3 reliefView : TEXCOORD2;
	float4 Color : COLOR; /* rgb = modulate, a = alphaTest threshold (GE128=~0.5, else 0) */
};

VSOutput VSMain( float4 Position : POSITION, float3 TexCoord : TEXCOORD0, float4 Color : COLOR, float3 reliefView : TEXCOORD1 )
{
	VSOutput result;
	result.reliefLight = Position.zw;
    result.reliefView = reliefView;
	result.Position = mul( mvp, TexCoord.z < 0 ? float4(Position.xy,0,1) : Position );
	result.TexCoord = TexCoord;
	result.Color = Color;
	return result;
}

Texture2D uTex0 : register( t1 );
SamplerState uSampler0 : register( s2 );
Texture2D<float> modelDepthTexture : register(t3);

float4 PSMain( VSOutput input ) : SV_TARGET
{
	float invw = max(abs(input.TexCoord.z), 1e-6);
    if (input.reliefView.z > 0.5) {
        const float modelDepth = modelDepthTexture.Load(int3(int2(input.Position.xy),0));
        if (modelDepth > 0) clip(modelDepth + 0.25 - (1.0 / invw));
    }
	float2 uv = input.TexCoord.xy / invw;
	float shade = 1;
    float originalAlpha = -1;
    if (input.TexCoord.z < 0) {
        uint w,h;
        uTex0.GetDimensions(w,h);
        float2 pixel = 1.0 / float2(w,h);
        uv = clamp(float2(uv.x*0.5,uv.y), pixel*0.5, float2(0.5,1)-pixel*0.5);
        const float2 originalUV = uv;
        float2 heightStart = uv + float2(0.5,0);
        float2 lo = float2(0.5,0)+pixel*0.5, hi = 1-pixel*0.5;
        float2 viewStep = input.reliefView.xy * float2(0.5,1);
        if (dot(viewStep,viewStep) > 1e-7) {
            const int steps = 12;
            float previous = 1;
            float depth = 0;
            [loop] for (int i=0; i<=steps; ++i) {
                depth = float(i)/steps;
                float height = uTex0.SampleLevel(uSampler0,clamp(heightStart+viewStep*depth,lo,hi),0).r;
                float gap = 1-height-depth;
                if (gap <= 0) {
                    if (i > 0) depth -= saturate(-gap / max(previous-gap,1e-5))/steps;
                    break;
                }
                previous = gap;
            }
            const float2 candidate = clamp(originalUV + viewStep*depth, pixel*0.5, float2(0.5,1)-pixel*0.5);
            // Preserve the authored cutout. Do not pull transparent texels
            // into a solid edge when the parallax sample crosses its silhouette.
            originalAlpha = uTex0.Sample(uSampler0, originalUV).a;
            const float displacedAlpha = uTex0.Sample(uSampler0, candidate).a;
            uv = lerp(originalUV, candidate, smoothstep(0.51,0.85,displacedAlpha));
        }
        float2 huv = uv + float2(0.5,0);
        float2 stepUV = float2(0.002,0.004);
        float dx = uTex0.SampleLevel(uSampler0,clamp(huv+float2(stepUV.x,0),lo,hi),0).r
                 - uTex0.SampleLevel(uSampler0,clamp(huv-float2(stepUV.x,0),lo,hi),0).r;
        float dy = uTex0.SampleLevel(uSampler0,clamp(huv+float2(0,stepUV.y),lo,hi),0).r
                 - uTex0.SampleLevel(uSampler0,clamp(huv-float2(0,stepUV.y),lo,hi),0).r;
        float3 normal = normalize(float3(-float2(dx,dy)*6,1));
        shade = clamp(0.48 + 0.52*normal.z + dot(normal.xy,input.reliefLight),0.35,1.5);
    }
    float4 albedo = uTex0.Sample( uSampler0, uv );
    if (originalAlpha >= 0) albedo.a = originalAlpha;
    if (input.Color.a > 1.0) {
        clip(albedo.a - (input.Color.a - 1.0));
        float3 linearColor = pow(saturate(albedo.rgb), 2.2) * input.Color.rgb * shade;
        float luminance = dot(linearColor, float3(0.2126, 0.7152, 0.0722));
        // The ray-traced world uses this same tone curve and composite exposure.
        albedo.rgb = 3.5 * pow(saturate(linearColor / (1.0 + luminance)), 1.0 / 2.2);
    } else {
        if (input.Color.a < 0) albedo.a *= saturate(-input.Color.a - 1.0);
        else clip(albedo.a - input.Color.a);
        albedo.rgb *= input.Color.rgb * shade;
    }
	return albedo;
}