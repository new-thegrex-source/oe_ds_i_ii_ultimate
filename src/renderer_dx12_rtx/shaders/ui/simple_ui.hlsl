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
    noperspective float2 skyUV : TEXCOORD3;
	float4 Color : COLOR; /* rgb = modulate, a = alphaTest threshold (GE128=~0.5, else 0) */
};

VSOutput VSMain( float4 Position : POSITION, float3 TexCoord : TEXCOORD0, float4 Color : COLOR, float3 reliefView : TEXCOORD1, float2 skyUV : TEXCOORD2 )
{
	VSOutput result;
	result.reliefLight = Position.zw;
    result.reliefView = reliefView;
    result.skyUV = skyUV;
	result.Position = mul( mvp, TexCoord.z < 0 ? float4(Position.xy,0,1) : Position );
	result.TexCoord = TexCoord;
	result.Color = Color;
	return result;
}

Texture2D uTex0 : register( t1 );
SamplerState uSampler0 : register( s2 );
Texture2D<float> modelDepthTexture : register(t3);
Texture2D<float4> spriteSkyTexture : register(t4);

float4 PSMain( VSOutput input ) : SV_TARGET
{
	float invw = max(abs(input.TexCoord.z), 1e-6);
    const uint materialFlags = (uint)input.reliefView.z;
    const bool pbr = (materialFlags & 2) != 0;
    if ((materialFlags & 1) != 0) {
        const float modelDepth = modelDepthTexture.Load(int3(int2(input.Position.xy),0));
        if (modelDepth > 0) clip(modelDepth + 0.25 - (1.0 / invw));
    }
	float2 uv = input.TexCoord.xy / invw;
	float shade = 1;
    float originalAlpha = -1;
    float4 material = float4(1, 0, 0, 1);
    float3 surfaceNormal = float3(0, 0, 1);
    float emission = 0;
    if ((materialFlags & 4) != 0) {
        uint w, h;
        uTex0.GetDimensions(w, h);
        const float2 inset = 0.5 / float2(w, h);
        uv = clamp(uv * float2(0.5, 1), inset, float2(0.5, 1) - inset);
        emission = uTex0.SampleLevel(uSampler0, uv + float2(0.5, 0), 0).r;
    } else if (pbr) {
        uint w,h;
        uTex0.GetDimensions(w,h);
        const float2 pixel = 1.0 / float2(w,h);
        const float2 propsOrigin = float2(0.5,0);
        const float2 normalOrigin = float2(0.5,0.5);
        const float2 tile = float2(0.5,0.5);
        const float2 inset = 0.5 * pixel / tile;
        float2 bandUV = clamp(frac(uv), inset, 1 - inset);
        const float2 viewXY = input.reliefView.xy;
        const float viewZ = sqrt(saturate(1 - dot(viewXY, viewXY)));
        const float height = uTex0.SampleLevel(uSampler0, normalOrigin + tile * bandUV, 0).a;
        const float displacement = (height - 0.5) * 0.025 * smoothstep(0.08, 0.4, viewZ);
        bandUV = clamp(bandUV + viewXY * displacement / max(viewZ, 0.25), inset, 1 - inset);
        material = uTex0.Sample(uSampler0, propsOrigin + tile * bandUV);
        surfaceNormal = normalize(uTex0.Sample(uSampler0, normalOrigin + tile * bandUV).rgb * 2 - 1);
        uv = bandUV * float2(0.5,1);
    } else if (input.TexCoord.z < 0) {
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
    const uint zone = materialFlags >> 3;
    if (zone != 0) {
        float foliage = smoothstep(.0, .13, albedo.g - min(albedo.r, albedo.b)) * smoothstep(-.04, .045, albedo.g-albedo.r);
        float3 pigment = zone == 1 ? float3(.97,.36,1.22) : float3(1.24,.72,.24);
        albedo.rgb = lerp(albedo.rgb, pigment * albedo.g + albedo.b * .14, foliage);
    }
    if (originalAlpha >= 0) albedo.a = originalAlpha;
    float3 sky = 0;
    if (input.skyUV.x > 0) sky = spriteSkyTexture.SampleLevel(uSampler0, input.skyUV / invw, 0).rgb;
    if (input.Color.a > 1.0) {
        clip(albedo.a - (input.Color.a - 1.0));
        float3 baseColor = pow(saturate(albedo.rgb), 2.2);
        float3 linearColor = baseColor * input.Color.rgb * shade;
        if (pbr) {
            float2 lightXY = input.reliefLight;
            float2 viewXY = input.reliefView.xy;
            float3 L = float3(lightXY, sqrt(saturate(1 - dot(lightXY, lightXY))));
            float3 V = float3(viewXY, sqrt(saturate(1 - dot(viewXY, viewXY))));
            float3 H = normalize(L + V + float3(0,0,1e-4));
            float gloss = pow(saturate(dot(surfaceNormal, H)), lerp(128, 5, material.r));
            float roughness = material.r;
            float metal = material.g;
            float3 f0 = lerp(0.12 * material.b, baseColor * material.b, metal);
            float3 direct = max(input.Color.rgb - 0.10, 0);
            float diffuse = lerp(0.38, 1.1, saturate(dot(surfaceNormal, L)));
            linearColor = baseColor * lerp(0.72, 1, material.a) *
                (input.Color.rgb - direct + direct * diffuse * (1 - 0.55 * metal))
                + direct * f0 * gloss * diffuse * lerp(2.1, 0.35, roughness);
        }
        linearColor += baseColor * sky * shade * (pbr ? 1 - 0.55 * material.g : 1);
        float luminance = dot(linearColor, float3(0.2126, 0.7152, 0.0722));
        // The ray-traced world uses this same tone curve and composite exposure.
        albedo.rgb = 3.5 * pow(saturate(linearColor / (1.0 + luminance)), 1.0 / 2.2);
    } else {
        if (input.Color.a < 0) albedo.a *= saturate(-input.Color.a - 1.0);
        else clip(albedo.a - input.Color.a);
        const float3 modulation = lerp(input.Color.rgb * shade, float3(1.15, 1.15, 1.15), emission);
        // Authored maps can draw sprites with the legacy modulation curve.
        // Add visible sky energy in linear light under that same exposure.
        if (any(sky > 0))
            albedo.rgb *= pow(pow(max(modulation, 0), 2.2) + pow(3.5, 2.2) * sky * shade, 1.0 / 2.2);
        else albedo.rgb *= modulation;
    }
	return albedo;
}
