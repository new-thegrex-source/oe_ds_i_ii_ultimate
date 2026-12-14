// Hit information, aka ray payload
// This sample only carries a shading color and hit distance.
// Note that the payload should be kept as small as possible,
// and that its size must be declared in the corresponding
// D3D12_RAYTRACING_SHADER_CONFIG pipeline subobjet.
struct HitInfo
{
	float4 colorAndDistance;
	float4 lightColor;
	float4 worldOrigin;
	float4 worldNormal;
};

// View-model passes use worldNormal.w on the way into a hit. They all share
// the same instance mask; actual solid geometry supplies their depth limit.
static const float ViewModelRay = 2;
static const float UndercoatRay = 3;
static const float CoatTransmissionRay = 4;
static const float FurCardSurface = -7.875;
static const float SkyPortalSurface = -10;

// Attributes output by the raytracing when hitting a surface,
// here the barycentric coordinates
struct Attributes
{
	float2 bary;
};

struct ShadowHitInfo
{
	bool isHit;
	float4 vertinfo;
	uint vertexBase;
	uint instance;
	float2 baryUV;
};

struct SkyVisibilityHit { bool visible; };

struct SecondHitInfo
{
	float4 payload_color;
	float4 payload_vert_info;
};

struct STriVertex
{
	float3 vertex;
	float3 st;
	float3 normal;
	float4 vtinfo;
	float4 tangent;
	float4 binormal;
	float4 materialTile;
};

struct SInstanceProperties
{
	int startVertex;
	int forestPalette;
};
