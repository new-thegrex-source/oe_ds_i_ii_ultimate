#include "d3d12/d3d12_local.h"
#include "dxrt_id4_proc.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace {

const int kMaxProcModels = 16384;
const int kMaxProcSurfaces = 262144;
const int kMaxProcVerts = 4 * 1024 * 1024;
const int kMaxProcIndexes = 12 * 1024 * 1024;
static std::unordered_map<std::string, std::string> s_id4DiffuseMaps;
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

} // namespace

bool DXRT_ParseIdTech4Proc(const char* data, size_t length, dxrtId4World_t* world, std::string* error) {
	if (error) error->clear();
	if (!data || !world || !error) return false;
	*world = dxrtId4World_t();
	ProcParser parser(data, length);
	return parser.Parse(*world, *error);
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

	/* id Tech 4 .proc surfaces are indexed meshes. DXR's current world BLAS
	 * consumes a triangle stream, so expand indexes here while keeping each
	 * original material name available for the material-system phase. */
	dxrMesh_t* mesh = new dxrMesh_t();
	mesh->alphaSurface = qfalse;
	mesh->startSceneVertex = (int)sceneVertexes.size();
	mesh->numSceneVertexes = 0;
	int numSurfaces = 0;
	int numTriangles = 0;
	for (size_t m = 0; m < world.models.size(); ++m) {
		const dxrtId4Model_t& model = world.models[m];
		for (size_t s = 0; s < model.surfaces.size(); ++s) {
			const dxrtId4Surface_t& surface = model.surfaces[s];
			float tile[4] = { -1.0f, 0.0f, 0.0f, 0.0f };
			const std::string diffuseMap = ResolveId4DiffuseMap(surface.material);
			DXRT_RegisterWorldTexture(surface.material.c_str(), diffuseMap.c_str());
			GL_FindMegaTile(surface.material.c_str(), tile[0], tile[1], tile[2], tile[3]);
			const bool hasTile = tile[0] >= 0.0f && tile[1] >= 0.0f && tile[2] > 0.0f && tile[3] > 0.0f;
			++numSurfaces;
			for (size_t ix = 0; ix + 2 < surface.indexes.size(); ix += 3) {
				for (int corner = 0; corner < 3; ++corner) {
					const dxrtId4Vertex_t& src = surface.vertices[(size_t)surface.indexes[ix + corner]];
					dxrVertex_t dst = {};
					memcpy(dst.xyz, src.xyz, sizeof(src.xyz));
					dst.st[0] = src.st[0]; dst.st[1] = src.st[1]; dst.st[2] = 0.0f;
					memcpy(dst.normal, src.normal, sizeof(src.normal));
					if (hasTile) memcpy(dst.vtinfo, tile, sizeof(tile));
					else { dst.vtinfo[0] = -1.0f; dst.vtinfo[1] = dst.vtinfo[2] = dst.vtinfo[3] = 0.0f; }
					sceneVertexes.push_back(dst);
					mesh->meshTriVertexes.push_back(dst);
					++mesh->numSceneVertexes;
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
	ri.Printf(PRINT_ALL, "DXRT: id Tech 4 .proc '%s': models=%d surfaces=%d triangles=%d areas=%d portals=%d nodes=%d\n",
		actualName.c_str(), (int)world.models.size(), numSurfaces, numTriangles,
		world.numAreas, (int)world.portals.size(), (int)world.areaNodes.size());
	r_invalidateDXRData = 1;
}
