// KvantGrass assets by Keijiro Takahashi, distributed under the MIT license.
// Attribution and license are shipped beside the mesh and texture.
namespace {

constexpr int grassWindPhases = 4;
constexpr int grassBladeLimit = 32000;
constexpr float grassSpacing = 10.5f;
constexpr char grassTexturePath[] = "models/oe2/kvantgrass/Lines.png";
constexpr char grassMeshPath[] = "models/oe2/kvantgrass/blades.mesh";

std::vector<DxrtGrassBatch> grassBatches;

enum class GrassCoverage { None, Full, LowerGreen, UpperGreen };

GrassCoverage GetGrassCoverage(const char* textureName)
{
    if (!Q_stricmp(textureName, "FLAT12.png")) return GrassCoverage::Full;
    if (!Q_stricmp(textureName, "FLAT14.png")) return GrassCoverage::LowerGreen;
    if (!Q_stricmp(textureName, "FLAT15.png")) return GrassCoverage::UpperGreen;
    return GrassCoverage::None;
}

float GrassRandom(uint32_t& seed)
{
    seed = seed * 1664525u + 1013904223u;
    return float(seed >> 8) * (1.0f / 16777216.0f);
}

struct GrassBladeVertex {
    float x, y, height, u, v;
};

class GrassBuilder {
public:
    void AddFloorTriangle(const dxrtId4Vertex_t& a, const dxrtId4Vertex_t& b,
                          const dxrtId4Vertex_t& c, GrassCoverage coverage, bool autumn)
    {
        if (coverage == GrassCoverage::None || a.normal[2] < 0.95f ||
            std::fabs(a.xyz[2] - b.xyz[2]) > 0.01f || std::fabs(a.xyz[2] - c.xyz[2]) > 0.01f)
            return;
        const float ax = a.xyz[0], ay = a.xyz[1];
        const float bx = b.xyz[0] - ax, by = b.xyz[1] - ay;
        const float cx = c.xyz[0] - ax, cy = c.xyz[1] - ay;
        const float det = bx * cy - by * cx;
        if (std::fabs(det) < 0.001f || bladeCount >= grassBladeLimit) return;
        for (const auto* v : {&a, &b, &c})
            if (!(std::fabs(v->xyz[0]) < 100000.0f && std::fabs(v->xyz[1]) < 100000.0f &&
                  std::fabs(v->xyz[2]) < 100000.0f)) return;
        const int x0 = int(std::floor((std::min)({a.xyz[0], b.xyz[0], c.xyz[0]}) / grassSpacing));
        const int x1 = int(std::floor((std::max)({a.xyz[0], b.xyz[0], c.xyz[0]}) / grassSpacing));
        const int y0 = int(std::floor((std::min)({a.xyz[1], b.xyz[1], c.xyz[1]}) / grassSpacing));
        const int y1 = int(std::floor((std::max)({a.xyz[1], b.xyz[1], c.xyz[1]}) / grassSpacing));
        if ((x1 - x0 + 1) * (y1 - y0 + 1) > 65536) return;
        if (!attempted) Load();
        if (!ready) return;

        const float floorZ = a.xyz[2];
        for (int gy = y0; gy <= y1 && bladeCount < grassBladeLimit; ++gy) {
            for (int gx = x0; gx <= x1 && bladeCount < grassBladeLimit; ++gx) {
                uint32_t seed = uint32_t(gx) * 747796405u ^ uint32_t(gy) * 2891336453u ^
                    uint32_t(int(floorZ)) * 1597334677u;
                seed ^= seed >> 16;
                const float x = (gx + 0.10f + 0.8f * GrassRandom(seed)) * grassSpacing;
                const float y = (gy + 0.10f + 0.8f * GrassRandom(seed)) * grassSpacing;
                const float u = ((x - ax) * cy - (y - ay) * cx) / det;
                const float v = (bx * (y - ay) - by * (x - ax)) / det;
                if (u < 0 || v < 0 || u + v >= 1) continue;
                const float texV = a.st[1] + u * (b.st[1] - a.st[1]) + v * (c.st[1] - a.st[1]);
                const float tileV = texV - std::floor(texV);
                float edgeScale = 1;
                // FLAT14 is green below the horizontal join, FLAT15 above it.
                if (coverage != GrassCoverage::Full) {
                    const float greenDepth = coverage == GrassCoverage::LowerGreen ? tileV - 0.53f : 0.47f - tileV;
                    if (greenDepth <= 0) continue;
                    edgeScale = 0.65f + 0.35f * std::clamp(greenDepth * 10, 0.0f, 1.0f);
                }
                AddBlade(x, y, floorZ, edgeScale, seed, autumn);
            }
        }
    }

