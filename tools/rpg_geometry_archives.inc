#include "../src/zlib/zlib.h"
#include <set>


std::string lowerName(std::string name) {
    for (char& c:name) if (c>='A' && c<='Z') c=char(c-'A'+'a');
    return name;
}

Bytes part(const Bytes& data, size_t offset, size_t size) {
    need(offset<=data.size() && size<=data.size()-offset,"Invalid archive entry range");
    return Bytes(data.begin()+offset,data.begin()+offset+size);
}

#include "rpg_geometry_pk3.inc"

Bytes inflateEntry(const Bytes& data, size_t offset, size_t packed, size_t size, int window) {
    need(offset<=data.size() && packed<=data.size()-offset &&
         packed<=128*1024*1024 && size>0 && size<=32*1024*1024,"Invalid compressed map size");
    Bytes decoded(size);
    z_stream stream{};
    stream.next_in=const_cast<Bytef*>(data.data()+offset);
    stream.avail_in=static_cast<uInt>(packed);
    stream.next_out=decoded.data();
    stream.avail_out=static_cast<uInt>(size);
    need(inflateInit2(&stream,window)==Z_OK,"Cannot initialize decompression");
    const int result=inflate(&stream,Z_FINISH);
    inflateEnd(&stream);
    need(result==Z_STREAM_END && stream.total_out==size,"Invalid compressed map data");
    return decoded;
}

std::string fileName(const std::string& path) {
    const size_t separator=path.find_last_of("/\\");
    return path.substr(separator==std::string::npos ? 0 : separator+1);
}

std::string mapStem(const std::string& name) {
    const auto leaf=fileName(name);
    const auto dot=leaf.find_last_of('.');
    const auto stem=leaf.substr(0,dot);
    need(!stem.empty() && stem.size()<=80 &&
        stem.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos,
        "Unsupported map name in archive");
    return stem;
}

class ArchiveOutput {
public:
    ArchiveOutput(fs::path directory, std::string selector)
        : directory_(std::move(directory)), selector_(lowerName(std::move(selector))) {}

    Assets assets;

    bool selected(const std::string& stem) const {
        return selector_.empty() || selector_==lowerName(stem);
    }

    template<class Decode>
    void convert(const std::string& stem, Decode decode) {
        if (!selected(stem)) return;
        try {
            const Level level=decode();
            writeLevel(level,directory_/stem);
            stems_.push_back(stem);
            for (const auto& entry:level.mesh) materials_.insert(entry.first);
            std::cout<<stem<<": "<<level.count<<" triangles.\n";
            ++written_;
        } catch (const std::exception& error) {
            std::cerr<<stem<<": "<<error.what()<<'\n';
            ++failed_;
        }
    }

