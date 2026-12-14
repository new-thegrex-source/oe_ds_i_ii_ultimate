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
#include "dxrt_wall_relief.h"
#include "dxrt_wall_models.h"
#include "dxrt_sky_portal.h"

namespace {

const int kMaxProcModels = 16384;
const int kMaxProcSurfaces = 262144;
const int kMaxProcVerts = 4 * 1024 * 1024;
const int kMaxProcIndexes = 12 * 1024 * 1024;
static std::unordered_map<std::string, std::string> s_id4DiffuseMaps, s_id4NormalMaps, s_id4HeightMaps;
static std::unordered_set<std::string> s_id4CutoutMaterials;
static std::unordered_set<std::string> s_id4SelfLitSurfaces;
static std::unordered_map<std::string, std::string> s_id4FurMaterials;
static std::unordered_map<std::string, WallRelief::Profile> s_wallRelief;
static std::unordered_map<std::string, SkyPortal::Binding> s_skyPortals;
static std::unordered_map<std::string, DxrtSkyLight> s_skyLights;
static DxrtSkyLight s_worldSkyLight;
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

static std::string MaterialKey(std::string path) {
	for (char& c : path) {
		if (c == '\\') c = '/';
		else if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	}
	return path;
}

static std::string ImageKey(const std::string& path) {
	std::string key = MaterialKey(path);
	if (key.size() >= 4 && key.compare(key.size() - 4, 4, ".png") == 0) key.resize(key.size() - 4);
	return key;
}

static bool ReadSkyLight(const std::vector<std::string>& tokens, size_t first, DxrtSkyLight& light) {
	if (first + 6 > tokens.size()) return false;
	float values[6];
	for (size_t i = 0; i < 6; ++i) {
		const char* start = tokens[first + i].c_str();
		char* end = nullptr;
		values[i] = std::strtof(start, &end);
		if (end == start || *end || !std::isfinite(values[i])) return false;
	}
	if (std::fabs(values[1]) > 90 || values[2] < 0 || values[2] >= 90 ||
	    values[3] < 0 || values[4] < 0 || values[5] < 0) return false;
	constexpr float radians = 0.01745329252f;
	const float azimuth = std::remainder(values[0], 360.0f) * radians, elevation = values[1] * radians;
	light.direction[0] = std::cos(elevation) * std::cos(azimuth);
	light.direction[1] = std::cos(elevation) * std::sin(azimuth);
	light.direction[2] = std::sin(elevation);
	light.diskSlope = std::tan(values[2] * radians);
	std::copy(values + 3, values + 6, light.irradiance);
	light.strength = 1;
	return true;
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
		const std::string name = MaterialKey(tokens[i]);
		int depth = 1;
		size_t j = i + 2;
		std::string diffuseMap, ordinaryMap, emissionMap;
		for (; j < tokens.size() && depth > 0; ++j) {
			if (tokens[j] == "{") { ++depth; continue; }
			if (tokens[j] == "}") { --depth; continue; }
			if (depth <= 0 || j + 1 >= tokens.size()) continue;
			if (depth == 1 && tokens[j] == "furSheen") s_id4FurMaterials.try_emplace(name);
			if (depth == 1 && tokens[j] == "furCoverageMap") s_id4FurMaterials[name] = tokens[j + 1];
			if (depth == 1 && tokens[j] == "wallRelief") {
				if (WallRelief::ReadPatch(tokens, j + 1, s_wallRelief[ImageKey(name)])) j += 12;
				else ri.Printf(PRINT_WARNING, "DXRT: invalid wallRelief in %s (%s)\n", qpath, name.c_str());
				continue;
			}
			if (depth == 1 && tokens[j] == "skyDirectionalLight") {
				DxrtSkyLight light;
				if (ReadSkyLight(tokens, j + 1, light)) {
					s_skyLights[ImageKey(name)] = light;
					j += 6;
				} else ri.Printf(PRINT_WARNING, "DXRT: invalid skyDirectionalLight in %s (%s)\n", qpath, name.c_str());
				continue;
			}
			if (depth == 1 && tokens[j] == "skyPortal" && j + 2 < tokens.size()) {
				char* end = nullptr;
				const float fraction = std::strtof(tokens[j + 2].c_str(), &end);
				if (!*end && fraction > 0 && fraction <= 1) {
					s_skyPortals[ImageKey(name)] = {tokens[j + 1], fraction};
					j += 2;
				} else ri.Printf(PRINT_WARNING, "DXRT: invalid skyPortal in %s (%s)\n", qpath, name.c_str());
				continue;
			}
			if (depth == 1)
				for (size_t channel = 0; channel < 4; ++channel)
					if (tokens[j] == materialMapKeywords[channel])
						s_id4MaterialMaps[name][channel] = tokens[j + 1];
			if (tokens[j] == "heightmap") s_id4HeightMaps[name] = tokens[j + 1];
			if (tokens[j] == "bumpmap") s_id4NormalMaps[name] = tokens[j + 1];
			if (tokens[j] == "alphaTest") s_id4CutoutMaterials.insert(name);
			if (depth == 1 && tokens[j] == "emissivemap") emissionMap = tokens[j + 1];
			if (tokens[j] == "diffusemap" && diffuseMap.empty()) diffuseMap = tokens[j + 1];
			else if (tokens[j] == "map" && ordinaryMap.empty()) ordinaryMap = tokens[j + 1];
		}
		if (!diffuseMap.empty() || !ordinaryMap.empty()) s_id4DiffuseMaps[name] = diffuseMap.empty() ? ordinaryMap : diffuseMap;
		// Flame and spell meshes use the same image for their colour and emission.
		if (!emissionMap.empty() && MaterialKey(emissionMap) == MaterialKey(diffuseMap))
			s_id4SelfLitSurfaces.insert(name);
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

static std::string ResolveId4DiffuseMap(const std::string& materialName, const std::string& materialKey) {
	EnsureId4MaterialScriptsIndexed();
	const auto found = s_id4DiffuseMaps.find(materialKey);
	return found == s_id4DiffuseMaps.end() ? materialName : found->second;
}

static std::map<std::string, Id4MaterialTile> RegisterWorldSkies(const dxrtId4World_t& world) {
	std::map<std::string, Id4MaterialTile> tiles;
	EnsureId4MaterialScriptsIndexed();
	if (s_skyPortals.empty()) return tiles;
	// Reserve the skies used by this map before large HD material maps fill the atlas.
	for (const auto& model : world.models) {
		for (const auto& surface : model.surfaces) {
			const auto diffuse = ResolveId4DiffuseMap(surface.material, MaterialKey(surface.material));
			const auto sky = s_skyPortals.find(ImageKey(diffuse));
			if (sky == s_skyPortals.end()) continue;
			const auto& path = sky->second.atlas;
			auto [it, added] = tiles.try_emplace(path, Id4MaterialTile{});
			if (!added) continue;
			auto& rect = it->second;
			DXRT_RegisterWorldTexture(path.c_str(), path.c_str());
			GL_FindMegaTile(path.c_str(), rect[0], rect[1], rect[2], rect[3]);
			if (rect[0] < 0 || rect[2] <= 0 || rect[2] * 2 != rect[3] * 3) {
				ri.Printf(PRINT_WARNING, "DXRT: missing or invalid 3x2 sky atlas %s\n", path.c_str());
				rect = {};
			}
		}
	}
	return tiles;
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

bool DXRT_ModelMaterial(const char* shader, dxrVertex_t& layout) {
	EnsureId4MaterialScriptsIndexed();
	const auto materialKey = MaterialKey(shader);
	const auto diffuse = s_id4DiffuseMaps.find(materialKey);
	if (diffuse == s_id4DiffuseMaps.end()) return false;
	auto loadTile = [](const std::string& path, float tile[4]) {
		DXRT_RegisterWorldTexture(path.c_str(), path.c_str());
		GL_FindMegaTile(path.c_str(), tile[0], tile[1], tile[2], tile[3]);
		return tile[0] >= 0 && tile[2] > 0;
	};
	if (!loadTile(diffuse->second, layout.vtinfo)) return false;
	if (s_id4SelfLitSurfaces.count(materialKey)) {
		layout.st[2] = -9.f;
		return true;
	}
	const auto bump = s_id4NormalMaps.find(materialKey), height = s_id4HeightMaps.find(materialKey);
	const bool hasBump = bump != s_id4NormalMaps.end() && loadTile(bump->second, layout.tangent);
	const bool hasHeight = height != s_id4HeightMaps.end() && loadTile(height->second, layout.binormal);
	if (hasBump) layout.st[2] = hasHeight ? -5.f : -4.f;
	else if (hasHeight) layout.st[2] = -6.f;
	// As on mapped world surfaces, the integer selects the maps and the fraction the finish.
	const auto fur = s_id4FurMaterials.find(materialKey);
	if (fur != s_id4FurMaterials.end()) {
		layout.st[2] = (hasBump ? layout.st[2] : -8.f) + 0.125f;
		if (!hasBump && !fur->second.empty()) loadTile(fur->second, layout.binormal);
	}
	if (materialKey == "models/oe2hd/tree/canopy" || materialKey == "models/oe2hd/tree/leaves" ||
	    materialKey == "models/oe2hd/tree/spray")
		layout.st[2] = std::floor(layout.st[2]) + .625f;
	const auto maps = s_id4MaterialMaps.find(materialKey);
	if (maps != s_id4MaterialMaps.end()) {
		const std::string key = std::string("*md3Material/") + shader;
		auto& tile = layout.materialTile;
		GL_FindMegaTile(key.c_str(), tile[0], tile[1], tile[2], tile[3]);
		if (tile[2] <= 0) {
			const auto& images = maps->second;
			const char* paths[] = {images[0].c_str(), images[1].c_str(), images[2].c_str(), images[3].c_str()};
			if (!DXRT_RegisterWorldMaterialMaps(key.c_str(), paths, tile, nullptr, true)) memset(tile, 0, sizeof(tile));
			if (materialKey == "models/oe2hd/tree/bark" || materialKey == "models/oe2hd/tree/spray")
				ri.Printf(PRINT_DEVELOPER, "DXRT: %s normal=%d height=%d packed RMS/AO=%dx%d\n",
					shader, int(hasBump), int(hasHeight), int(tile[2]), int(tile[3]));
		}
	}
	return true;
}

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
#include "dxrt_dark_forest.inc"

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
	darkForest = {};
	s_worldSkyLight = {};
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

DxrtSkyLight DXRT_WorldSkyLight() {
	if (!s_worldSkyLight.strength || !DXRT_IdTech4LightingActive()) return {};
	auto light = s_worldSkyLight;
	const float strength = ri.Cvar_Get("r_oeSkyLight", "1", CVAR_ARCHIVE)->value;
	light.strength = std::isfinite(strength) && strength > 0 ? strength : 0;
	return light;
}

bool DXRT_WorldSpriteDepth() {
	return id4WorldSpriteDepth && DXRT_IdTech4LightingActive();
}

float DXRT_SceneExposure() {
	return DXRT_IdTech4LightingActive() && (tr.dxr_refdef.rdflags & RDF_OEDS_RTX_LIGHTS) ? 1.0f : 3.5f;
}

void DXRT_SubmitIdTech4Lights() {
	if (!DXRT_IdTech4LightingActive() ||
	    (tr.dxr_refdef.rdflags & (RDF_OE2_LIVE_LIGHTS | RDF_OEDS_RTX_LIGHTS))) return;
	for (const auto& light : id4Lights)
		GL_RegisterWorldLight(nullptr, light.origin[0], light.origin[1], light.origin[2],
			light.radius, 0, light.color[0], light.color[1], light.color[2], LD_INFINITE);
}

void DXRT_LoadWorldIdTech4Proc(const char* name) {
	s_worldSkyLight = {};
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
	std::vector<dxrVertex_t> wallDetails;
	size_t reliefVertexCount = 0;
	WallModels::Cache wallModels;
	int modeledTriangles=0;
	mesh->alphaSurface = qfalse;
	mesh->startSceneVertex = (int)sceneVertexes.size();
	mesh->numSceneVertexes = 0;
	int numBumpSurfaces = 0, numHeightSurfaces = 0, numDsHdSurfaces = 0;
	std::map<Id4MaterialMaps, Id4MaterialTile> materialTiles;
	const auto skyTiles = RegisterWorldSkies(world);
	if (!Q_stricmp(actualName.c_str(), "maps/oe2_2004.proc") || !Q_stricmp(actualName.c_str(), "maps/oe2_2002.proc"))
		PrepareDarkForest(world, skyTiles, actualName.substr(0, actualName.size()-5) + ".forest");
	int skyTriangles = 0;
	int numPbrSurfaces = 0;
	const bool brew2 = actualName.find("maps/oe2_") == 0;
	const bool oe2Ceiling = brew2 || templateName.rfind("oe2_", 0) == 0;
	GrassBuilder grass;
    bool hasUpperTier = false;
    int numSurfaces = 0;
	int numTriangles = 0;
	for (size_t m = 0; m < world.models.size(); ++m) {
		const dxrtId4Model_t& model = world.models[m];
		for (size_t s = 0; s < model.surfaces.size(); ++s) {
			const dxrtId4Surface_t& surface = model.surfaces[s];
			if (surface.indexes.empty()) continue;
			float tile[4] = { -1.0f, 0.0f, 0.0f, 0.0f };
			const auto materialKey = MaterialKey(surface.material);
			const std::string diffuseMap = ResolveId4DiffuseMap(surface.material, materialKey);
			const bool cutout = s_id4CutoutMaterials.count(materialKey) != 0;
			const auto imageKey = ImageKey(diffuseMap);
			const auto relief = s_wallRelief.find(imageKey);
			const auto sky = s_skyPortals.find(imageKey);
			const auto atlas = sky != s_skyPortals.end() ? skyTiles.find(sky->second.atlas) : skyTiles.end();
			const auto* skyTile = atlas != skyTiles.end() && atlas->second[2] > 0 ? &atlas->second : nullptr;
			const auto light = skyTile ? s_skyLights.find(ImageKey(atlas->first)) : s_skyLights.end();
			const bool twoSidedWall = materialKey.compare(0, 18, "textures/oe2/tile_") == 0;
			const auto* wallModel = cutout ? nullptr : WallModels::Find(wallModels,diffuseMap);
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
			const bool fullSky = skyTile && sky->second.upperFraction == 1;
			if (!ds && !fullSky) {
				DXRT_RegisterWorldTexture(diffuseMap.c_str(), diffuseMap.c_str());
				GL_FindMegaTile(diffuseMap.c_str(), tile[0], tile[1], tile[2], tile[3]);
			}
			float heightTile[4] = {-1, -1, 0, 0};
			const auto height = s_id4HeightMaps.find(materialKey);
			const std::string heightImage = DsMaterialMap(ds, "_height",
				height == s_id4HeightMaps.end() ? "" : height->second);
			if (!fullSky && !heightImage.empty() && (ri.FS_ReadFile)(heightImage.c_str(), nullptr) > 0) {
				const bool padding = ds && heightImage != (height == s_id4HeightMaps.end() ? "" : height->second);
				const std::string key = padding ? "*dsWorld/" + heightImage : heightImage;
				DXRT_RegisterWorldTexture(key.c_str(), heightImage.c_str(), padding ? ds : nullptr);
				GL_FindMegaTile(key.c_str(), heightTile[0], heightTile[1], heightTile[2], heightTile[3]);
			}
            const bool hasHeight = heightTile[0]>=0 && heightTile[2]>0 && heightTile[3]>0;
            if (hasHeight) ++numHeightSurfaces;
            float bumpTile[4] = {-1, -1, 0, 0};
			const auto bump = s_id4NormalMaps.find(materialKey);
			const std::string bumpImage = DsMaterialMap(ds, "_norm",
				bump == s_id4NormalMaps.end() ? "" : bump->second);
			if (!fullSky && !bumpImage.empty() && (ri.FS_ReadFile)(bumpImage.c_str(), nullptr) > 0) {
				const bool padding = ds && bumpImage != (bump == s_id4NormalMaps.end() ? "" : bump->second);
				const std::string key = padding ? "*dsWorld/" + bumpImage : bumpImage;
				DXRT_RegisterWorldTexture(key.c_str(), bumpImage.c_str(), padding ? ds : nullptr, padding);
				GL_FindMegaTile(key.c_str(), bumpTile[0], bumpTile[1], bumpTile[2], bumpTile[3]);
			}
            const bool hasTile = tile[0] >= 0.0f && tile[1] >= 0.0f && tile[2] > 0.0f && tile[3] > 0.0f;
			if (bumpTile[0]>=0 && bumpTile[2]>0) ++numBumpSurfaces;
			Id4MaterialTile materialTile{};
			const auto maps = s_id4MaterialMaps.find(materialKey);
			Id4MaterialMaps dsImages{};
			constexpr const char* dsSuffixes[] = {"_roughness", "_metallic", "_specular", "_ao"};
			for (unsigned i = 0; i < dsImages.size(); ++i)
				dsImages[i] = DsMaterialMap(ds, dsSuffixes[i], "");
			const bool dsChannels = std::all_of(dsImages.begin(), dsImages.end(),
				[](const std::string& path) { return !path.empty(); });
			if (!fullSky && (dsChannels || maps != s_id4MaterialMaps.end())) {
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
				dxrVertex_t original[3];
				if (grassCoverage != GrassCoverage::None && (darkForest.trees.empty() || surface.vertices[surface.indexes[ix]].xyz[2] >= 0))
					grass.AddFloorTriangle(surface.vertices[surface.indexes[ix]], surface.vertices[surface.indexes[ix + 1]],
						surface.vertices[surface.indexes[ix + 2]], grassCoverage, materialKey == "textures/oe2/flat_215" && !darkForest.trees.empty());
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
                    if (brew2 && floorTexture && src.normal[2] > 0.95f)
                        dst.st[2] += materialKey == "textures/oe2/flat_215" && !darkForest.trees.empty() ? .8125f : .75f;
                    else if (brew2 && wood) dst.st[2] += 0.25f;
                    else if (brew2 && bandedStone) dst.st[2] += 0.875f;
                    else if (brew2 && masonry) dst.st[2] += 0.50f;
                    if (hasTile) memcpy(dst.vtinfo, tile, sizeof(tile));
					else { dst.vtinfo[0] = -1.0f; dst.vtinfo[1] = dst.vtinfo[2] = dst.vtinfo[3] = 0.0f; }
					original[corner]=dst;
				}
				if (!cutout && !fullSky && oe2Ceiling && ix%6==0) {
                    const auto* t=original;
                    float dx=t[1].xyz[0]-t[0].xyz[0],dy=t[1].xyz[1]-t[0].xyz[1];
                    if (std::fabs(t[0].normal[2])<0.01f && dx*dx+dy*dy>0 && t[2].xyz[2]>t[0].xyz[2]) {
                        float high=t[2].xyz[2];
                        if (skyTile && t[0].st[1]==1 && t[2].st[1]==0)
                            high -= (high-t[0].xyz[2])*sky->second.upperFraction;
                        oe2Walls.push_back({t[0].xyz[0],t[0].xyz[1],dx,dy,t[0].xyz[2],high});
                    }
                }
				if (wallModel && WallModels::Stamp(*wallModel,original,twoSidedWall,wallDetails)) {
					++modeledTriangles;
					continue;
				}
				const auto append = [&](const dxrVertex_t* triangle, bool isSky) {
					if (isSky) {
						// A sky query must terminate on this atlas. A miss or another sky is dark.
						if (!s_worldSkyLight.strength && light != s_skyLights.end()) {
							s_worldSkyLight = light->second;
							std::copy_n(skyTile->begin(), 2, s_worldSkyLight.atlasOrigin);
							ri.Printf(PRINT_DEVELOPER, "DXRT: directional sky light from %s\n", atlas->first.c_str());
						}
						for (int k = 0; k < 3; ++k) {
							auto vertex = triangle[k];
							vertex.st[2] = SkyPortal::surfaceTag;
							std::copy(skyTile->begin(), skyTile->end(), vertex.vtinfo);
							cutoutVertices.push_back(vertex);
						}
						++skyTriangles;
					} else if (cutout) cutoutVertices.insert(cutoutVertices.end(), triangle, triangle + 3);
					else {
						sceneVertexes.insert(sceneVertexes.end(), triangle, triangle + 3);
						mesh->meshTriVertexes.insert(mesh->meshTriVertexes.end(), triangle, triangle + 3);
						mesh->numSceneVertexes += 3;
					}
					++numTriangles;
				};
				if (skyTile) {
					SkyPortal::Split(original, sky->second.upperFraction, append);
					continue;
				}
				append(original, false);
				if (!cutout && relief != s_wallRelief.end() && reliefVertexCount < 1500000) {
					const size_t before = wallDetails.size();
					WallRelief::Stamp(relief->second, original, wallDetails, twoSidedWall);
					reliefVertexCount += wallDetails.size() - before;
				}
			}
		}
	}
	if (mesh->numSceneVertexes <= 0 && wallDetails.empty() && cutoutVertices.empty()) {
		delete mesh;
		ri.Printf(PRINT_WARNING, "DXRT: id Tech 4 render world '%s' has no indexed triangles\n", actualName.c_str());
		return;
	}
	if (dxrMeshList.empty()) dxrMeshList.push_back(mesh);
	else dxrMeshList[0] = mesh;
	const size_t plainVertexCount=mesh->meshTriVertexes.size();
	if (modeledTriangles) ri.Printf(PRINT_DEVELOPER,"DXRT: replaced %d source wall triangles with MD3 tiles\n",modeledTriangles);
	if (skyTriangles) ri.Printf(PRINT_DEVELOPER, "DXRT: %d unlit sky portal triangles\n", skyTriangles);
	sceneVertexes.insert(sceneVertexes.end(),wallDetails.begin(),wallDetails.end());
	mesh->meshTriVertexes.insert(mesh->meshTriVertexes.end(),wallDetails.begin(),wallDetails.end());
	mesh->numSceneVertexes+=(int)wallDetails.size();
	numTriangles+=(int)wallDetails.size()/3;
	if (!wallDetails.empty())
		ri.Printf(PRINT_DEVELOPER,"DXRT: %u wall-relief triangles\n",(unsigned)(wallDetails.size()/3));
	if (hasUpperTier) {
		ri.Printf(PRINT_DEVELOPER,"DXRT: prepared 64-unit gameplay ceiling for '%s'\n",actualName.c_str());
		lowWorld = new dxrMesh_t();
		lowWorld->alphaSurface = mesh->alphaSurface;
		lowWorld->startSceneVertex = (int)sceneVertexes.size();
		for (size_t t=0;t<mesh->meshTriVertexes.size();t+=3) {
			const auto* tri=&mesh->meshTriVertexes[t];
			// Projecting bevels from the upper storey onto the low ceiling creates coplanar slivers.
			if (t>=plainVertexCount && tri[0].xyz[2]>=64.f && tri[1].xyz[2]>=64.f && tri[2].xyz[2]>=64.f) continue;
			for (int k=0;k<3;k++) {
				auto vertex=tri[k];
				vertex.xyz[2]=std::fmin(vertex.xyz[2],64.f);
				sceneVertexes.push_back(vertex);
			}
		}
		lowWorld->numSceneVertexes = (int)sceneVertexes.size()-lowWorld->startSceneVertex;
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
				if (low && (darkForest.trees.empty() || vertex.st[2] != SkyPortal::surfaceTag))
					vertex.xyz[2] = std::fmin(vertex.xyz[2], 64.0f);
				sceneVertexes.push_back(vertex);
			}
			dxrMeshList.push_back(cutouts);
			return cutouts;
		};
		cutoutWorld = appendCutouts(cutoutVertices, false);
		if (lowWorld) lowCutoutWorld = appendCutouts(cutoutVertices, true);
	}
	grass.Finish();
	if (!darkForest.trees.empty()) BuildForestMeshes();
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