    void Finish()
    {
        for (auto& [key, vertices] : batches) {
            auto* mesh = new dxrMesh_t();
            mesh->startSceneVertex = int(sceneVertexes.size());
            mesh->numSceneVertexes = int(vertices.size());
            mesh->alphaSurface = qfalse;
            sceneVertexes.insert(sceneVertexes.end(), vertices.begin(), vertices.end());
            dxrMeshList.push_back(mesh);
            grassBatches.push_back({mesh, key.first, key.second * 1.5707963268f});
        }
        if (bladeCount)
            ri.Printf(PRINT_ALL, "DXRT: KvantGrass %d blades in %d wind batches\n", bladeCount, int(grassBatches.size()));
    }

private:
    void Load()
    {
        attempted = true;
        void* data = nullptr;
        const int length = FS_ReadFile(grassMeshPath, &data);
        if (length <= 0 || length > 32768 || !data) {
            if (data) FS_FreeFile(data);
            return;
        }
        std::istringstream input(std::string(static_cast<const char*>(data), length));
        FS_FreeFile(data);
        std::string version;
        int count = 0;
        if (!(input >> version >> count) || version != "KvantGrass1" || count != 2) return;
        for (auto& blade : blades) {
            int vertices = 0;
            if (!(input >> vertices) || vertices <= 0 || vertices > 96 || vertices % 3) return;
            blade.resize(vertices);
            for (auto& v : blade)
                if (!(input >> v.x >> v.y >> v.height >> v.u >> v.v) ||
                    !(std::fabs(v.x) <= 1 && std::fabs(v.y) <= 1 && v.height >= 0 && v.height <= 1 &&
                      v.u >= 0 && v.u <= 1 && v.v >= 0 && v.v <= 1)) return;
        }
        DXRT_RegisterWorldTexture(grassTexturePath, grassTexturePath);
        GL_FindMegaTile(grassTexturePath, tile[0], tile[1], tile[2], tile[3]);
        ready = tile[2] > 0 && tile[3] > 0;
    }

    void AddBlade(float x, float y, float floorZ, float edgeScale, uint32_t seed, bool autumn)
    {
        const int phase = int(std::floor((x + 0.65f * y) / 48.0f)) & (grassWindPhases - 1);
        const auto key = std::make_pair(floorZ, phase);
        if (batches.size() >= DXRT_MAX_GRASS_BATCHES && batches.find(key) == batches.end()) return;
        auto& out = batches[key];
        const auto& blade = blades[GrassRandom(seed) < 0.5f ? 0 : 1];
        const float angle = GrassRandom(seed) * 6.2831853072f;
        const float sn = std::sin(angle), cs = std::cos(angle);
        const float patch = .5f + .25f * (std::sin(.042f*x + .018f*y) + std::sin(.072f*y - .025f*x));
        const float height = (5.f + 4.5f * GrassRandom(seed) + 3.f * patch) * edgeScale;
        const float width = height * (1.15f + .75f * GrassRandom(seed));
        const float tint = .65f * GrassRandom(seed) + .35f * (1.f - patch);
        const float curve = height * (.11f + .32f * GrassRandom(seed));

        for (size_t i = 0; i < blade.size(); i += 3) {
            dxrVertex_t tri[3]{};
            for (int k = 0; k < 3; ++k) {
                const auto& p = blade[i + k];
                auto& dst = tri[k];
                const float bend = curve * p.height * p.height;
                VectorSet(dst.xyz, x + (p.x * cs - p.y * sn) * width - sn * bend,
                    y + (p.x * sn + p.y * cs) * width + cs * bend, p.height * height + 0.015f);
                VectorSet(dst.st, p.u, p.v, -7.0f);
                dst.tangent[0] = tint;
                dst.tangent[2] = autumn ? 1.f : 0.f;
                dst.tangent[1] = p.height;
                memcpy(dst.vtinfo, tile, sizeof(tile));
            }
            vec3_t ab, ac, normal;
            VectorSubtract(tri[1].xyz, tri[0].xyz, ab);
            VectorSubtract(tri[2].xyz, tri[0].xyz, ac);
            CrossProduct(ab, ac, normal);
            if (VectorNormalize(normal) == 0) continue;
            for (auto& dst : tri) {
                VectorCopy(normal, dst.normal);
                out.push_back(dst);
            }
        }
        ++bladeCount;
    }

    bool attempted = false, ready = false;
    int bladeCount = 0;
    float tile[4]{};
    std::array<std::vector<GrassBladeVertex>, 2> blades;
    std::map<std::pair<float, int>, std::vector<dxrVertex_t>> batches;
};

} // namespace

const std::vector<DxrtGrassBatch>& DXRT_GrassBatches()
{
    return grassBatches;
}
