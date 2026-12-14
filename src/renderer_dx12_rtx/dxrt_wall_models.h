#pragma once
#include "../renderer/tr_oe_wallmesh.h"

namespace WallModels {
struct Face {
    std::array<oeWallVertex_t,3> points;
    float left, right, top, bottom;
    size_t skin;
};
struct Model {
    std::vector<Face> faces;
    std::vector<std::string> shaders;
    std::vector<dxrVertex_t> layouts;
};
using Cache = std::map<std::string,Model>;

inline void ReadFace(void* context, const char* shader, const oeWallVertex_t* points) {
    auto& m=*static_cast<Model*>(context);
    auto found=std::find(m.shaders.begin(),m.shaders.end(),shader);
    const size_t skin=found-m.shaders.begin();
    if (skin==m.shaders.size()) m.shaders.emplace_back(shader);
    Face face{};
    std::copy(points,points+3,face.points.begin());
    face.left=(std::min)({points[0].u,points[1].u,points[2].u});
    face.right=(std::max)({points[0].u,points[1].u,points[2].u});
    face.top=(std::min)({points[0].v,points[1].v,points[2].v});
    face.bottom=(std::max)({points[0].v,points[1].v,points[2].v});
    face.skin=skin;
    m.faces.push_back(face);
}

inline const Model* Find(Cache& cache,const std::string& diffuse) {
    char path[MAX_QPATH];
    if (!OE_WallModelPath(diffuse.c_str(),path)) return nullptr;
    auto [it,inserted]=cache.try_emplace(path);
    auto& model=it->second;
    if (inserted) {
        void* file=nullptr;
        const int length=(ri.FS_ReadFile)(path,&file);
        if (file) {
            if (!OE_WallRead(file,length,ReadFace,&model)) {
                ri.Printf(PRINT_WARNING,"DXRT: invalid wall model %s\n",path);
                model.faces.clear();
            }
            (ri.FS_FreeFile)(file);
            model.layouts.resize(model.shaders.size());
            for (size_t s=0;s<model.layouts.size();s++) {
                auto& layout=model.layouts[s];
                if (!DXRT_ModelMaterial(model.shaders[s].c_str(),layout)) layout.vtinfo[2]=0;
            }
        }
    }
    return model.faces.empty() ? nullptr : &model;
}

// Project a tile onto each actual source triangle. Clipping in texture space
// also handles a mirror, a partial tile, or a diagonal through a window recess.
inline bool Stamp(const Model& model, const dxrVertex_t tri[3], bool bothSides,
                  std::vector<dxrVertex_t>& output) {
    if (std::fabs(tri[0].normal[2])>.01f) return false;
    oeWallUV_t uv[3];
    for (int i=0;i<3;i++) uv[i]={tri[i].st[0],tri[i].st[1]};
    const float du1=uv[1].u-uv[0].u,dv1=uv[1].v-uv[0].v,du2=uv[2].u-uv[0].u,dv2=uv[2].v-uv[0].v;
    const float det=du1*dv2-du2*dv1;
    if (!std::isfinite(det) || std::fabs(det)<1.e-7f) return false;
    const float left=(std::min)({uv[0].u,uv[1].u,uv[2].u}),right=(std::max)({uv[0].u,uv[1].u,uv[2].u});
    const float top=(std::min)({uv[0].v,uv[1].v,uv[2].v}),bottom=(std::max)({uv[0].v,uv[1].v,uv[2].v});
    if ((right-left+1)*(bottom-top+1)>512 || (std::max)({std::fabs(left),std::fabs(right),std::fabs(top),std::fabs(bottom)})>1e6f) return false;
    vec3_t u,v,normal,nu,nv;
    VectorCopy(tri[0].normal,normal);
    if (VectorNormalize(normal)<.01f) return false;
    for (int j=0;j<3;j++) {
        float a=tri[1].xyz[j]-tri[0].xyz[j],b=tri[2].xyz[j]-tri[0].xyz[j];
        u[j]=(a*dv2-b*dv1)/det; v[j]=(b*du1-a*du2)/det;
    }
    // Columns of the inverse transpose for the authored (depth, right, up) basis.
    CrossProduct(v,normal,nu); CrossProduct(normal,u,nv);
    const float volume=DotProduct(nu,u);
    if (std::fabs(volume)<.001f) return false;
    VectorScale(nu,64.f/volume,nu); VectorScale(nv,-64.f/volume,nv);
    const float depthScale=VectorLength(v)/64.f;
    const size_t first=output.size();
    for (int y=(int)std::floor(top);y<(int)std::ceil(bottom);y++) {
        for (int x=(int)std::floor(left);x<(int)std::ceil(right);x++) {
            oeWallUV_t edges[3];
            for (int k=0;k<3;k++) edges[k]={uv[k].u-x,uv[k].v-y};
            for (const auto& face:model.faces) {
                if (face.right+x<left || face.left+x>right || face.bottom+y<top || face.top+y>bottom) continue;
                oeWallVertex_t poly[10];
                int n=OE_WallClip(face.points.data(),edges,3,det>0 ? 1.f : -1.f,poly);
                if (n<3) continue;
                dxrVertex_t pts[10];
                for (int j=0;j<n;j++) {
                    const auto& p=poly[j];
                    auto& dst=pts[j];
                    dst=model.layouts[face.skin].vtinfo[2]>0 ? model.layouts[face.skin] : tri[0];
                    float mat=std::floor(dst.st[2]);
                    if (mat==-5) dst.st[2]+=1; else if (mat==-6) dst.st[2]+=6;
                    dst.st[0]=p.st[0];dst.st[1]=p.st[1];
                    for (int k=0;k<3;k++) {
                        dst.xyz[k]=tri[0].xyz[k]+(p.u-edges[0].u)*u[k]+(p.v-edges[0].v)*v[k]+p.h*depthScale*normal[k];
                        dst.normal[k]=normal[k]*(p.n[0]/depthScale)+nu[k]*p.n[1]+nv[k]*p.n[2];
                    }
                    VectorNormalize(dst.normal);
                }
                for (int j=1;j+1<n;j++) {
                    vec3_t a,b,perp;
                    VectorSubtract(pts[j].xyz,pts[0].xyz,a);VectorSubtract(pts[j+1].xyz,pts[0].xyz,b);
                    CrossProduct(a,b,perp);
                    if (DotProduct(perp,perp)<1.e-12f) continue;
                    int mid=j,end=j+1;
                    // Match the source world winding. Reflected UV bases reverse it.
                    if (DotProduct(perp,pts[0].normal)*det*volume<0) std::swap(mid,end);
                    for (int k:{0,mid,end}) output.push_back(pts[k]);
                }
            }
        }
    }
    if (bothSides) {
        const size_t end=output.size();
        for (size_t t=first;t<end;t+=3) {
            for (int k:{0,2,1}) {
                auto p=output[t+k];
                vec3_t fromWall;
                VectorSubtract(p.xyz,tri[0].xyz,fromWall);
                const float h=DotProduct(fromWall,normal),d=DotProduct(p.normal,normal);
                VectorMA(p.xyz,-2*h,normal,p.xyz);VectorMA(p.normal,-2*d,normal,p.normal);
                output.push_back(p);
            }
        }
    }
    return output.size()>first;
}
}
