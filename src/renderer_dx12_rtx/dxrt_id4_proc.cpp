#include "d3d12/d3d12_local.h"
#include "dxrt_id4_proc.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace {

const int kMaxProcModels = 16384;
const int kMaxProcSurfaces = 262144;
const int kMaxProcVerts = 4 * 1024 * 1024;
const int kMaxProcIndexes = 12 * 1024 * 1024;
static std::unordered_map<std::string, std::string> s_id4DiffuseMaps, s_id4NormalMaps, s_id4HeightMaps;
static std::unordered_set<std::string> s_id4CutoutMaterials;
using Id4MaterialMaps = std::array<std::string, 4>;
using Id4MaterialTile = std::array<float, 4>;
static std::unordered_map<std::string, Id4MaterialMaps> s_id4MaterialMaps;
static constexpr const char* materialMapKeywords[] = {"roughnessmap", "metallicmap", "specularmap", "occlusionmap"};
static bool s_id4MaterialScriptsScanned = false;

class ProcLexer {
public:
	ProcLexer(const char* data, size_t length) : data_(data), length_(length), pos_(0) {}

	bool Next(std::string& token) {
		token.clear();
		SkipSpaceAndComments();
		if (pos_ >= length_) return false;
		char c = data_[pos_++];
		if (c == '"') {
			while (pos_ < length_) {
				c = data_[pos_++];
				if (c == '"') return true;
				if (c == '\\' && pos_ < length_) {
					char escaped = data_[pos_++];
					if (escaped == '"' || escaped == '\\') token.push_back(escaped);
					else { token.push_back('\\'); token.push_back(escaped); }
				} else token.push_back(c);
			}
			return false;
		}
		if (c == '{' || c == '}' || c == '(' || c == ')') {
			token.push_back(c);
			return true;
		}
		token.push_back(c);
		while (pos_ < length_) {
			c = data_[pos_];
			if (std::isspace((unsigned char)c) || c == '{' || c == '}' || c == '(' || c == ')') break;
			if (c == '/' && pos_ + 1 < length_ && (data_[pos_ + 1] == '/' || data_[pos_ + 1] == '*')) break;
			token.push_back(c);
			++pos_;
		}
		return true;
	}

private:
	void SkipSpaceAndComments() {
		for (;;) {
			while (pos_ < length_ && std::isspace((unsigned char)data_[pos_])) ++pos_;
			if (pos_ + 1 >= length_ || data_[pos_] != '/') return;
			if (data_[pos_ + 1] == '/') {
				pos_ += 2;
				while (pos_ < length_ && data_[pos_] != '\n') ++pos_;
				continue;
			}
			if (data_[pos_ + 1] == '*') {
				pos_ += 2;
				while (pos_ + 1 < length_ && !(data_[pos_] == '*' && data_[pos_ + 1] == '/')) ++pos_;
				if (pos_ + 1 < length_) pos_ += 2;
				continue;
			}
			return;
		}
	}

	const char* data_;
	size_t length_;
	size_t pos_;
};

class ProcParser {
public:
	ProcParser(const char* data, size_t length) : lexer_(data, length) {}

