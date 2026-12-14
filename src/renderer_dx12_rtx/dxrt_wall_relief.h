#pragma once

// A relief patch is a low, bevelled boss described in the material's repeating UV space.
// The same patch can straddle two world triangles, appear mirrored, or repeat on a long wall.
namespace WallRelief {
struct Point {
    float u, v, h;
};
using Face = std::array<Point, 3>;
using Profile = std::vector<Face>;

inline Point Mix(const Point& a, const Point& b, float t) {
    return {a.u+(b.u-a.u)*t, a.v+(b.v-a.v)*t, a.h+(b.h-a.h)*t};
}

inline float Area(const Point& a, const Point& b, const Point& c) {
    return (b.u-a.u)*(c.v-a.v)-(b.v-a.v)*(c.u-a.u);
}

inline bool ReadPatch(const std::vector<std::string>& tokens, size_t start, Profile& out) {
    // Foot and crown depth in world units, crown inset in each direction, then four UV corners.
    float a[12];
    if (tokens.size()-start < 12 || out.size()>=256) return false;
    for (size_t i=0;i<12;++i) {
        const char* text=tokens[start+i].c_str();
        char* end=nullptr;
        a[i]=std::strtof(text,&end);
        if (end==text || *end || !std::isfinite(a[i])) return false;
    }
    if (a[0]<0 || a[1]<=a[0] || a[1]>8 || a[2]<=0 || a[2]>=.5f || a[3]<=0 || a[3]>=.5f) return false;
    Point rim[4], crown[4];
    for (int i=0;i<4;i++) {
        rim[i]={a[4+i*2],a[5+i*2],a[0]};
        if (rim[i].u<0 || rim[i].u>1 || rim[i].v<0 || rim[i].v>1) return false;
    }
    const float winding=Area(rim[0],rim[1],rim[2]);
    for (int i=0;i<4;i++) {
        if (winding*Area(rim[i],rim[(i+1)%4],rim[(i+2)%4])<=0) return false;
        const float u=(i==1 || i==2) ? 1-a[2] : a[2];
        const float v=i>=2 ? 1-a[3] : a[3];
        crown[i]=Mix(Mix(rim[0],rim[1],u),Mix(rim[3],rim[2],u),v);
        crown[i].h=a[1];
    }
    for (int i=0;i<4;i++) {
        const int j=(i+1)%4;
        out.push_back({rim[i],rim[j],crown[j]});
        out.push_back({rim[i],crown[j],crown[i]});
    }
    out.push_back({crown[0],crown[1],crown[2]});
    out.push_back({crown[0],crown[2],crown[3]});
    return true;
}

// Clip against a single edge of the source triangle. Two triangles intersect in at most six points.
inline int Clip(const Point* in, int count, Point* out, const Point& a, const Point& b, float sign) {
    int n=0;
    Point previous=in[count-1];
    float d0=sign*Area(a,b,previous);
    for (int i=0;i<count;i++) {
        const Point current=in[i];
        const float d1=sign*Area(a,b,current);
        if ((d0<0 && d1>0) || (d0>0 && d1<0))
            out[n++]=Mix(previous,current,d0/(d0-d1));
        if (d1>=0) out[n++]=current;
        previous=current;
        d0=d1;
    }
    return n;
}

inline void Stamp(const Profile& profile, const dxrVertex_t* tri, std::vector<dxrVertex_t>& output, bool twoSided=false) {
    if (std::fabs(tri[0].normal[2])>.01f) return;
    const Point uv[3]={{tri[0].st[0],tri[0].st[1],0},{tri[1].st[0],tri[1].st[1],0},{tri[2].st[0],tri[2].st[1],0}};
    const float area=Area(uv[0],uv[1],uv[2]);
    if (!std::isfinite(area) || std::fabs(area)<.000001f) return;
    const float left=(std::min)({uv[0].u,uv[1].u,uv[2].u}), right=(std::max)({uv[0].u,uv[1].u,uv[2].u});
    const float top=(std::min)({uv[0].v,uv[1].v,uv[2].v}), bottom=(std::max)({uv[0].v,uv[1].v,uv[2].v});
    if ((std::max)({std::fabs(left),std::fabs(right),std::fabs(top),std::fabs(bottom)})>1e6f ||
        (right-left+1)*(bottom-top+1)>512) return;
    const float sign=area>0 ? 1.f : -1.f;
    const size_t first=output.size();
    for (int v=(int)std::floor(top);v<(int)std::ceil(bottom);v++) {
        for (int u=(int)std::floor(left);u<(int)std::ceil(right);u++) {
            for (const auto& face : profile) {
                Point p[8], q[8];
                for (int i=0;i<3;i++) p[i]={face[i].u+u,face[i].v+v,face[i].h};
                int n=Clip(p,3,q,uv[0],uv[1],sign);
                if (n>=3) n=Clip(q,n,p,uv[1],uv[2],sign);
                if (n>=3) n=Clip(p,n,q,uv[2],uv[0],sign);
                if (n<3) continue;
                dxrVertex_t vertices[8];
                for (int i=0;i<n;i++) {
                    const Point& s=q[i];
                    float w1=Area(uv[0],s,uv[2])/area, w2=Area(uv[0],uv[1],s)/area;
                    auto& dst=vertices[i];
                    dst=tri[0];
                    for (int ax=0;ax<3;ax++)
                        dst.xyz[ax] += w1*(tri[1].xyz[ax]-tri[0].xyz[ax])+w2*(tri[2].xyz[ax]-tri[0].xyz[ax])+s.h*tri[0].normal[ax];
                    dst.st[0]=s.u;
                    dst.st[1]=s.v;
                    // This surface already has physical depth. Keep the normal map and finish.
                    const float material=std::floor(dst.st[2]);
                    if (material==-5) dst.st[2]+=1;
                    if (material==-6) dst.st[2]+=6;
                }
                for (int j=1;j+1<n;j++) {
                    int b=j,c=j+1;
                    // Texture transforms can reflect either axis.
                    if (Area(q[0],q[b],q[c])*area<0) std::swap(b,c);
                    if (std::fabs(Area(q[0],q[b],q[c]))<1e-10f) continue;
                    vec3_t edge1,edge2,normal;
                    VectorSubtract(vertices[b].xyz,vertices[0].xyz,edge1);
                    VectorSubtract(vertices[c].xyz,vertices[0].xyz,edge2);
                    CrossProduct(edge1,edge2,normal);
                    if (VectorNormalize(normal)<.000001f) continue;
                    if (DotProduct(normal,tri[0].normal)<0) VectorInverse(normal);
                    for (int k : {0,b,c}) {
                        VectorCopy(normal,vertices[k].normal);
                        output.push_back(vertices[k]);
                    }
                }
            }
        }
    }
    if (twoSided) {
        // A BREW wall is a sheet. The original exporter faces it into the rock and
        // editor recompilation can reverse the same triangle. Both faces are playable.
        const size_t end=output.size();
        for (size_t t=first;t<end;t+=3) {
            for (int k : {0,2,1}) {
                auto vertex=output[t+k];
                vec3_t delta;
                VectorSubtract(vertex.xyz,tri[0].xyz,delta);
                const float distance=DotProduct(delta,tri[0].normal);
                const float cosine=DotProduct(vertex.normal,tri[0].normal);
                for (int axis=0;axis<3;axis++) {
                    vertex.xyz[axis]-=2*distance*tri[0].normal[axis];
                    vertex.normal[axis]-=2*cosine*tri[0].normal[axis];
                }
                output.push_back(vertex);
            }
        }
    }
}
}