    int result(const std::string& mode) {
        need(written_ || failed_,"No matching maps found in the archive");
        if (!written_) return 1;
        const auto name="dx12_RTX_"+mode+"_pak.pk3";
        const auto path=directory_/name;
        auto temp=path;
        temp += ".tmp";
        need(!fs::exists(path) && !fs::exists(temp),"PK3 already exists");
        try {
            PackWriter pack(temp);
            for (const auto& stem:stems_) {
                for (const std::string extension:{".map",".proc"}) {
                    const auto file=stem+extension;
                    pack.add("maps/"+file,load(directory_/file));
                }
            }
            Materials written;
            std::map<std::string,std::string> hdKeys;
            try {
                if (mode=="oeds") packageDsTextures(materials_,assets,pack,written);
                else if (mode=="oe" || mode=="oe2") packageBrewTextures(materials_,assets,pack,written,mode=="oe2",hdKeys);
                else if (mode=="doomrpg") packageDoomTextures(materials_,assets,pack,written);
                else packageIosTextures(materials_,assets,pack,written);
            } catch (const std::out_of_range&) {
                std::cerr<<"Texture data is missing or incomplete.\n";
            } catch (const std::runtime_error& error) {
                std::cerr<<"Texture export stopped: "<<error.what()<<'\n';
            }
            std::string declarations;
            for (const auto& mat : written) {
                declarations += mat + "\n{\n    diffusemap " + mat + ".tga\n    bumpmap "
                              + mat + "_norm.tga\n}\n\n";
            }
            if (!hdKeys.empty()) {
                std::string manifest;
                for (const auto& entry:hdKeys) manifest+=entry.first+"="+entry.second+"\n";
                pack.add("materials/oe2_override_keys.txt",Bytes(manifest.begin(),manifest.end()));
            }
            pack.add("materials/" + mode + ".mtr", Bytes(declarations.begin(), declarations.end()));
            if (written.size()!=materials_.size()) {
                std::cerr<<materials_.size()-written.size()<<" materials have no exported texture.\n";
                std::string missing;
                for (const auto& mat:materials_) if (!written.count(mat)) missing+=mat+"\n";
                pack.add("id4_missing_textures.txt",Bytes(missing.begin(),missing.end()));
            }
            pack.finish();
            fs::rename(temp,path);
            std::cout<<"Packed "<<stems_.size()<<" maps and "<<written.size()<<" textures into "<<name<<".\n";
            return failed_ || written.size()!=materials_.size() ? 1 : 0;
        } catch (...) {
            std::error_code ignored;
            fs::remove(temp,ignored);
            throw;
        }
    }

private:
    fs::path directory_;
    std::string selector_;
    Materials materials_;
    std::vector<std::string> stems_;
    unsigned written_=0, failed_=0;
};

void readZipMaps(const Bytes& zip, const std::wstring& mode, ArchiveOutput& output) {
    need(zip.size()>=22,"Truncated ZIP archive");
    size_t end=zip.size()-22;
    const size_t first=zip.size()>65557 ? zip.size()-65557 : 0;
    while (u32(zip,end)!=0x06054b50 || end+22+u16(zip,end+20)!=zip.size()) {
        need(end>first,"ZIP central directory not found");
        --end;
    }
    const unsigned count=u16(zip,end+10);
    size_t p=u32(zip,end+16);
    const size_t directorySize=u32(zip,end+12);
    need(!u16(zip,end+4) && !u16(zip,end+6) && u16(zip,end+8)==count &&
        count!=65535 && p<=end && directorySize<=end-p,"Unsupported ZIP directory");
    const size_t directoryEnd=p+directorySize;
    for (unsigned i=0;i<count;++i) {
        need(p<=directoryEnd && directoryEnd-p>=46 && u32(zip,p)==0x02014b50,"Invalid ZIP directory entry");
        const unsigned flags=u16(zip,p+8), method=u16(zip,p+10);
        const auto checksum=u32(zip,p+16), packed=u32(zip,p+20), size=u32(zip,p+24);
        const size_t nameLength=u16(zip,p+28), next=p+46+nameLength+u16(zip,p+30)+u16(zip,p+32);
        need(next<=directoryEnd,"Truncated ZIP directory entry");
        const size_t local=u32(zip,p+42);
        const std::string name(zip.begin()+p+46,zip.begin()+p+46+nameLength);
        p=next;
        const auto path=lowerName(name);
        const auto leaf=fileName(path);
        const bool ios=mode!=L"doomrpg";
        const bool inPackages=path.find("/packages/")!=std::string::npos;
        const bool asset=ios ? inPackages && (leaf=="newmappings.bin" || leaf=="newpalettes.bin" ||
            (leaf.rfind("newtexels",0)==0 && leaf.size()==16 && leaf.substr(12)==".bin")) :
            leaf=="mappings.bin" || leaf=="palettes.bin" || leaf=="wtexels.bin";
        const bool map=ios ? inPackages && leaf.size()==14 && leaf.substr(0,6)=="model_" &&
            leaf.substr(10)==".bin" && leaf.find_first_not_of("0123456789",6)==10 :
            leaf.size()>4 && leaf.substr(leaf.size()-4)==".bsp";
        if (!asset && !map) continue;
        const auto decode=[&] {
            need(!(flags&1) && (method==0 || method==8),"Encrypted or unsupported ZIP entry");
            need(local<=zip.size() && zip.size()-local>=30 && u32(zip,local)==0x04034b50,
                "Invalid ZIP local header");
            const size_t payload=local+30+u16(zip,local+26)+u16(zip,local+28);
            need(size>0 && size<=32*1024*1024,"Invalid ZIP resource size");
            Bytes data=method==8 ? inflateEntry(zip,payload,packed,size,-MAX_WBITS) : part(zip,payload,packed);
            need(data.size()==size && crc32(0,data.data(),static_cast<uInt>(data.size()))==checksum,"ZIP CRC mismatch");
            return data;
        };
        if (asset) output.assets.emplace(leaf,decode());
        else output.convert(mapStem(name),[&] {
            const Bytes data=decode();
            return ios ? readIos(data,mode==L"d2rpg") : readDoom(data);
        });
    }
}