	bool Parse(dxrtId4World_t& world, std::string& error) {
		std::string token;
		if (!Read(token) || token != "mapProcFile003") return Fail(error, "unsupported or invalid .proc header");
		int totalSurfaces = 0;
		while (Read(token)) {
			if (token == "model") {
				if ((int)world.models.size() >= kMaxProcModels) return Fail(error, "too many render models");
				if (!ParseModel(world, totalSurfaces, error)) return false;
			} else if (token == "shadowModel") {
				if (!SkipShadowModel(error)) return false;
			} else if (token == "interAreaPortals") {
				if (!ParsePortalHeader(world, error)) return false;
			} else if (token == "nodes") {
				if (!ParseNodeHeader(world, error)) return false;
			} else {
				return Fail(error, "unexpected top-level token: " + token);
			}
		}
		if (world.models.empty()) return Fail(error, "the .proc file contains no render models");
		return true;
	}

private:
	bool Read(std::string& out) {
		if (haveLookahead_) { out = lookahead_; haveLookahead_ = false; return true; }
		return lexer_.Next(out);
	}
	bool Expect(const char* expected, std::string& error) {
		std::string token;
		if (!Read(token) || token != expected) return Fail(error, std::string("expected '") + expected + "'");
		return true;
	}
	bool ReadInt(int& out, std::string& error) {
		std::string token;
		if (!Read(token)) return Fail(error, "unexpected end of file while reading integer");
		char* end = nullptr;
		long value = std::strtol(token.c_str(), &end, 10);
		if (end == token.c_str() || *end || value < (-2147483647L - 1L) || value > 2147483647L)
			return Fail(error, "invalid integer: " + token);
		out = (int)value;
		return true;
	}
	bool ReadFloat(float& out, std::string& error) {
		std::string token;
		if (!Read(token)) return Fail(error, "unexpected end of file while reading float");
		char* end = nullptr;
		out = std::strtof(token.c_str(), &end);
		if (end == token.c_str() || *end || !std::isfinite(out)) return Fail(error, "invalid float: " + token);
		return true;
	}
	bool ReadVector(float* values, int count, std::string& error) {
		if (!Expect("(", error)) return false;
		for (int i = 0; i < count; ++i) if (!ReadFloat(values[i], error)) return false;
		return Expect(")", error);
	}
	bool ParseModel(dxrtId4World_t& world, int& totalSurfaces, std::string& error) {
		if (!Expect("{", error)) return false;
		dxrtId4Model_t model;
		if (!Read(model.name)) return Fail(error, "missing render-model name");
		int count = 0;
		if (!ReadInt(count, error) || count < 0 || count > kMaxProcSurfaces - totalSurfaces)
			return Fail(error, "invalid surface count for model " + model.name);
		model.surfaces.reserve((size_t)count);
		for (int i = 0; i < count; ++i) {
			dxrtId4Surface_t surface;
			if (!Expect("{", error) || !Read(surface.material)) return Fail(error, "invalid surface header in " + model.name);
			int numVerts = 0, numIndexes = 0;
			if (!ReadInt(numVerts, error) || !ReadInt(numIndexes, error)) return false;
			if (numVerts < 0 || numVerts > kMaxProcVerts || numIndexes < 0 || numIndexes > kMaxProcIndexes || numIndexes % 3 != 0)
				return Fail(error, "invalid geometry counts for material " + surface.material);
			surface.vertices.resize((size_t)numVerts);
			surface.indexes.resize((size_t)numIndexes);
			for (int v = 0; v < numVerts; ++v) {
				float values[8];
				if (!ReadVector(values, 8, error)) return false;
				dxrtId4Vertex_t& dst = surface.vertices[(size_t)v];
				memcpy(dst.xyz, values, sizeof(float) * 3);
				dst.st[0] = values[3]; dst.st[1] = values[4];
				dst.normal[0] = values[5]; dst.normal[1] = values[6]; dst.normal[2] = values[7];
			}
			for (int ix = 0; ix < numIndexes; ++ix) {
				if (!ReadInt(surface.indexes[(size_t)ix], error)) return false;
				if (surface.indexes[(size_t)ix] < 0 || surface.indexes[(size_t)ix] >= numVerts)
					return Fail(error, "surface index out of range for material " + surface.material);
			}
			if (!Expect("}", error)) return false;
			model.surfaces.push_back(std::move(surface));
			++totalSurfaces;
		}
		if (!Expect("}", error)) return false;
		world.models.push_back(std::move(model));
		return true;
	}
	bool SkipShadowModel(std::string& error) {
		if (!Expect("{", error)) return false;
		std::string name;
		if (!Read(name)) return Fail(error, "missing shadow-model name");
		int numVerts, noCaps, noFrontCaps, numIndexes, planeBits;
		if (!ReadInt(numVerts, error) || !ReadInt(noCaps, error) || !ReadInt(noFrontCaps, error) ||
			!ReadInt(numIndexes, error) || !ReadInt(planeBits, error)) return false;
		(void)noCaps; (void)noFrontCaps; (void)planeBits;
		if (numVerts < 0 || numVerts > kMaxProcVerts || numIndexes < 0 || numIndexes > kMaxProcIndexes)
			return Fail(error, "invalid shadow-model geometry counts");
		float xyz[3];
		for (int i = 0; i < numVerts; ++i) if (!ReadVector(xyz, 3, error)) return false;
		int index;
		for (int i = 0; i < numIndexes; ++i) if (!ReadInt(index, error)) return false;
		return Expect("}", error);
	}
	bool ParsePortalHeader(dxrtId4World_t& world, std::string& error) {
		if (!Expect("{", error) || !ReadInt(world.numAreas, error)) return false;
		int numPortals = 0;
		if (world.numAreas < 0 || world.numAreas > 65536 || !ReadInt(numPortals, error) || numPortals < 0 || numPortals > 262144)
			return Fail(error, "invalid inter-area portal counts");
		world.portals.reserve((size_t)numPortals);
		for (int i = 0; i < numPortals; ++i) {
			int numPoints = 0;
			dxrtId4Portal_t portal;
			if (!ReadInt(numPoints, error) || !ReadInt(portal.areaA, error) || !ReadInt(portal.areaB, error)) return false;
			if (numPoints < 3 || numPoints > 4096 || portal.areaA < 0 || portal.areaA >= world.numAreas || portal.areaB < 0 || portal.areaB >= world.numAreas)
				return Fail(error, "invalid inter-area portal record");
			portal.points.resize((size_t)numPoints * 3);
			for (int p = 0; p < numPoints; ++p) if (!ReadVector(&portal.points[(size_t)p * 3], 3, error)) return false;
			world.portals.push_back(std::move(portal));
		}
		return Expect("}", error);
	}
	bool ParseNodeHeader(dxrtId4World_t& world, std::string& error) {
		if (!Expect("{", error)) return false;
		int count = 0;
		if (!ReadInt(count, error) || count < 0 || count > 262144) return Fail(error, "invalid area-node count");
		world.areaNodes.resize((size_t)count);
		for (int i = 0; i < count; ++i) {
			dxrtId4AreaNode_t& node = world.areaNodes[(size_t)i];
			if (!ReadVector(node.plane, 4, error) || !ReadInt(node.children[0], error) || !ReadInt(node.children[1], error)) return false;
		}
		return Expect("}", error);
	}
	static bool Fail(std::string& error, const std::string& message) { error = message; return false; }

