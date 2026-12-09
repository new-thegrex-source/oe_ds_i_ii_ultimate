#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "../src/renderer/tr_rpg_map_format.h"
#include "../src/cgame_oe2/brew_door_ops.h"

namespace fs = std::filesystem;
using Vertex = std::array<double, 5>;
using Tri = std::array<Vertex, 3>;
using Mesh = std::map<std::string, std::vector<Tri>>;
using Bytes = std::vector<uint8_t>;
struct Light { double x,y,z,radius,r,g,b; };
struct Level {
    std::vector<Light> lights;
    Mesh mesh;
    std::vector<std::array<double, 4>> starts;
    size_t count = 0;

    void triangle(const std::string& mat, const Vertex& a, const Vertex& b, const Vertex& c) {
        if (++count > 1000000) throw std::runtime_error("Too many triangles");
        mesh[mat].push_back({a,b,c});
    }

    void quad(const std::string& mat, const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d) {
        triangle(mat,a,b,c);
        triangle(mat,a,c,d);
    }
};

void need(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Bytes load(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    need(size > 0 && size <= 128LL*1024*1024, "Cannot read input or invalid size");
    Bytes bytes(static_cast<size_t>(size));
    stream.seekg(0);
    need(bool(stream.read(reinterpret_cast<char*>(bytes.data()), size)), "Input read failed");
    return bytes;
}

uint32_t u16(const Bytes& data, size_t p) {
    return data.at(p) | (uint32_t(data.at(p+1)) << 8);
}

uint32_t u32(const Bytes& data, size_t p) {
    return u16(data,p) | (u16(data,p+2) << 16);
}

int signed16(uint32_t value) {
    const int n = value & 65535;
    return n < 32768 ? n : n - 65536;
}

int signed8(uint8_t value) {
    return value < 128 ? value : int(value)-256;
}

std::string texture(const std::string& game, unsigned number) {
    return "textures/" + game + "/tile_" + std::to_string(number);
}

Level readIos(const Bytes& bytes, bool doom2) {
    need(bytes.size() >= 52 && bytes[0] == 3 && u32(bytes,42) == 0xDEADBEEF, "Expected iOS version 3 model");
    const size_t nodes = u16(bytes,11), polyBytes = u16(bytes,13);
    const size_t media = u16(bytes,46), normalHeader = 48+2*media;
    need(u32(bytes,normalHeader) == 0xDEADBEEF, "Invalid model material table");
    const size_t nodeHeader = normalHeader+4+6*u16(bytes,17);
    const size_t type = nodeHeader+4, child = type+3*nodes+8, base = child+8*nodes+8;
    need(nodes && base+polyBytes+4 <= bytes.size() &&
        u32(bytes,nodeHeader) == 0xCAFEBABE && u32(bytes,type+2*nodes) == 0xCAFEBABE &&
        u32(bytes,child-4) == 0xCAFEBABE && u32(bytes,child+4*nodes) == 0xCAFEBABE &&
        u32(bytes,base-4) == 0xCAFEBABE && u32(bytes,base+polyBytes) == 0xCAFEBABE,
        "Invalid model node or polygon table");
    std::vector<size_t> offsets;
    for (size_t i=0; i<nodes; ++i)
        if (u16(bytes,type+2*i) == 65535) {
            const auto offset = u16(bytes,child+2*i);
            need(offset < polyBytes, "Invalid leaf offset");
            offsets.push_back(offset);
        }
    std::sort(offsets.begin(),offsets.end());
    offsets.erase(std::unique(offsets.begin(),offsets.end()),offsets.end());
    offsets.push_back(polyBytes);

    Level level;
    for (size_t leaf=0; leaf+1<offsets.size(); ++leaf) {
        size_t p=base+offsets[leaf];
        const size_t end=base+offsets[leaf+1];
        int meshes=bytes.at(p++);
        while (meshes--) {
            need(end-p >= 6 && u32(bytes,p) == 0x6873656D, "Invalid iOS mesh header");
            const unsigned spec=u16(bytes,p+4);
            p+=6;
            const auto mat=texture(doom2 ? "d2rpg" : "wolf",spec>>7);
            for (unsigned polygon=0; polygon<(spec&127); ++polygon) {
                need(p<end, "Truncated iOS polygon");
                const int flags=bytes[p++];
                const int count=doom2 ? RPG_MAP_POLY_VERTS_D2(flags) : RPG_MAP_POLY_VERTS_WOLF(flags);
                const int axis=doom2 ? RPG_MAP_POLY_AXIS_D2(flags) : RPG_MAP_POLY_AXIS_WOLF(flags);
                need((count!=2 || axis<3) && end-p>=size_t(5*count), "Invalid iOS polygon");
                std::array<Vertex,17> point{};
                for (int i=0;i<count;++i,p+=5)
                    point[i]={bytes[p]*8.0,-bytes[p+1]*8.0,bytes[p+2]*8.0,
                        signed8(bytes[p+3])/16.0,signed8(bytes[p+4])/16.0};
                if (count==2) {
                    point[2]=point[1]; point[3]=point[0];
                    const int uv=(flags & RPG_MAP_POLY_U_DELTA) ? 3 : 4;
                    point[1][axis]=point[0][axis]; point[3][axis]=point[2][axis];
                    point[1][uv]=point[0][uv]; point[3][uv]=point[2][uv];
                }
                for (int i=1;i+1<(count==2 ? 4 : count);++i)
                    level.triangle(mat,point[0],point[i+1],point[i]);
            }
        }
        need(p==end, "Unexpected data at end of iOS leaf");
    }
    const unsigned tile=u16(bytes,5);
    const auto angle=bytes[7];
    if (tile<1024 && angle<8)
        level.starts.push_back({(tile%32)*64.0+32, -double(tile/32)*64.0-32, 0, angle*45.0});
    return level;
}

Level readDoom(const Bytes& bytes) {
    const size_t end=bytes.size();
    need(end>=33+4+2048, "Doom RPG map is too short");
    size_t p=35+10*u16(bytes,33);
    need(p+2<=end-2048, "Invalid Doom RPG node table");
    const size_t lines=u16(bytes,p);
    p+=2;
    need(p+10*lines<=end-2048, "Invalid Doom RPG line table");
    Level level;
    for (size_t i=0;i<lines;++i,p+=10) {
        double x1=bytes[p]*8, y1=-bytes[p+1]*8, x2=bytes[p+2]*8, y2=-bytes[p+3]*8;
        const unsigned flags=u32(bytes,p+6);
        const double length=std::max(std::abs(x2-x1),std::abs(y2-y1));
        if (!length) continue;
        const double shift=(flags&8) ? 3 : ((flags&16) ? -3 : 0);
        if (flags&512) {x1+=shift; x2+=shift;}
        else if (flags&256) {y1-=shift; y2-=shift;}
        const double z1=(flags&32768) ? length : 0, z2=(flags&32768) ? 0 : length;
        level.quad(texture("doomrpg",u16(bytes,p+4)),{x1,y1,z1,0,0},{x2,y2,z2,length/64,0},
            {x2,y2,z2+64,length/64,1},{x1,y1,z1+64,0,1});
    }
    for (unsigned i=0;i<1024;++i) {
        const double x=(i%32)*64.0, y=-double(i/32)*64.0;
        level.quad(texture("doomrpg",bytes[end-2048+i]),
            {x,y,0,0,0},{x,y-64,0,0,1},{x+64,y-64,0,1,1},{x+64,y,0,1,0});
        level.quad(texture("doomrpg",bytes[end-1024+i]),
            {x,y,64,0,0},{x+64,y,64,1,0},{x+64,y-64,64,1,1},{x,y-64,64,0,1});
    }
    const unsigned tile=u16(bytes,28);
    need(tile<1024,"Invalid Doom RPG spawn");
    level.starts.push_back({(tile%32)*64.0+32, -double(tile/32)*64.0-32, 0, bytes[30]*360.0/256});
    return level;
}

#include "../src/cgame_oe/brew_dynamic_lines.h"

Level readBrewMap(const Bytes& bytes, bool sequel) {
    const std::string game=sequel ? "oe2" : "oe";
    const size_t header=sequel ? 25 : 39, spawn=sequel ? 17 : 31;
    need(bytes.size()>=header+4 && bytes.front()==(sequel ? 10 : 7),"Unexpected BREW map version");
    const size_t stride=sequel ? 10 : 9;
    size_t cursor=header+2+10*u16(bytes,header);
    need(cursor+2<=bytes.size(),"Invalid BREW node table");
    const size_t count=u16(bytes,cursor);
    cursor+=2;
    need(count && count<=(bytes.size()-cursor)/stride,"Invalid BREW line table");
    const double floor=bytes[spawn+5];
    double ceiling=bytes[spawn+6]>floor ? bytes[spawn+6] : floor+64;
    std::vector<bool> scriptDoors(count, false);
    size_t oe1Flats = 0;
    if (sequel) {
        // Include upper wall slices even when a level starts under a low ceiling.
        size_t pos = cursor + count * stride;
        need(pos + 4 <= bytes.size(), "Missing sprite counts");
        pos += 4 + 5 * u16(bytes,pos) + 7 * u16(bytes,pos+2);
        need(pos + 2 <= bytes.size(), "Missing tile events");
        pos += 2 + 6 * u16(bytes,pos);
        need(pos + 2 <= bytes.size(), "Missing script table");
        const size_t ops = u16(bytes,pos);
        pos += 2;
        need(ops <= (bytes.size()-pos)/9, "Truncated script table");
        for (size_t i=0; i<ops; ++i, pos+=9) {
            if (bytes[pos]==0x2e && bytes[pos+1]==1)
                ceiling=std::max(ceiling,double(bytes[pos+2]));
            if (OE2_IsDoorOpcode(bytes[pos])) {
                const auto line = u32(bytes, pos+1);
                if (line < count) scriptDoors[line] = true;
            }
        }
    } else {
        size_t pos = cursor + count * stride;
        need(pos + 4 <= bytes.size(), "Missing OE1 sprite counts");
        pos += 4 + 5 * u16(bytes,pos) + 7 * u16(bytes,pos+2);
        need(pos + 2 <= bytes.size(), "Missing OE1 tile events");
        pos += 2 + 4 * u16(bytes,pos);
        need(pos + 2 <= bytes.size(), "Missing OE1 script table");
        const size_t ops = u16(bytes,pos);
        pos += 2;
        need(ops <= (bytes.size()-pos)/9, "Truncated OE1 script table");
        for (size_t i=0; i<ops; ++i, pos+=9) {
            const auto line = u32(bytes,pos+1);
            if (line < count && OE1_IsDoorOpcode(bytes[pos])) scriptDoors[line] = true;
        }
        need(pos + 2 <= bytes.size(), "Missing OE1 map strings");
        const unsigned strings = u16(bytes,pos);
        pos += 2;
        for (unsigned i=0; i<strings; ++i) {
            need(pos + 2 <= bytes.size(), "Truncated OE1 map string");
            pos += 2 + u16(bytes,pos);
        }
        need(pos <= bytes.size() && bytes.size()-pos >= 256+2048, "Missing OE1 flat grid");
        oe1Flats = pos + 256;
    }
    double minX=2048,minY=0,maxX=0,maxY=-2048;
    Level level;
    for (size_t i=0;i<count;++i,cursor+=stride) {
        double x1=bytes[cursor]*8, y1=-bytes[cursor+1]*8;
        double x2=bytes[cursor+2]*8, y2=-bytes[cursor+3]*8;
        const unsigned flags=u32(bytes,cursor+(sequel ? 6 : 5));
        const double length=std::max(std::abs(x2-x1),std::abs(y2-y1));
        if (!length) continue;
        minX=std::min({minX,x1,x2}); minY=std::min({minY,y1,y2});
        maxX=std::max({maxX,x1,x2}); maxY=std::max({maxY,y1,y2});
        if (sequel && ((flags & (8u | 0x40000u | 0x20000000u)) || scriptDoors[i])) continue;
        if (!sequel && ((flags & (2u | 0x40000u | 0x20000000u)) ||
                       OE1_IsDynamicLine(flags) || scriptDoors[i])) continue;
        const double wallBottom=(flags&0xC0010000u) && !(flags&0x10000u) ? std::max(floor,64.0) : floor;
        const double wallTop=(flags&0xC0010000u) ? ceiling : std::min(ceiling,64.0);
        if (wallTop<=wallBottom) continue;
        const double u=(flags&0x8000u) ? length/64 : 0;
        const double v=length/64-u, h=(wallTop-wallBottom)/64;
        if (sequel && wallTop>64 && (flags&0xc0010000u)) {
            const double split=std::max(wallBottom,wallTop-64);
            level.quad(texture(game,bytes[cursor+5]),{x2,y2,split,v,(wallTop-split)/64},{x1,y1,split,u,(wallTop-split)/64},
                       {x1,y1,wallTop,u,0},{x2,y2,wallTop,v,0});
            if (split>wallBottom)
                level.quad(texture(game,bytes[cursor+4]),{x2,y2,wallBottom,v,(split-wallBottom)/64},
                           {x1,y1,wallBottom,u,(split-wallBottom)/64},{x1,y1,split,u,0},{x2,y2,split,v,0});
            continue;
        }
        level.quad(texture(game,bytes[cursor+4]),
            {x2,y2,wallBottom,v,h},{x1,y1,wallBottom,u,h},{x1,y1,wallTop,u,0},{x2,y2,wallTop,v,0});
    }
    {
        if (sequel) need(bytes.size() >= cursor + 2560, "Missing OE2 flat grid");
        const size_t flats = sequel ? bytes.size()-2048 : oe1Flats;
        for (unsigned i=0; i<1024; ++i) {
            const double x=(i%32)*64, y=-double(i/32)*64;
            if (x+64<=minX || x>=maxX || y<=minY || y-64>=maxY) continue;
            for (unsigned pass=0; pass<2; ++pass) {
                const auto id=bytes[flats+pass*1024+i];
                const auto mat="textures/"+game+"/flat_"+std::to_string(id);
                const double z=pass ? ceiling : floor;
                Vertex a{x,y,z,0,0}, b{x+64,y,z,1,0}, c{x+64,y-64,z,1,1}, d{x,y-64,z,0,1};
                if (pass) level.quad(mat,a,b,c,d);
                else level.quad(mat,a,d,c,b);
            }
        }
    }
    if (sequel && cursor+4<=bytes.size()) {
        const size_t standing=u16(bytes,cursor), placed=u16(bytes,cursor+2);
        cursor+=4;
        if (standing*5+placed*7<=bytes.size()-cursor) {
            struct Source { int tile,r,g,b,radius,power,height; };
            static const Source sources[]={
#include "../src/cgame_oe2/remastered_light_sources.inc"
            };
            for (size_t i=0;i<standing+placed;++i) {
                const double x=bytes[cursor]*8.0,y=-bytes[cursor+1]*8.0;
                const bool onFloor=i<standing;
                const int z=onFloor ? 32 : bytes[cursor+2]-32;
                const unsigned tile=bytes[cursor+(onFloor ? 2 : 3)];
                const unsigned flags=u16(bytes,cursor+(onFloor ? 3 : 5));
                cursor+=onFloor ? 5 : 7;
                // Tile 116 activates through entity state, which a static export cannot infer.
                if ((flags&5) || tile==116) continue;
                for (const auto& src:sources) if (tile==unsigned(src.tile)) {
                    const double gain=src.power*0.009/255;
                    level.lights.push_back({x,y,double(z+src.height),double(src.radius),
                        src.r*gain,src.g*gain,src.b*gain});
                    break;
                }
            }
        }
    }
    const unsigned tile=u16(bytes,spawn);
    if (tile<1024)
        level.starts.push_back({(tile%32)*64.0+32, -double(tile/32)*64.0-32,
            floor + (sequel ? 0 : 32), bytes[spawn+2]*360.0/256});
    return level;
}

Bytes decompress(Bytes data) {
    if (data.front()!=0x10) return data;
    const size_t size=u16(data,1)|(size_t(data.at(3))<<16);
    need(size>0,"Empty LZ10 payload");
    size_t p=4;
    Bytes out;
    out.reserve(size);
    while (out.size()<size) {
        const auto flags=data.at(p++);
        for (int bit=7;bit>=0 && out.size()<size;--bit) {
            if (!(flags&(1<<bit))) {out.push_back(data.at(p++)); continue;}
            const unsigned a=data.at(p++), b=data.at(p++);
            const size_t back=((a&15)<<8)+b+1;
            need(back<=out.size(),"Invalid LZ10 back reference");
            for (unsigned i=0;i<(a>>4)+3 && out.size()<size;++i)
                out.push_back(out[out.size()-back]);
        }
    }
    return out;
}

Level readBrew(const Bytes& bytes, const std::string& game, const Bytes& sources) {
    const Bytes data=decompress(bytes);
    Level level;
    std::map<unsigned,unsigned> materials;
    if (!sources.empty()) {
        const auto count=u32(sources,0);
        need(count<=(sources.size()-4)/8,"Invalid BREW source table");
        for (unsigned i=0;i<count;++i) materials[u32(sources,4+8*i)]=u32(sources,8+8*i);
    }
    for (size_t start=0;start<data.size();) {
        const size_t header=u32(data,start), size=u32(data,start+4), count=u32(data,start+8);
        need(header>=12 && header<=data.size()-start && count<=(header-12)/12 &&
            size<=data.size()-start-header,"Invalid BREW geometry chunk");
        const size_t base=start+header, end=base+size;
        std::map<unsigned,unsigned> patches;
        for (size_t i=0;i<count;++i) patches[u32(data,start+12+12*i)]=u32(data,start+20+12*i);
        Vertex vertex{};
        double scale=1;
        unsigned material=0;
        bool inside=false;
        std::vector<Vertex> polygon;
        for (size_t p=base;p<end;) {
            need(end-p>=4,"Truncated BREW command");
            const auto op=data[p];
            p+=4;
            int words=0;
            switch (op) {
            case 0x1b: words=3; break;
            case 0x23: words=2; break;
            case 0x29: case 0x20: case 0x2a: case 0x40: case 0x22: words=1; break;
            case 0x41: break;
            default: throw std::runtime_error("Unsupported command in BREW geometry export");
            }
            need(size_t(words)*4<=end-p,"Truncated BREW command parameters");
            const auto arg=words ? u32(data,p) : 0;
            if (op==0x1b) scale=arg/4096.0;
            if (op==0x2a) material=patches[static_cast<unsigned>(p-base)];
            if (op==0x22) {vertex[3]=signed16(arg)/2048.0; vertex[4]=signed16(arg>>16)/2048.0;}
            if (op==0x40) {inside=true; polygon.clear();}
            if (op==0x23 && inside) {
                vertex[0]=signed16(arg)*scale/4096;
                vertex[1]=-signed16(arg>>16)*scale/4096;
                vertex[2]=signed16(u32(data,p+4))*scale/4096;
                polygon.push_back(vertex);
            }
            if (op==0x41 && inside) {
                const auto entry=materials.find(material);
                const auto mat=texture(game,entry==materials.end() ? material : entry->second);
                for (size_t i=1;i+1<polygon.size();++i)
                    level.triangle(mat,polygon[0],polygon[i+1],polygon[i]);
                inside=false;
            }
            p+=size_t(words)*4;
        }
        need(!inside,"Unterminated BREW polygon");
        start=end;
    }
    return level;
}

size_t objIndex(const std::string& token, size_t size) {
    size_t used=0;
    const auto index=std::stoll(token,&used);
    need(used==token.size() && index!=0,"Invalid OBJ index");
    const auto zero=index<0 ? static_cast<long long>(size)+index : index-1;
    need(zero>=0 && static_cast<size_t>(zero)<size,"OBJ index out of range");
    return static_cast<size_t>(zero);
}

Level readObj(const Bytes& bytes, bool ds) {
    Level level;
    std::vector<Vertex> positions;
    std::vector<std::array<double,2>> uv;
    std::string material="textures/common/caulk", line;
    std::istringstream input(std::string(bytes.begin(),bytes.end()));
    while (std::getline(input,line)) {
        std::istringstream row(line);
        std::string tag;
        row>>tag;
        if (tag=="v") {
            Vertex point{};
            need(bool(row>>point[0]>>point[1]>>point[2]),"Invalid OBJ vertex");
            if (ds) std::swap(point[1],point[2]);
            positions.push_back(point);
        } else if (tag=="vt") {
            std::array<double,2> st{};
            need(bool(row>>st[0]>>st[1]),"Invalid OBJ UV");
            if (ds) st[1]=1-st[1];
            uv.push_back(st);
        } else if (tag=="usemtl") {
            std::string name;
            need(bool(row>>name) && name.find_first_of("\"\\")==std::string::npos,"Invalid OBJ material");
            material=ds ? "textures/oeds/"+name : name;
        } else if (tag=="f") {
            std::vector<Vertex> polygon;
            std::string token;
            while (row>>token && token[0]!='#') {
                const auto slash=token.find('/');
                Vertex v=positions[objIndex(token.substr(0,slash),positions.size())];
                if (slash!=std::string::npos) {
                    const auto end=token.find('/',slash+1);
                    const auto st=token.substr(slash+1,end==std::string::npos ? end : end-slash-1);
                    if (!st.empty()) {
                        const auto& coords=uv[objIndex(st,uv.size())];
                        v[3]=coords[0]; v[4]=coords[1];
                    }
                }
                polygon.push_back(v);
            }
            need(polygon.size()>=3,"Invalid OBJ face");
            for (size_t i=1;i+1<polygon.size();++i)
                if (ds) level.triangle(material,polygon[0],polygon[i+1],polygon[i]);
                else level.triangle(material,polygon[0],polygon[i],polygon[i+1]);
        }
    }
    return level;
}

void writePoint(std::ostream& output, const Vertex& v) {
    output<<"( ";
    for (double component:v) output<<component<<' ';
}

Vertex blend(const Vertex& a, const Vertex& b, double t) {
    Vertex result{};
    for (size_t i=0;i<a.size();++i) result[i]=a[i]+(b[i]-a[i])*t;
    return result;
}

void writeLevel(const Level& level, const fs::path& output) {
    need(level.count>0,"No render geometry found");
    fs::path map=output, proc=output;
    map+=L".map"; proc+=L".proc";
    need(!fs::exists(map) && !fs::exists(proc),"Output already exists");
    if (output.has_parent_path()) fs::create_directories(output.parent_path());
    std::ofstream m(map), p(proc);
    need(m && p,"Cannot create output files");
    m<<std::setprecision(9)<<"Version 2\n{\n\"classname\" \"worldspawn\"\n";
    p<<std::setprecision(9)<<"mapProcFile003\nmodel { \"_area0\" "<<level.mesh.size()<<'\n';
    for (const auto& [material, triangles]:level.mesh) {
        p<<"{ \""<<material<<"\" "<<triangles.size()*3<<' '<<triangles.size()*3<<'\n';
        for (const auto& t:triangles) {
            const auto& [a,b,c]=t;
            const double x=b[0]-a[0],y=b[1]-a[1],z=b[2]-a[2];
            const double nx=y*(c[2]-a[2])-z*(c[1]-a[1]);
            const double ny=z*(c[0]-a[0])-x*(c[2]-a[2]);
            const double nz=x*(c[1]-a[1])-y*(c[0]-a[0]);
            const double length=std::hypot(nx,ny,nz);
            for (const auto& v:t) {
                writePoint(p,v);
                if (length>0) p<<nx/length<<' '<<ny/length<<' '<<nz/length;
                else p<<"0 0 1";
                p<<" )\n";
            }
            if (length<=0) continue;
            m<<"{\npatchDef2\n{\n\""<<material<<"\"\n( 3 3 0 0 0 )\n(\n";
            // A planar quadratic patch with one collapsed edge represents a triangle.
            for (int column=0;column<3;++column) {
                m<<"( ";
                const Vertex edge=blend(a,b,column/2.0);
                for (int row=0;row<3;++row) {
                    writePoint(m,blend(edge,c,row/2.0));
                    m<<") ";
                }
                m<<")\n";
            }
            m<<")\n}\n}\n";
        }
        for (size_t i=0;i<triangles.size()*3;i+=3) p<<i<<' '<<i+1<<' '<<i+2<<'\n';
        p<<"}\n";
    }
    m<<"}\n";
    for (const auto& start:level.starts)
        m<<"{\n\"classname\" \"info_player_start\"\n\"origin\" \""
         <<start[0]<<' '<<start[1]<<' '<<start[2]<<"\"\n\"angle\" \""<<start[3]<<"\"\n}\n";
    for (const auto& light:level.lights)
        m<<"{\n\"classname\" \"light\"\n\"origin\" \""<<light.x<<' '<<light.y<<' '<<light.z
         <<"\"\n\"light_radius\" \""<<light.radius<<' '<<light.radius<<' '<<light.radius
         <<"\"\n\"_color\" \""<<light.r<<' '<<light.g<<' '<<light.b<<"\"\n}\n";
    p<<"}\ninterAreaPortals { 1 0 }\nnodes { 0 }\n";
    m.close(); p.close();
    need(m && p,"Output write failed");
}

#include "rpg_geometry_archives.inc"

int wmain(int argc, wchar_t** argv) {
    if (argc<4 || argc>5) {
        std::cerr<<"Usage: rpg_geometry_to_id4.exe <oe|oe2|oeds|doomrpg|d2rpg|wolf|obj> <input> <output-stem> [sources.bin]\n"
                 <<"Archives: .bar (oe, oe2, doomrpg), .nds (oeds), .ipa (d2rpg, wolf), .zip/.pk3 (doomrpg).\n"
                 <<"For archives, use an output directory and optionally a map stem as the last argument.\n"
                 <<"Standalone maps: native .bsp, BREW geometry .lz, iOS model_XXXX.bin, or OBJ.\n";
        return 2;
    }
    try {
        const std::wstring mode(argv[1]);
        const fs::path input(argv[2]);
        const auto bytes=load(input);
        const auto extension=lowerName(input.extension().string());
        if (extension==".bar" || extension==".ipa" || extension==".nds" ||
            extension==".zip" || extension==".pk3") {
            ArchiveOutput output(argv[3],argc==5 ? fs::path(argv[4]).string() : "");
            if (extension==".bar") {
                need(mode==L"oe" || mode==L"oe2" || mode==L"doomrpg","Select a BREW game for .bar inputs");
                readBarMaps(bytes,mode,output);
            } else if (extension==".nds") {
                need(mode==L"oeds","Select oeds for .nds inputs");
                readNdsMaps(bytes,output);
            } else {
                need(extension==".ipa" ? mode==L"d2rpg" || mode==L"wolf" : mode==L"doomrpg",
                    "Select d2rpg/wolf for .ipa or doomrpg for .zip/.pk3");
                readZipMaps(bytes,mode,output);
            }
            return output.result(fs::path(mode).string());
        }
        Level level;
        if (mode==L"d2rpg" || mode==L"wolf") level=readIos(bytes,mode==L"d2rpg");
        else if (mode==L"doomrpg") level=readDoom(bytes);
        else if (mode==L"obj" || mode==L"oeds") level=readObj(bytes,mode==L"oeds");
        else if (mode==L"oe" || mode==L"oe2") {
            const bool sequel=mode==L"oe2";
            if (bytes.front()==(sequel ? 10 : 7)) {
                need(argc==4,"sources.bin is only supported for LZ geometry exports");
                level=readBrewMap(bytes,sequel);
            } else {
                level=readBrew(bytes,sequel ? "oe2" : "oe",argc==5 ? load(argv[4]) : Bytes{});
            }
        }
        else throw std::runtime_error("Unknown input format");
        need(argc==4 || mode==L"oe" || mode==L"oe2","sources.bin is only supported for BREW exports");
        writeLevel(level,argv[3]);
        std::cout<<"Exported "<<level.count<<" triangles.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr<<"Conversion failed: "<<e.what()<<'\n';
        return 1;
    }
}
