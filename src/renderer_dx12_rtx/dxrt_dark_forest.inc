static DxrtForest darkForest;
const DxrtForest& DXRT_DarkForest() { return darkForest; }

namespace {
Id4MaterialTile forestTiles[2];
constexpr float foliageFinish = 0.625f;

void PrepareDarkForest(dxrtId4World_t& world, const std::map<std::string, Id4MaterialTile>& skies, const std::string& path) {
	const char* skyImage = "textures/ftexels_hd/flat16";
	const char* skySurface = "textures/oe2/flat_217";
	const auto sky = s_skyPortals.find(skyImage);
	if (world.models.empty() || sky == s_skyPortals.end()) return;
	const auto atlas = skies.find(sky->second.atlas);
	if (atlas == skies.end() || atlas->second[2] <= 0) return;
	void* data = nullptr;
	const int length = FS_ReadFile(path.c_str(), &data);
	if (!data) return;
	std::string text;
	if (length > 0 && length <= 256*1024) text.assign(static_cast<const char*>(data), length);
	FS_FreeFile(data);
	std::istringstream input(text);
	std::string version;
	if (!(input >> version) || (version != "OE2Forest1" && version != "OE2Forest2")) return;
	DxrtForest layer{};
	if (version == "OE2Forest2") {
		for (auto& row : layer.zones) for (int& zone : row)
			if (!(input >> zone) || zone < 0 || zone > 2) return;
	}
	std::vector<DxrtTree> trees;
	while (input >> std::ws && !input.eof()) {
		DxrtTree tree{};
		if (!(input >> tree.x >> tree.y >> tree.width >> tree.height >> tree.yaw) ||
			trees.size() >= 4096 || !(tree.x >= -448 && tree.x <= 2496 && tree.y >= -2496 && tree.y <= 448 &&
			tree.width > 0 && tree.width <= 3 && tree.height > 0 && tree.height <= 3 && std::isfinite(tree.yaw))) return;
		if (version == "OE2Forest2" && (!(input >> tree.palette) || tree.palette < 0 || tree.palette > 2)) return;
		trees.push_back(tree);
	}
	if (trees.empty()) return;
	const char* images[] = {"Textures/STEXELS_HD/SPRITE236.png", "Textures/STEXELS_HD/SPRITE235.png"};
	for (int part = 0; part < 2; ++part) {
		auto& tile = forestTiles[part];
		DXRT_RegisterWorldTexture(images[part], images[part]);
		GL_FindMegaTile(images[part], tile[0], tile[1], tile[2], tile[3]);
		if (tile[0] < 0 || tile[2] <= 0) return;
	}
	layer.trees.swap(trees);
	darkForest = std::move(layer);
	for (auto& model : world.models) {
		for (auto& surface : model.surfaces) {
			const auto image = ImageKey(ResolveId4DiffuseMap(surface.material, MaterialKey(surface.material)));
			if (image == "textures/wtexels_hd/wall17" || image == "textures/wtexels_hd/wall18" ||
				image == "textures/wtexels_hd/wall19" || image == "textures/wtexels_hd/wall20") {
				surface.indexes.clear();
			} else if (image == skyImage) {
				for (auto& vertex : surface.vertices) if (vertex.xyz[2] > 0) vertex.xyz[2] = 384;
			}
		}
	}
	auto& surfaces = world.models.front().surfaces;
	using Point = std::array<float, 3>;
	const auto quad = [&](const char* material, Point first, Point second, Point third, Point fourth, float repeats) {
		dxrtId4Surface_t surface;
		surface.material = material;
		for (const auto& point : {first, second, third, fourth}) {
			const size_t index = surface.vertices.size();
			surface.vertices.push_back({{point[0], point[1], point[2]},
				{index == 1 || index == 2 ? repeats : 0, index >= 2 ? repeats : 0}, {0, 0, 1}});
		}
		surface.indexes = {0, 1, 2, 0, 2, 3};
		surfaces.push_back(std::move(surface));
	};
	constexpr float low = -512, high = 2560, floorZ = -.25f, roof = 385;
	const Point base[] = {{low,-high,floorZ}, {high,-high,floorZ}, {high,-low,floorZ}, {low,-low,floorZ}};
	const Point top[] = {{low,-high,roof}, {high,-high,roof}, {high,-low,roof}, {low,-low,roof}};
	quad("textures/oe2/flat_212", base[0], base[1], base[2], base[3], 48);
	quad(skySurface, top[3], top[2], top[1], top[0], 1);
	for (int side = 0; side < 4; ++side) {
		const int next = (side+1)%4;
		quad(skySurface, base[side], base[next], top[next], top[side], 1);
	}
}

void BuildForestMeshes() {
	const char* models[] = {"models/oe2hd/hollow/model.md3", "models/oe2hd/tree/model.md3"};
	for (int part = 0; part < 2; ++part) {
		auto* sprite = new dxrMesh_t();
		sprite->alphaSurface = qtrue;
		sprite->startSceneVertex = (int)sceneVertexes.size();
		sprite->numSceneVertexes = 6;
		for (int index : {0, 1, 2, 0, 2, 3}) {
			dxrVertex_t vertex{};
			const bool right = index == 1 || index == 2;
			vertex.xyz[1] = right ? 32.f : -32.f;
			vertex.xyz[2] = index >= 2 ? 64.f : 0.f;
			vertex.st[0] = right ? 1.f : 0.f;
			vertex.st[1] = index >= 2 ? 0.f : 1.f;
			vertex.st[2] = 1.f + foliageFinish;
			vertex.normal[0] = 1.f;
			std::copy_n(forestTiles[part].begin(), 4, vertex.vtinfo);
			sceneVertexes.push_back(vertex);
		}
		dxrMeshList.push_back(sprite);
		darkForest.sprites[part] = sprite;
		const auto handle = re.RegisterModel(models[part]);
		if (!handle) continue;
		auto* model = static_cast<dxrMesh_t*>(tr.models[handle]->dxrMesh[0]);
		if (!model) continue;
		darkForest.models[part] = model;
		if (part != 0) continue;
		model->alphaSurface = qfalse;
		for (int index = 0; index < model->numSceneVertexes; ++index) {
			auto& vertex = sceneVertexes[model->startSceneVertex + index];
			// Only the original sprite atlas needs a fallback for its rear
			// swatches. Mapped bark has continuous UVs around each limb.
			if (vertex.st[2] < 0.f || vertex.st[0] < .5f) continue;
			vertex.st[0] = .25f + vertex.xyz[1] / 128.f;
			vertex.st[1] = 1.f - vertex.xyz[2] / 64.f;
		}
	}
	ri.Printf(PRINT_ALL, "DXRT: Forest: %d trees, MD3 pair %s\n", (int)darkForest.trees.size(),
		darkForest.models[0] && darkForest.models[1] ? "ready" : "unavailable");
}
}