	ProcLexer lexer_;
	bool haveLookahead_ = false;
	std::string lookahead_;
};

static std::string WithProcExtension(const char* name) {
	std::string path(name ? name : "");
	const size_t slash = path.find_last_of("/\\");
	const size_t dot = path.find_last_of('.');
	if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) path.resize(dot);
	path += ".proc";
	return path;
}

static void IndexId4MaterialScript(const char* qpath) {
	if (!qpath || !qpath[0]) return;
	void* buffer = nullptr;
	int length = FS_ReadFile(qpath, &buffer);
	if (length <= 0 || !buffer) { if (buffer) FS_FreeFile(buffer); return; }
	ProcLexer lexer((const char*)buffer, (size_t)length);
	std::vector<std::string> tokens;
	std::string token;
	while (lexer.Next(token)) tokens.push_back(token);
	FS_FreeFile(buffer);
	for (size_t i = 0; i + 1 < tokens.size(); ++i) {
		if (tokens[i + 1] != "{") continue;
		const std::string name = tokens[i];
		int depth = 1;
		size_t j = i + 2;
		std::string diffuseMap, ordinaryMap;
		for (; j < tokens.size() && depth > 0; ++j) {
			if (tokens[j] == "{") { ++depth; continue; }
			if (tokens[j] == "}") { --depth; continue; }
			if (depth <= 0 || j + 1 >= tokens.size()) continue;
			if (depth == 1)
				for (size_t channel = 0; channel < 4; ++channel)
					if (tokens[j] == materialMapKeywords[channel])
						s_id4MaterialMaps[name][channel] = tokens[j + 1];
			if (tokens[j] == "heightmap") s_id4HeightMaps[name] = tokens[j + 1];
			if (tokens[j] == "bumpmap") s_id4NormalMaps[name] = tokens[j + 1];
			if (tokens[j] == "alphaTest") s_id4CutoutMaterials.insert(name);
			if (tokens[j] == "diffusemap" && diffuseMap.empty()) diffuseMap = tokens[j + 1];
			else if (tokens[j] == "map" && ordinaryMap.empty()) ordinaryMap = tokens[j + 1];
		}
		if (!diffuseMap.empty() || !ordinaryMap.empty()) s_id4DiffuseMaps[name] = diffuseMap.empty() ? ordinaryMap : diffuseMap;
		i = j > i ? j - 1 : i;
	}
}

static void EnsureId4MaterialScriptsIndexed() {
	if (s_id4MaterialScriptsScanned) return;
	s_id4MaterialScriptsScanned = true;
	const char* searchPaths[] = { "", "materials" };
	std::unordered_set<std::string> seen;
	for (int p = 0; p < 2; ++p) {
		int count = 0;
		char** files = ri.FS_ListFiles ? ri.FS_ListFiles(searchPaths[p], ".mtr", &count) : nullptr;
		for (int i = 0; files && i < count; ++i) {
			if (!files[i] || !files[i][0]) continue;
			std::string file = files[i];
			if (p == 1 && file.compare(0, 10, "materials/") != 0) file = std::string("materials/") + file;
			if (seen.insert(file).second) IndexId4MaterialScript(file.c_str());
		}
		if (files && ri.FS_FreeFileList) ri.FS_FreeFileList(files);
	}
}