void readBarMaps(const Bytes& bar, const std::wstring& mode, ArchiveOutput& output) {
    need(bar.size()>=32 && u16(bar,0)==0x11,"Invalid BREW BAR header");
    const size_t types=u16(bar,6), entries=u32(bar,8), offsets=u32(bar,16), tableEnd=u32(bar,24);
    need(entries<=bar.size() && types<=(bar.size()-entries)/8 && offsets<tableEnd &&
        tableEnd<=bar.size() && (tableEnd-offsets)%4==0,"Invalid BAR directories");
    const size_t total=(tableEnd-offsets)/4;
    for (size_t i=0;i<types;++i) {
        const size_t type=entries+8*i;
        if (u16(bar,type)!=6) continue;
        const unsigned first=u16(bar,type+2), span=u16(bar,type+4);
        const size_t index=u16(bar,type+6);
        need(index<total && span<total-index,"Invalid BAR resource index");
        for (unsigned j=0;j<=span;++j) {
            const size_t at=index+j, start=u32(bar,offsets+4*at);
            const size_t end=at+1<total ? u32(bar,offsets+4*(at+1)) : bar.size();
            need(start>=tableEnd && end<=bar.size() && end>=start+2,"Invalid BAR resource extent");
            const size_t header=u16(bar,start);
            need(header>=2 && header<=end-start,"Invalid BAR resource header");
            const size_t payload=start+header;
            const bool gzip=end-payload>=18 && u16(bar,payload)==0x8b1f;
            std::string leaf;
            if (gzip && (bar[payload+3]&8)) {
                size_t name=payload+10;
                if (bar[payload+3]&4) name+=2+u16(bar,name);
                need(name<end-8,"Invalid BAR gzip header");
                const auto stop=std::find(bar.begin()+name,bar.begin()+end-8,uint8_t(0));
                need(stop!=bar.begin()+end-8,"Invalid BAR gzip filename");
                leaf=lowerName(fileName(std::string(bar.begin()+name,stop)));
            }
            const unsigned id=first+j;
            const auto decode=[&] {
                return gzip ? inflateEntry(bar,payload,end-payload,u32(bar,end-4),MAX_WBITS+16) :
                    part(bar,payload,end-payload);
            };
            if (mode==L"doomrpg") {
                if (leaf=="mappings.bin" || leaf=="palettes.bin" || leaf=="wtexels.bin")
                    output.assets.emplace(leaf,decode());
            } else if ((mode==L"oe2" && (id==1003 || id==1004 || id==1007 || id==1008)) ||
                       (mode==L"oe" && (id==5005 || id==5007 || (id>=7000 && id<8000)))) {
                output.assets.emplace(std::to_string(id),decode());
            }
            if (leaf.size()<5 || leaf.substr(leaf.size()-4)!=".bsp") continue;
            const auto stem=mode==L"doomrpg" ? mapStem(leaf) :
                std::string(mode==L"oe2" ? "oe2_" : "oe1_")+std::to_string(id);
            output.convert(stem,[&] {
                const auto map=decode();
                return mode==L"doomrpg" ? readDoom(map) : readBrewMap(map,mode==L"oe2");
            });
        }
    }
}

