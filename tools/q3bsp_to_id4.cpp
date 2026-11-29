#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
struct Lump { int32_t offset, size; };
struct Header { char magic[4]; int32_t version; Lump lumps[17]; };
struct Shader { char name[64]; int32_t surfaceFlags, contentFlags; };
struct Plane { float normal[3], distance; };
struct Brush { int32_t first, count, shader; };
struct Side { int32_t plane, shader; };
struct Model { float bounds[6]; int32_t firstSurface, surfaces, firstBrush, brushes; };
struct Vertex { float xyz[3], uv[2], lightmap[2], normal[3]; uint8_t color[4]; };
struct Surface {
    int32_t shader, fog, type, firstVertex, vertices, firstIndex, indexes;
    int32_t lightmap[5];
    float lightmapVectors[12];
    int32_t width, height;
};
static_assert(sizeof(Header) == 144 && sizeof(Vertex) == 44 && sizeof(Surface) == 104);
struct Mesh {
    std::string material;
    std::vector<Vertex> vertices;
    std::vector<int32_t> indexes;
};
struct Patch { std::string material; int width, height; std::vector<Vertex> points; };

void require(bool condition, const char* error) {
    if (!condition) throw std::runtime_error(error);
}

bool range(int32_t start, int32_t count, size_t size) {
    return start >= 0 && count >= 0 && uint64_t(start) + count <= size;
}

template<class T> std::vector<T> readLump(const std::vector<char>& bytes, Lump lump) {
    require(range(lump.offset, lump.size, bytes.size()) && size_t(lump.size) % sizeof(T) == 0,
            "Invalid BSP lump");
    std::vector<T> result(size_t(lump.size) / sizeof(T));
    if (lump.size) std::memcpy(result.data(), bytes.data() + lump.offset, lump.size);
    return result;
}

std::string material(const std::vector<Shader>& shaders, int32_t index) {
    require(range(index, 1, shaders.size()), "Invalid shader index");
    const auto& name = shaders[index].name;
    std::string result(name, std::find(name, name + sizeof(name), '\0'));
    require(!result.empty() && result.find_first_of("\"\r\n\\") == std::string::npos, "Invalid material name");
    return result;
}

void checkVertex(const Vertex& v) {
    for (auto x : v.xyz) require(std::isfinite(x), "Invalid vertex position");
    for (auto x : v.uv) require(std::isfinite(x), "Invalid vertex UV");
    for (auto x : v.normal) require(std::isfinite(x), "Invalid vertex normal");
}

void writeVertex(std::ostream& out, const Vertex& v, bool normal) {
    out << "( " << v.xyz[0] << ' ' << v.xyz[1] << ' ' << v.xyz[2] << ' ' << v.uv[0] << ' ' << v.uv[1];
    if (normal) out << ' ' << v.normal[0] << ' ' << v.normal[1] << ' ' << v.normal[2];
    out << " ) ";
}

Vertex bezier(const Patch& p, int x, int y, float u, float v) {
    const float a[] = {(1-u)*(1-u), 2*u*(1-u), u*u};
    const float b[] = {(1-v)*(1-v), 2*v*(1-v), v*v};
    Vertex result{};
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            const Vertex& point = p.points[(y+j)*p.width+x+i];
            const float weight = a[i]*b[j];
            for (int k = 0; k < 3; ++k) {
                result.xyz[k] += weight*point.xyz[k];
                result.normal[k] += weight*point.normal[k];
            }
            for (int k = 0; k < 2; ++k) result.uv[k] += weight*point.uv[k];
        }
    const float length = std::hypot(result.normal[0], result.normal[1], result.normal[2]);
    if (length > 0) for (float& component : result.normal) component /= length;
    return result;
}

Mesh tessellate(const Patch& p) {
    constexpr int steps = 8;
    Mesh mesh{p.material};
    for (int y = 0; y + 2 < p.height; y += 2)
        for (int x = 0; x + 2 < p.width; x += 2) {
            const auto base = static_cast<int32_t>(mesh.vertices.size());
            for (int j = 0; j <= steps; ++j)
                for (int i = 0; i <= steps; ++i)
                    mesh.vertices.push_back(bezier(p, x, y, float(i)/steps, float(j)/steps));
            for (int j = 0; j < steps; ++j)
                for (int i = 0; i < steps; ++i) {
                    const int a = base + j*(steps+1) + i;
                    const int b = a + steps + 1;
                    mesh.indexes.insert(mesh.indexes.end(), {a,b,a+1,a+1,b,b+1});
                }
        }
    return mesh;
}