static std::string ResolveId4DiffuseMap(const std::string& materialName) {
	EnsureId4MaterialScriptsIndexed();
	std::unordered_map<std::string, std::string>::const_iterator found = s_id4DiffuseMaps.find(materialName);
	return found == s_id4DiffuseMaps.end() ? materialName : found->second;
}

static bool ResolveDsWorldTexture(const std::string& material, const std::string& diffuse, refDsTexture_t& texture) {
	constexpr char prefix[] = "textures/oeds/tile_";
	if (!ri.DsWorldTextureOverride || _strnicmp(material.c_str(), prefix, sizeof(prefix) - 1) ||
	    (diffuse != material && diffuse != material + ".tga")) return false;
	const char* id = material.c_str() + sizeof(prefix) - 1;
	if (*id < '0' || *id > '9') return false;
	char* end = nullptr;
	const long tile = std::strtol(id, &end, 10);
	return !*end && tile <= 4095 && ri.DsWorldTextureOverride(static_cast<int>(tile), &texture);
}

static std::string DsMaterialMap(const refDsTexture_t* texture, const char* suffix, const std::string& fallback) {
	if (!texture) return fallback;
	std::string path(texture->path);
	const size_t extension = path.find_last_of('.');
	if (extension != std::string::npos) path.resize(extension);
	path += suffix;
	path += ".png";
	return (ri.FS_ReadFile)(path.c_str(), nullptr) > 0 ? path : fallback;
}

} // namespace

bool DXRT_ParseIdTech4Proc(const char* data, size_t length, dxrtId4World_t* world, std::string* error) {
	if (error) error->clear();
	if (!data || !world || !error) return false;
	*world = dxrtId4World_t();
	ProcParser parser(data, length);
	return parser.Parse(*world, *error);
}

namespace {
struct Id4Light {
	float origin[3], color[3], radius;
};
std::vector<Id4Light> id4Lights;
std::vector<std::string> id4SpawnTokens;
size_t id4SpawnCursor;
bool id4WorldLoaded;
bool id4WorldSpriteDepth;

bool ParseLightVector(const std::string& value, float out[3]) {
	float parsed[3];
	if (sscanf(value.c_str(), "%f %f %f", &parsed[0], &parsed[1], &parsed[2]) != 3)
		return false;
	for (float v : parsed)
		if (!std::isfinite(v)) return false;
	memcpy(out, parsed, sizeof(parsed));
	return true;
}

std::string ReadId4MapEntities(const char* data, size_t size) {
	ProcLexer lexer(data, size);
	std::string key, value, classname, origin, angle, nativeMap, templateName, spriteTemplate;
	int depth = 0;
	Id4Light light = {};
	bool hasOrigin = false;
	while (lexer.Next(key)) {
		if (key == "{") {
			if (++depth == 1) {
				light = {{0, 0, 0}, {1, 1, 1}, 300};
				classname.clear();
				origin.clear();
				angle.clear();
				nativeMap.clear();
				hasOrigin = false;
			}
			continue;
		}
		if (key == "}") {
			if (depth == 0) break;
			if (--depth != 0) continue;
			if (classname == "worldspawn" && !nativeMap.empty()) templateName = nativeMap;
			else if (classname == "oe_sprite" && spriteTemplate.empty()) spriteTemplate = nativeMap;
			if (classname == "light" && hasOrigin && light.radius > 0.0f && id4Lights.size() < 1024) {
				id4Lights.push_back(light);
			} else if (hasOrigin && classname.find("info_player") == 0) {
				const std::string tokens[] = {
					"{", "classname", classname, "origin", origin, "angle", angle.empty() ? "0" : angle, "}"
				};
				id4SpawnTokens.insert(id4SpawnTokens.end(), std::begin(tokens), std::end(tokens));
			}
			continue;
		}
		if (depth != 1) continue;
		if (!lexer.Next(value)) break;
		if (key == "classname") classname = value;
		else if (key == "oe_native_map") nativeMap = value;
		else if (key == "origin") {
			origin = value;
			hasOrigin = ParseLightVector(value, light.origin);
		}
		else if (key == "angle") angle = value;
		else if (key == "_color") ParseLightVector(value, light.color);
		else if (key == "light_radius") {
			float radius[3];
			if (ParseLightVector(value, radius))
				light.radius = std::fmax(radius[0], std::fmax(radius[1], radius[2]));
		} else if (key == "light") {
			float radius = 0;
			if (sscanf(value.c_str(), "%f", &radius) == 1 && std::isfinite(radius))
				light.radius = radius;
		}
	}
	return templateName.empty() ? spriteTemplate : templateName;
}
}