using Matrix=std::array<double,16>;
Matrix identity() {
    return {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
}
void multiplyGxMatrix(Matrix& current,const Matrix& transform) {
    Matrix combined{};
    for (int row=0;row<4;++row)
        for (int col=0;col<4;++col)
            for (int j=0;j<4;++j)
                combined[row*4+col]+=transform[row*4+j]*current[j*4+col];
    current=combined;
}

int gxWords(unsigned command) {
    switch (command) {
    case 0: case 0x11: case 0x15: case 0x41: return 0;
    case 0x10: case 0x12: case 0x13: case 0x14: case 0x20: case 0x21: case 0x22:
    case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: case 0x29: case 0x2a:
    case 0x2b: case 0x30: case 0x31: case 0x32: case 0x33: case 0x40: case 0x50:
    case 0x60: case 0x72: return 1;
    case 0x23: case 0x71: return 2;
    case 0x1b: case 0x1c: case 0x70: return 3;
    case 0x1a: return 9;
    case 0x17: case 0x19: return 12;
    case 0x16: case 0x18: return 16;
    case 0x34: return 32;
    default: return -1;
    }
}

int signed10(uint32_t v) {
    const int n=v&1023;
    return n<512 ? n : n-1024;
}

Level readDsGeometry(const Bytes& raw,const Bytes& bsp) {
    const Bytes data=decompress(raw);
    Level level;
    for (size_t start=0;start<data.size();) {
        const size_t header=u32(data,start), size=u32(data,start+4), count=u32(data,start+8);
        need(header>=12 && header<=data.size()-start && count<=(header-12)/12 &&
            size<=data.size()-start-header,"Invalid DS display list chunk");
        const size_t base=start+header,end=base+size;
        std::map<unsigned,unsigned> bindings;
        for (size_t i=0;i<count;++i)
            bindings[u32(data,start+12+12*i)]=u32(data,start+20+12*i);
        Matrix matrix=identity();
        std::vector<Matrix> stack;
        std::vector<Vertex> vertices;
        Vertex rawVertex{};
        unsigned primitive=0;
        size_t emitted=0;
        double textureWidth=8,textureHeight=8;
        std::string mat="textures/oeds/untextured";
        for (size_t p=base;p<end;) {
            need(end-p>=4,"Truncated DS command packet");
            const auto packet=u32(data,p);
            p+=4;
            for (unsigned byte=0;byte<4;++byte) {
                const unsigned op=(packet>>(byte*8))&255;
                const int words=gxWords(op);
                need(words>=0 && size_t(words)*4<=end-p,"Unsupported or truncated DS GX command");
                const size_t parameter=p;
                const auto at=[&](int index){return u32(data,parameter+4*index);};
                const auto fixed=[&](int index){return static_cast<int32_t>(at(index))/4096.0;};
                const auto arg=words ? at(0) : 0;
                p+=size_t(words)*4;
                bool vertex=false;
                Matrix change=identity();
                switch (op) {
                case 0x11: if (stack.size()<31) stack.push_back(matrix); break;
                case 0x12: if (!stack.empty()) {matrix=stack.back();stack.pop_back();} break;
                case 0x15: matrix=identity(); break;
                case 0x16: case 0x18:
                    for (int i=0;i<16;++i) change[i]=fixed(i);
                    if (op==0x16) matrix=identity();
                    multiplyGxMatrix(matrix,change);
                    break;
                case 0x17: case 0x19: case 0x1a:
                    for (int i=0;i<words;++i) change[(i/3)*4+i%3]=fixed(i);
                    if (op==0x17) matrix=identity();
                    multiplyGxMatrix(matrix,change);
                    break;
                case 0x1b: case 0x1c:
                    for (int i=0;i<3;++i) change[(op==0x1b ? 5*i : 12+i)]=fixed(i);
                    multiplyGxMatrix(matrix,change);
                    break;
                case 0x22: rawVertex[3]=signed16(arg)/16.0; rawVertex[4]=signed16(arg>>16)/16.0; break;
                case 0x23:
                    rawVertex[0]=signed16(arg)/4096.0; rawVertex[1]=signed16(arg>>16)/4096.0;
                    rawVertex[2]=signed16(at(1))/4096.0; vertex=true; break;
                case 0x24:
                    for (int i=0;i<3;++i) rawVertex[i]=signed10(arg>>(10*i))/64.0;
                    vertex=true; break;
                case 0x25: case 0x26: case 0x27:
                    rawVertex[op==0x27 ? 1 : 0]=signed16(arg)/4096.0;
                    rawVertex[op==0x25 ? 1 : 2]=signed16(arg>>16)/4096.0;
                    vertex=true; break;
                case 0x28:
                    for (int i=0;i<3;++i) rawVertex[i]+=signed10(arg>>(10*i))/4096.0;
                    vertex=true; break;
                case 0x2a: {
                    const auto binding=bindings.find(static_cast<unsigned>(parameter-base));
                    mat=binding==bindings.end() || !((arg>>26)&7) ?
                        "textures/oeds/untextured" : texture("oeds",binding->second);
                    textureWidth=8u<<((arg>>20)&7);
                    textureHeight=8u<<((arg>>23)&7);
                    break;
                }
                case 0x40: primitive=arg&3; vertices.clear(); emitted=0; break;
                case 0x41: vertices.clear(); emitted=0; break;
                }
                if (!vertex) continue;
                Vertex v{};
                for (int i=0;i<3;++i)
                    v[i]=rawVertex[0]*matrix[i]+rawVertex[1]*matrix[4+i]+rawVertex[2]*matrix[8+i]+matrix[12+i];
                v[1]=-v[1];
                v[3]=rawVertex[3]/textureWidth; v[4]=rawVertex[4]/textureHeight;
                vertices.push_back(v);
                ++emitted;
                const auto tri=[&](int a,int b,int c){level.triangle(mat,vertices[a],vertices[c],vertices[b]);};
                if (primitive==0 && vertices.size()==3) {tri(0,1,2);vertices.clear();}
                else if (primitive==1 && vertices.size()==4) {tri(0,1,2);tri(0,2,3);vertices.clear();}
                else if (primitive==2 && vertices.size()==3) {
                    if (emitted&1) tri(0,1,2); else tri(1,0,2);
                    vertices.erase(vertices.begin());
                } else if (primitive==3 && vertices.size()==4) {
                    tri(0,1,3);tri(0,3,2);
                    vertices.erase(vertices.begin(),vertices.begin()+2);
                }
            }
        }
        start=end;
    }
    if (bsp.size()>=25) {
        const unsigned tile=u16(bsp,17);
        if (tile<1024) level.starts.push_back({(tile%32)*64.0+32,-double(tile/32)*64-32,
            double(signed8(bsp[22])),bsp[19]*360.0/256});
    }
    return level;
}

void readNdsMaps(const Bytes& rom,ArchiveOutput& output) {
    need(rom.size()>=0x60,"Truncated NDS header");
    const size_t fnt=u32(rom,0x40),fntSize=u32(rom,0x44),fat=u32(rom,0x48),fatSize=u32(rom,0x4c);
    need(fnt<=rom.size() && fntSize>=8 && fntSize<=rom.size()-fnt &&
        fat<=rom.size() && fatSize<=rom.size()-fat,"Invalid NitroFS tables");
    const unsigned directories=u16(rom,fnt+6);
    need(directories>0 && directories<=4096 && directories*8<=fntSize,"Invalid NitroFS directory count");
    std::vector<std::pair<unsigned,std::string>> pending{{0,""}};
    std::vector<bool> visited(directories);
    std::map<std::string,std::pair<size_t,size_t>> entries;
    for (size_t i=0;i<pending.size();++i) {
        const auto [id,prefix]=pending[i];
        need(id<directories && !visited[id] && prefix.size()<=240,"Invalid NitroFS directory link");
        visited[id]=true;
        const size_t record=fnt+id*8,end=fnt+fntSize;
        size_t p=fnt+u32(rom,record), file=u16(rom,record+4);
        need(p>=fnt+directories*8 && p<end,"Invalid NitroFS directory offset");
        for (;;) {
            need(p<end,"Truncated NitroFS directory");
            const auto flags=rom[p++];
            if (!flags) break;
            const size_t length=flags&127;
            need(length && length<=end-p,"Invalid NitroFS name");
            const std::string name(rom.begin()+p,rom.begin()+p+length);
            p+=length;
            const auto path=prefix+lowerName(name);
            if (flags&128) {
                need(end-p>=2 && pending.size()<directories,"Invalid NitroFS subdirectory");
                pending.emplace_back(u16(rom,p)&4095,path+"/");
                p+=2;
                continue;
            }
            need(file<fatSize/8,"Invalid NitroFS file ID");
            const size_t start=u32(rom,fat+file*8),stop=u32(rom,fat+file*8+4);
            ++file;
            need(start<=stop && stop<=rom.size(),"Invalid NitroFS file extent");
            entries.emplace(path,std::make_pair(start,stop-start));
        }
    }
    const auto read=[&](const std::string& name) -> Bytes {
        const auto plain=entries.find(name);
        if (plain!=entries.end()) return part(rom,plain->second.first,plain->second.second);
        const auto compressed=entries.find(name+".lz");
        if (compressed!=entries.end() && compressed->second.second)
            return decompress(part(rom,compressed->second.first,compressed->second.second));
        return {};
    };
    for (const std::string name:{"shaders.bin","textures/texels.bin","textures/palettes.bin"}) {
        auto data=read(name);
        if (!data.empty()) output.assets.emplace(name,std::move(data));
    }
    for (const auto& [path,extent]:entries) {
        if (path.rfind("maps/",0)!=0 || path.size()<9 || path.substr(path.size()-3)!=".lz" || !extent.second) continue;
        const auto base=path.substr(0,path.size()-3);
        if (base.size()>=4 && base.substr(base.size()-4)==".bsp") continue;
        output.convert(mapStem(base),[&] {
            const auto bsp=read(base+".bsp");
            Level level=readDsGeometry(part(rom,extent.first,extent.second),bsp);
            const auto light=read(base+".light");
            if (light.size()>=3072) {
                // DS stores a baked RGB grid rather than source positions. Fit
                // one local emitter per 4x4 block using the brightest sample.
                const double height=bsp.size()>23 ?
                    (signed8(bsp[22])+signed8(bsp[23]))*0.5 : 32.0;
                for (int y=0;y<32;y+=4) for (int x=0;x<32;x+=4) {
                    int best=0, bx=x, by=y;
                    for (int j=y;j<y+4;++j) for (int i=x;i<x+4;++i) {
                        const int offset=3*(j*32+i);
                        const int power=light[offset]+light[offset+1]+light[offset+2];
                        if (power>best) {best=power;bx=i;by=j;}
                    }
                    if (best<96) continue;
                    const int p=3*(by*32+bx);
                    level.lights.push_back({bx*64.0+32,-by*64.0-32,height,160,
                        light[p]/255.0,light[p+1]/255.0,light[p+2]/255.0});
                }
            }
            return level;
        });
    }
}