// Entity lump contains only quoted key/value pairs inside braces.
void writeEntities(std::ostream& out, const std::vector<char>& bytes) {
    const std::string input(bytes.begin(), bytes.end());
    size_t pos = 0;
    auto space = [&] {
        while (pos < input.size() && std::isspace(static_cast<unsigned char>(input[pos]))) ++pos;
    };
    auto quoted = [&] {
        space();
        require(pos < input.size() && input[pos++] == '"', "Malformed BSP entity");
        const size_t begin = pos;
        pos = input.find('"', begin);
        require(pos != std::string::npos, "Unterminated BSP entity string");
        return input.substr(begin, pos++ - begin);
    };
    for (;;) {
        space();
        if (pos == input.size() || input[pos] == '\0') break;
        require(input[pos++] == '{', "Malformed BSP entity block");
        std::string type;
        std::vector<std::pair<std::string,std::string>> values;
        for (;;) {
            space();
            require(pos < input.size(), "Unterminated BSP entity block");
            if (input[pos] == '}') { ++pos; break; }
            auto key = quoted();
            auto value = quoted();
            if (key == "classname") type = value;
            if (key == "origin" || key == "angle" || key == "light" ||
                key == "light_radius" || key == "_color") values.emplace_back(key, value);
        }
        if (type == "info_player_deathmatch") type = "info_player_start";
        if (type != "info_player_start" && type != "light") continue;
        out << "{\n\"classname\" \"" << type << "\"\n";
        for (const auto& pair : values) {
            std::string value = pair.second;
            for (char& c : value) if (c == '\\' || c == '\n' || c == '\r') c = ' ';
            out << '"' << pair.first << "\" \"" << value << "\"\n";
        }
        out << "}\n";
    }
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 3) {
            std::cerr << "Usage: q3bsp_to_id4.exe input.bsp output-directory\n";
            return 2;
        }
        const fs::path input(argv[1]), directory(argv[2]);
        std::ifstream file(input, std::ios::binary | std::ios::ate);
        const auto length = file.tellg();
        require(length >= static_cast<std::streamoff>(sizeof(Header)) && length <= 512LL*1024*1024, "Cannot read BSP or invalid file size");
        std::vector<char> bytes(static_cast<size_t>(length));
        file.seekg(0);
        require(bool(file.read(bytes.data(), length)), "Could not read complete BSP");
        Header header{};
        std::memcpy(&header, bytes.data(), sizeof(header));
        require(std::memcmp(header.magic, "IBSP", 4) == 0 && header.version == 46,
                "Expected Quake 3 IBSP version 46");

        const auto entities = readLump<char>(bytes, header.lumps[0]);
        const auto shaders = readLump<Shader>(bytes, header.lumps[1]);
        const auto planes = readLump<Plane>(bytes, header.lumps[2]);
        const auto models = readLump<Model>(bytes, header.lumps[7]);
        const auto brushes = readLump<Brush>(bytes, header.lumps[8]);
        const auto sides = readLump<Side>(bytes, header.lumps[9]);
        const auto vertices = readLump<Vertex>(bytes, header.lumps[10]);
        const auto indexes = readLump<int32_t>(bytes, header.lumps[11]);
        const auto surfaces = readLump<Surface>(bytes, header.lumps[13]);
        require(!models.empty(), "Missing BSP world model");
        const Model& world = models.front();
        require(range(world.firstSurface, world.surfaces, surfaces.size()) &&
                range(world.firstBrush, world.brushes, brushes.size()), "Invalid world model ranges");

        std::vector<Mesh> meshes;
        std::vector<Patch> patches;
        size_t triangleCount = 0, soupCount = 0;
        for (int n = 0; n < world.surfaces; ++n) {
            const auto& surface = surfaces[world.firstSurface+n];
            if (surface.type != 1 && surface.type != 2 && surface.type != 3) continue;
            require(range(surface.firstVertex, surface.vertices, vertices.size()), "Invalid surface vertex range");
            const auto begin = vertices.begin()+surface.firstVertex;
            const auto end = begin+surface.vertices;
            for (auto it = begin; it != end; ++it) checkVertex(*it);
            const auto texture = material(shaders, surface.shader);
            if (surface.type == 2) {
                require(surface.width >= 3 && surface.width <= 129 && (surface.width & 1) &&
                        surface.height >= 3 && surface.height <= 129 && (surface.height & 1) &&
                        surface.width*surface.height == surface.vertices, "Invalid patch control grid");
                patches.push_back({texture, surface.width, surface.height, {begin,end}});
                meshes.push_back(tessellate(patches.back()));
            } else {
                require(range(surface.firstIndex, surface.indexes, indexes.size()) &&
                        surface.indexes % 3 == 0, "Invalid triangle index range");
                if (!surface.indexes) continue;
                const auto first = indexes.begin()+surface.firstIndex;
                Mesh mesh{texture, {begin,end}, {first,first+surface.indexes}};
                for (auto index : mesh.indexes)
                    require(range(index, 1, mesh.vertices.size()), "Triangle index outside its surface");
                meshes.push_back(std::move(mesh));
                if (surface.type == 3) ++soupCount;
            }
            triangleCount += meshes.back().indexes.size()/3;
            require(triangleCount <= 4000000 && meshes.size() <= 262144, "Output exceeds renderer limits");
        }
        require(triangleCount > 0, "World contains no renderable triangles");

        fs::create_directories(directory);
        const fs::path base = directory/input.stem();
        fs::path mapPath = base, procPath = base;
        mapPath += L".map";
        procPath += L".proc";
        require(!fs::exists(mapPath) && !fs::exists(procPath), "Output already exists. Choose another directory.");
        std::ofstream map(mapPath), proc(procPath);
        require(map && proc, "Could not open output files");
        map.imbue(std::locale::classic());
        proc.imbue(std::locale::classic());
        map << std::setprecision(9) << "Version 2\n{\n\"classname\" \"worldspawn\"\n";
        for (int i = 0; i < world.brushes; ++i) {
            const auto& brush = brushes[world.firstBrush+i];
            require(range(brush.first, brush.count, sides.size()), "Invalid brush side range");
            if (brush.count < 4) continue;
            map << "{\nbrushDef3\n{\n";
            for (int j = 0; j < brush.count; ++j) {
                const auto& side = sides[brush.first+j];
                require(range(side.plane, 1, planes.size()), "Invalid brush plane index");
                const auto& p = planes[side.plane];
                require(std::isfinite(p.distance) && std::isfinite(p.normal[0]) &&
                        std::isfinite(p.normal[1]) && std::isfinite(p.normal[2]), "Invalid brush plane");
                map << "( " << p.normal[0] << ' ' << p.normal[1] << ' ' << p.normal[2] << ' ' << -p.distance
                    << " ) ( ( 0.015625 0 0 ) ( 0 0.015625 0 ) ) \"" << material(shaders, side.shader) << "\" 0 0 0\n";
            }
            map << "}\n}\n";
        }
        for (const auto& patch : patches) {
            map << "{\npatchDef2\n{\n\"" << patch.material << "\"\n( "
                << patch.width << ' ' << patch.height << " 0 0 0 )\n(\n";
            for (int x = 0; x < patch.width; ++x) {
                map << "( ";
                for (int y = 0; y < patch.height; ++y)
                    writeVertex(map, patch.points[y*patch.width+x], false);
                map << ")\n";
            }
            map << ")\n}\n}\n";
        }
        map << "}\n";
        writeEntities(map, entities);

        proc << std::setprecision(9) << "mapProcFile003\nmodel { \"_area0\" " << meshes.size() << '\n';
        for (const auto& mesh : meshes) {
            proc << "{ \"" << mesh.material << "\" " << mesh.vertices.size() << ' ' << mesh.indexes.size() << '\n';
            for (const auto& v : mesh.vertices) { writeVertex(proc, v, true); proc << '\n'; }
            for (size_t i = 0; i < mesh.indexes.size(); i += 3)
                proc << mesh.indexes[i] << ' ' << mesh.indexes[i+1] << ' ' << mesh.indexes[i+2] << '\n';
            proc << "}\n";
        }
        proc << "}\ninterAreaPortals { 1 0 }\nnodes { 0 }\n";
        map.close();
        proc.close();
        require(map && proc, "Write failed");
        std::cout << "Converted " << triangleCount << " world triangles and " << patches.size() << " patches.\n";
        if (soupCount) std::cout << soupCount << " triangle-soup surfaces are included in .proc only.\n";
        if (models.size() > 1) std::cout << models.size()-1 << " inline models were skipped.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Conversion failed: " << e.what() << '\n';
        return 1;
    }
}