#include "dxrt_kvant_grass.inc"

static std::vector<DxrtWallSpan> oe2Walls;
static std::vector<DxrtWallSpan> lowWalls;
static dxrMesh_t* lowWorld = nullptr; // owned by dxrMeshList
static dxrMesh_t* cutoutWorld = nullptr;
static dxrMesh_t* lowCutoutWorld = nullptr;
dxrMesh_t* DXRT_ActiveWorldCutouts() {
	return lowWorld && (tr.dxr_refdef.rdflags & RDF_OE2_LOW_CEILING) ? lowCutoutWorld : cutoutWorld;
}
dxrMesh_t* DXRT_ActiveWorldMesh() {
	if (lowWorld && (tr.dxr_refdef.rdflags & RDF_OE2_LOW_CEILING)) return lowWorld;
	return dxrMeshList.empty() ? nullptr : dxrMeshList.front();
}
const std::vector<DxrtWallSpan>& DXRT_Oe2Walls() {
	return lowWorld && (tr.dxr_refdef.rdflags & RDF_OE2_LOW_CEILING) ? lowWalls : oe2Walls;
}

void DXRT_ClearIdTech4Lighting() {
    oe2Walls.clear();
    lowWalls.clear();
    lowWorld = nullptr;
	cutoutWorld = lowCutoutWorld = nullptr;
    grassBatches.clear();
	id4WorldLoaded = false;
	id4WorldSpriteDepth = false;
	id4Lights.clear();
	id4SpawnTokens.clear();
	id4SpawnCursor = 0;
}

bool DXRT_IdTech4EntityToken(char* token, int size) {
	if (!token || size <= 0 || id4SpawnCursor >= id4SpawnTokens.size()) return false;
	snprintf(token, size, "%s", id4SpawnTokens[id4SpawnCursor++].c_str());
	return true;
}

bool DXRT_IdTech4LightingActive() {
	return id4WorldLoaded && !(tr.dxr_refdef.rdflags & RDF_NOWORLDMODEL) &&
		ri.Cvar_Get("r_id4RayLighting", "1", CVAR_ARCHIVE)->integer != 0;
}

bool DXRT_WorldSpriteDepth() {
	return id4WorldSpriteDepth && DXRT_IdTech4LightingActive();
}

void DXRT_SubmitIdTech4Lights() {
	if (!DXRT_IdTech4LightingActive() ||
	    (tr.dxr_refdef.rdflags & (RDF_OE2_LIVE_LIGHTS | RDF_OEDS_RTX_LIGHTS))) return;
	for (const auto& light : id4Lights)
		GL_RegisterWorldLight(nullptr, light.origin[0], light.origin[1], light.origin[2],
			light.radius, 0, light.color[0], light.color[1], light.color[2], LD_INFINITE);
}

