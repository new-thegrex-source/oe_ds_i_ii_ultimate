#pragma once
#include <windows.h>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "EditorScene.h"
#include "ToolsAPI.h"
#include "EditorGrid.h"

namespace oeedit {
struct DragPreview;
class RayPreview;
constexpr UINT RayPreviewFailed=WM_APP+54;
struct Image {
    int width{}, height{};
    std::vector<unsigned char> rgba;
};
class BarTextures {
public:
    void Load(const oeToolsHost_t& host);
    Image Read(const std::string& path) const;
    std::vector<std::string> Names() const;
private:
    struct Entry { int kind,number; unsigned palette; size_t shape; };
    std::map<std::string,Entry> entries;
    std::vector<std::vector<unsigned short>> palettes;
    std::array<std::string,3> bins;
    std::string shapes;
    const oeToolsHost_t* host{};
    bool oe2{};
};
Image ExternalTextureImage();
std::string ReadAsset(const oeToolsHost_t& host, const std::string& path);
Image ReadImage(const oeToolsHost_t& host, const std::string& path, unsigned maxEdge);
std::string ResolveTexture(const std::map<std::string,std::string>& diffuse, const std::string& material);
class Viewport {
public:
    explicit Viewport(const oeToolsHost_t& host) : host(host) {}
    bool Create(HINSTANCE instance, HWND parent);
    void Destroy();
    void SetMaterials(const std::map<std::string,std::string>& values) { diffuse=&values; }
    void SetBarTextures(const BarTextures* values) { bar=values; InvalidateRect(window,nullptr,FALSE); }
    void SetScene(const Scene& scene, bool reset, float minimumExtent=128.f);
    void SetLit(bool value);
    void SetSelection(const ShapeSelection& selected,const ObjectSelection& objects,
                      const VertexSelection& points,const VertexSelection& edges,EditMode tool);
    void SetDragPreview(const DragPreview* preview);
    Vec3 PreviewOffset() const { return movePreview; }
    const std::map<size_t,Scene>& PreviewMeshes() const { return meshPreview; }
    void SetRayPreview(RayPreview* preview);
    bool CancelGesture();
    void SetStep(float value) { snap=value; }
    void SetGameCeiling(bool value) { gameCeiling=value; InvalidateRect(window,nullptr,FALSE); }
    void SetDsModels(bool value) { dsModels=value; InvalidateRect(window,nullptr,FALSE); }
    void SetRotation(Projection plane,const std::optional<Rotation>& preview,bool wall);
    void SetSelectedFaces(const FaceSelection& value) { faces=value; InvalidateRect(window,nullptr,FALSE); }
    void SetCamera(Vec3 origin,float heading);
    bool CanLight() const { return program != 0; }
    HWND window{};
private:
    static LRESULT CALLBACK Proc(HWND window, UINT msg, WPARAM w, LPARAM l);
    LRESULT Handle(UINT msg, WPARAM w, LPARAM l);
    void Draw();
    struct Hit {
        size_t shape=size_t(-1),face=size_t(-1);
        Vec3 position;
        std::optional<std::pair<bool,size_t>> object;
    };
    Hit Pick(POINT cursor) const;
    void Select(const Hit& hit,bool add);
    FaceSelection PickResize(POINT cursor,const Hit& hit) const;
    Vec3 Ray(POINT cursor) const;
    Vec3 DragDelta(POINT cursor) const;
    void UpdateGeometry(POINT cursor);
    void ReportCamera();
    bool Project(Vec3 world,POINT& pixel) const;
    float GizmoLength(Vec3 pivot) const;
    Vec3 Shown(Vec3 p) const;
    unsigned Texture(const std::string& material);
    const oeToolsHost_t& host;
    const Scene* scene{};
    RayPreview* rayPreview{};
    HDC dc{};
    HGLRC context{};
    std::map<std::string,unsigned> textures;
    std::map<std::string,std::vector<unsigned char>> alphaMasks;
    std::map<std::string,Scene> models;
    const std::map<std::string,std::string>* diffuse{};
    const BarTextures* bar{};
    Vec3 position{64,-192,96};
    float yaw{90}, pitch{-12};
    POINT last{};
    bool drag{};
    bool lit{};
    unsigned program{};
    ShapeSelection selection;
    ObjectSelection objects;
    VertexSelection vertices;
    VertexSelection edges;
    FaceSelection faces;
    EditMode mode=EditMode::Draw;
    bool gameCeiling{};
    bool dsModels{};
    float snap=16.f;
    int axis=-1;
    bool geometryDrag{},vertexDrag{},clickSelect{},draftGeometry{},dragged{};
    Vec3 movePreview;
    std::optional<RingDrag> ring;
    std::optional<Rotation> rotation;
    Projection rotatePlane{};
    bool rotateWall{};
    bool faceDragPreview{};
    std::map<size_t,Scene> meshPreview;
    FaceSelection dragFaces;
    Vec3 direction,rightMove,upMove;
    Vec3 draftStart,draftEnd;
    POINT moveStart{},moveAxis{};
    float moveUnits{};
};
}
