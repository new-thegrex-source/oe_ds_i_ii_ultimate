cbuffer CameraParams : register(b0)
{
    float4 timeViewOrg : packoffset(c0);
    float4 skyInfo : packoffset(c1);
    float4 fogInfo : packoffset(c2);
    float4 id4Lighting : packoffset(c3);
    float4x4 projection : packoffset(c4);
    float4x4 viewI : packoffset(c8);
    float4x4 projectionI : packoffset(c12);
    float4x4 previousViewProjection : packoffset(c16);
    float4x4 currentViewProjection : packoffset(c20);
    float4 frameSampling : packoffset(c24);
    float4 historyFlags : packoffset(c25);
    float sceneExposure : packoffset(c26);
    float4 skyLightDirection : packoffset(c28); // Towards emitter; w = tangent of its angular radius.
    float4 skyLightColor : packoffset(c29);     // Linear RGB irradiance and master strength.
    float2 skyLightAtlasOrigin : packoffset(c30);
    float spriteSkyCount : packoffset(c30.z);
    float brazierCount : packoffset(c30.w);
    float fireTime : packoffset(c31.x);
    float sceneLightCount : packoffset(c31.y);
    float4 braziers[32] : packoffset(c32);
};