void DXRT_LoadWorldIdTech4Proc(const char* name) {
	if (!name || !name[0]) return;
	void* buffer = nullptr;
	int length = FS_ReadFile(name, &buffer);
	std::string actualName = name;
	if ((length <= 0 || !buffer) && actualName.find_last_of('.') != std::string::npos) {
		actualName = WithProcExtension(name);
		if (buffer) { FS_FreeFile(buffer); buffer = nullptr; }
		length = FS_ReadFile(actualName.c_str(), &buffer);
	}
	if (length <= 0 || !buffer) {
		if (buffer) FS_FreeFile(buffer);
		ri.Printf(PRINT_WARNING, "DXRT: id Tech 4 .proc file not found for '%s'\n", name);
		return;
	}

	dxrtId4World_t world;
	std::string error;
	const bool parsed = DXRT_ParseIdTech4Proc((const char*)buffer, (size_t)length, &world, &error);
	FS_FreeFile(buffer);
	if (!parsed) {
		ri.Printf(PRINT_WARNING, "DXRT: failed to parse id Tech 4 render world '%s': %s\n", actualName.c_str(), error.c_str());
		return;
	}
	const std::string mapPath = actualName.substr(0, actualName.find_last_of('.')) + ".map";
	std::string templateName;
	void* map = nullptr;
	const int mapSize = FS_ReadFile(mapPath.c_str(), &map);
	if (mapSize > 0 && map) templateName = ReadId4MapEntities(static_cast<const char*>(map), mapSize);
	if (map) FS_FreeFile(map);

	/* id Tech 4 .proc surfaces are indexed meshes. DXR's current world BLAS
	 * consumes a triangle stream, so expand indexes here while keeping each
	 * original material name available for the material-system phase. */
	dxrMesh_t* mesh = new dxrMesh_t();
	std::vector<dxrVertex_t> cutoutVertices;
	mesh->alphaSurface = qfalse;
	mesh->startSceneVertex = (int)sceneVertexes.size();
	mesh->numSceneVertexes = 0;
	int numBumpSurfaces = 0, numHeightSurfaces = 0, numDsHdSurfaces = 0;
	std::map<Id4MaterialMaps, Id4MaterialTile> materialTiles;
	int numPbrSurfaces = 0;
	const bool brew2 = actualName.find("maps/oe2_")==0;
	const bool oe2Ceiling = brew2 || templateName.rfind("oe2_",0)==0;
	GrassBuilder grass;
    bool hasUpperTier = false;
    int numSurfaces = 0;
	int numTriangles = 0;
	for (size_t m = 0; m < world.models.size(); ++m) {
		const dxrtId4Model_t& model = world.models[m];
		for (size_t s = 0; s < model.surfaces.size(); ++s) {
			const dxrtId4Surface_t& surface = model.surfaces[s];
			float tile[4] = { -1.0f, 0.0f, 0.0f, 0.0f };
			const std::string diffuseMap = ResolveId4DiffuseMap(surface.material);
			const bool cutout = s_id4CutoutMaterials.count(surface.material) != 0;
            const char* textureName = diffuseMap.c_str() + (diffuseMap.find_last_of('/') + 1);
            const char floorPrefix[] = "Textures/FTEXELS_HD/";
            const bool floorTexture = !_strnicmp(diffuseMap.c_str(), floorPrefix, sizeof(floorPrefix) - 1);
			const auto grassCoverage = brew2 && floorTexture ? GetGrassCoverage(textureName) : GrassCoverage::None;
            const bool wood = !Q_stricmp(textureName, "WALL0.png") || !Q_stricmp(textureName, "WALL4.png") ||
                !Q_stricmp(textureName, "WALL5.png") || !Q_stricmp(textureName, "WALL7.png") ||
                !Q_stricmp(textureName, "WALL8.png");
            const bool bandedStone = !Q_stricmp(textureName, "WALL28.png");
            const bool masonry = !Q_stricmp(textureName, "WALL1.png") || !Q_stricmp(textureName, "WALL2.png") ||
                !Q_stricmp(textureName, "WALL14.png") || !Q_stricmp(textureName, "WALL21.png") ||
                !Q_stricmp(textureName, "WALL22.png");
			refDsTexture_t dsTexture{};
			const refDsTexture_t* ds = ResolveDsWorldTexture(surface.material, diffuseMap, dsTexture)
				? &dsTexture : nullptr;
			if (ds) {
				const std::string key = std::string("*dsWorld/") + ds->path;
				DXRT_RegisterWorldTexture(key.c_str(), ds->path, ds);
				GL_FindMegaTile(key.c_str(), tile[0], tile[1], tile[2], tile[3]);
				if (tile[0] >= 0 && tile[2] > 0) ++numDsHdSurfaces;
				else ds = nullptr;
			}
			if (!ds) {
				DXRT_RegisterWorldTexture(diffuseMap.c_str(), diffuseMap.c_str());
				GL_FindMegaTile(diffuseMap.c_str(), tile[0], tile[1], tile[2], tile[3]);
			}
			float heightTile[4] = {-1, -1, 0, 0};
			const auto height = s_id4HeightMaps.find(surface.material);
			const std::string heightImage = DsMaterialMap(ds, "_height",
				height == s_id4HeightMaps.end() ? "" : height->second);
			if (!heightImage.empty() && (ri.FS_ReadFile)(heightImage.c_str(), nullptr) > 0) {
				const bool padding = ds && heightImage != (height == s_id4HeightMaps.end() ? "" : height->second);
				const std::string key = padding ? "*dsWorld/" + heightImage : heightImage;
				DXRT_RegisterWorldTexture(key.c_str(), heightImage.c_str(), padding ? ds : nullptr);
				GL_FindMegaTile(key.c_str(), heightTile[0], heightTile[1], heightTile[2], heightTile[3]);
			}
            const bool hasHeight = heightTile[0]>=0 && heightTile[2]>0 && heightTile[3]>0;
            if (hasHeight) ++numHeightSurfaces;
            float bumpTile[4] = {-1, -1, 0, 0};
			const auto bump = s_id4NormalMaps.find(surface.material);
			const std::string bumpImage = DsMaterialMap(ds, "_norm",
				bump == s_id4NormalMaps.end() ? "" : bump->second);
			if (!bumpImage.empty() && (ri.FS_ReadFile)(bumpImage.c_str(), nullptr) > 0) {
				const bool padding = ds && bumpImage != (bump == s_id4NormalMaps.end() ? "" : bump->second);
				const std::string key = padding ? "*dsWorld/" + bumpImage : bumpImage;
				DXRT_RegisterWorldTexture(key.c_str(), bumpImage.c_str(), padding ? ds : nullptr, padding);
				GL_FindMegaTile(key.c_str(), bumpTile[0], bumpTile[1], bumpTile[2], bumpTile[3]);
			}
            const bool hasTile = tile[0] >= 0.0f && tile[1] >= 0.0f && tile[2] > 0.0f && tile[3] > 0.0f;
			if (bumpTile[0]>=0 && bumpTile[2]>0) ++numBumpSurfaces;
			Id4MaterialTile materialTile{};
			const auto maps = s_id4MaterialMaps.find(surface.material);
			Id4MaterialMaps dsImages{};
			constexpr const char* dsSuffixes[] = {"_roughness", "_metallic", "_specular", "_ao"};
			for (unsigned i = 0; i < dsImages.size(); ++i)
				dsImages[i] = DsMaterialMap(ds, dsSuffixes[i], "");
			const bool dsChannels = std::all_of(dsImages.begin(), dsImages.end(),
				[](const std::string& path) { return !path.empty(); });
			if (dsChannels || maps != s_id4MaterialMaps.end()) {
				const auto& images = dsChannels ? dsImages : maps->second;
				auto [cached, inserted] = materialTiles.try_emplace(images, Id4MaterialTile{});
				if (inserted) {
					const std::string key = "*id4Material" + std::to_string(materialTiles.size());
					const char* paths[4] = {images[0].c_str(), images[1].c_str(), images[2].c_str(), images[3].c_str()};
					if (!DXRT_RegisterWorldMaterialMaps(key.c_str(), paths, cached->second.data(), dsChannels ? ds : nullptr)) {
						cached->second = {};
						ri.Printf(PRINT_WARNING, "DXRT: material maps unavailable for '%s'\n", surface.material.c_str());
					}
				}
				materialTile = cached->second;
				if (materialTile[2] > 0) ++numPbrSurfaces;
			}
			++numSurfaces;
			for (size_t ix = 0; ix + 2 < surface.indexes.size(); ix += 3) {
				if (grassCoverage != GrassCoverage::None)
					grass.AddFloorTriangle(surface.vertices[surface.indexes[ix]], surface.vertices[surface.indexes[ix + 1]],
						surface.vertices[surface.indexes[ix + 2]], grassCoverage);
				for (int corner = 0; corner < 3; ++corner) {
					const dxrtId4Vertex_t& src = surface.vertices[(size_t)surface.indexes[ix + corner]];
					dxrVertex_t dst = {};
					memcpy(dst.xyz, src.xyz, sizeof(src.xyz));
                    if (oe2Ceiling && dst.xyz[2] > 64) hasUpperTier = true;
					dst.st[0] = src.st[0]; dst.st[1] = src.st[1]; dst.st[2] = 0.0f;
					memcpy(dst.normal, src.normal, sizeof(src.normal));
					memcpy(dst.materialTile, materialTile.data(), sizeof(dst.materialTile));
                    if (bumpTile[0]>=0 && bumpTile[2]>0 && bumpTile[3]>0) {
                        dst.st[2] = -4; // id4 normal tile stored in the unused tangent slot
                        memcpy(dst.tangent,bumpTile,sizeof(bumpTile));
                    }
					if (hasHeight) {
                        dst.st[2] = dst.st[2] == -4 ? -5 : -6;
                        memcpy(dst.binormal,heightTile,sizeof(heightTile));
                    }
                    // Hit.hlsl uses the fractional part of st.z for the Id4 surface finish.
                    if (brew2 && floorTexture && src.normal[2] > 0.95f) dst.st[2] += 0.75f;
                    else if (brew2 && wood) dst.st[2] += 0.25f;
                    else if (brew2 && bandedStone) dst.st[2] += 0.875f;
                    else if (brew2 && masonry) dst.st[2] += 0.50f;
                    if (hasTile) memcpy(dst.vtinfo, tile, sizeof(tile));
					else { dst.vtinfo[0] = -1.0f; dst.vtinfo[1] = dst.vtinfo[2] = dst.vtinfo[3] = 0.0f; }
					if (cutout) {
						cutoutVertices.push_back(dst);
					} else {
						sceneVertexes.push_back(dst);
						mesh->meshTriVertexes.push_back(dst);
						++mesh->numSceneVertexes;
					}
				}
				if (!cutout && oe2Ceiling && ix%6==0) {
                    const auto* t=&sceneVertexes[sceneVertexes.size()-3];
                    float dx=t[1].xyz[0]-t[0].xyz[0],dy=t[1].xyz[1]-t[0].xyz[1];
                    if (std::fabs(t[0].normal[2])<0.01f && dx*dx+dy*dy>0 && t[2].xyz[2]>t[0].xyz[2])
                        oe2Walls.push_back({t[0].xyz[0],t[0].xyz[1],dx,dy,t[0].xyz[2],t[2].xyz[2]});
                }
                ++numTriangles;
			}
		}
	}
	if (mesh->numSceneVertexes <= 0) {
		delete mesh;
		ri.Printf(PRINT_WARNING, "DXRT: id Tech 4 render world '%s' has no indexed triangles\n", actualName.c_str());
		return;
	}
	if (dxrMeshList.empty()) dxrMeshList.push_back(mesh);
	else dxrMeshList[0] = mesh;
	if (hasUpperTier) {
		ri.Printf(PRINT_DEVELOPER,"DXRT: prepared 64-unit gameplay ceiling for '%s'\n",actualName.c_str());
		lowWorld = new dxrMesh_t();
		lowWorld->alphaSurface = mesh->alphaSurface;
		lowWorld->startSceneVertex = (int)sceneVertexes.size();
		for (auto vertex : mesh->meshTriVertexes) {
			vertex.xyz[2] = std::fmin(vertex.xyz[2], 64.0f);
			sceneVertexes.push_back(vertex);
		}
		lowWorld->numSceneVertexes = mesh->numSceneVertexes;
		dxrMeshList.push_back(lowWorld);
		for (auto wall : oe2Walls) {
			wall.high = std::fmin(wall.high, 64.0f);
			if (wall.high > wall.low) lowWalls.push_back(wall);
		}
	}
	if (!cutoutVertices.empty()) {
		const auto appendCutouts = [](const std::vector<dxrVertex_t>& vertices, bool low) {
			auto* cutouts = new dxrMesh_t();
			cutouts->alphaSurface = qtrue;
			cutouts->startSceneVertex = (int)sceneVertexes.size();
			cutouts->numSceneVertexes = (int)vertices.size();
			for (auto vertex : vertices) {
				if (low) vertex.xyz[2] = std::fmin(vertex.xyz[2], 64.0f);
				sceneVertexes.push_back(vertex);
			}
			dxrMeshList.push_back(cutouts);
			return cutouts;
		};
		cutoutWorld = appendCutouts(cutoutVertices, false);
		if (lowWorld) lowCutoutWorld = appendCutouts(cutoutVertices, true);
	}
	grass.Finish();
	ri.Printf(PRINT_ALL, "DXRT: id Tech 4 .proc '%s': models=%d surfaces=%d triangles=%d areas=%d portals=%d nodes=%d\n",
		actualName.c_str(), (int)world.models.size(), numSurfaces, numTriangles,
		world.numAreas, (int)world.portals.size(), (int)world.areaNodes.size());
	ri.Printf(PRINT_ALL,"DXRT: %d surfaces with normal maps\n",numBumpSurfaces);
	if (numDsHdSurfaces)
		ri.Printf(PRINT_ALL, "DXRT: OEDS HD textures on %d surfaces\n", numDsHdSurfaces);
	ri.Printf(PRINT_ALL,"DXRT: %d surfaces with parallax height maps\n",numHeightSurfaces);
	if (numPbrSurfaces)
		ri.Printf(PRINT_ALL, "DXRT: %d surfaces with roughness, metallic, specular and AO maps\n", numPbrSurfaces);
	id4WorldLoaded = true;
	id4WorldSpriteDepth = actualName.find("maps/oe1_") == 0 || actualName.find("maps/oeds_") == 0;
	ri.Printf(PRINT_ALL, "DXRT: id Tech 4 point lights: %d\n", (int)id4Lights.size());
	r_invalidateDXRData = 1;
}
