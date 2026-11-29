using Assets=std::map<std::string,Bytes>;
using Materials=std::set<std::string>;

void le16(Bytes& out,unsigned v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v>>8));
}
void le32(Bytes& out,uint32_t v) {
    le16(out,v); le16(out,v>>16);
}
void append(Bytes& out,const std::string& value) {
    out.insert(out.end(),value.begin(),value.end());
}

class PackWriter {
public:
    explicit PackWriter(const fs::path& path):stream_(path,std::ios::binary) {
        need(bool(stream_),"Cannot create PK3");
    }
    void add(const std::string& name,const Bytes& bytes) {
        const auto offset=stream_.tellp();
        need(offset>=0 && offset<0xffffffffLL && bytes.size()<0xffffffffULL && count_<65534,"PK3 size limit exceeded");
        ++count_;
        const auto checksum=crc32(0,bytes.data(),static_cast<uInt>(bytes.size()));
        Bytes fields;
        le16(fields,20); le16(fields,0); le16(fields,0);
        le16(fields,0); le16(fields,33);
        le32(fields,checksum); le32(fields,uint32_t(bytes.size())); le32(fields,uint32_t(bytes.size()));
        le16(fields,unsigned(name.size())); le16(fields,0);
        Bytes local;
        le32(local,0x04034b50); local.insert(local.end(),fields.begin(),fields.end());
        append(local,name); write(local); write(bytes);

        le32(directory_,0x02014b50); le16(directory_,20);
        directory_.insert(directory_.end(),fields.begin(),fields.end());
        le16(directory_,0); le16(directory_,0); le16(directory_,0);
        le32(directory_,0); le32(directory_,uint32_t(offset)); append(directory_,name);
    }
    void finish() {
        const auto offset=stream_.tellp();
        need(offset>=0 && offset<0xffffffffLL,"PK3 size limit exceeded");
        write(directory_);
        Bytes end;
        le32(end,0x06054b50);le16(end,0);le16(end,0);le16(end,count_);le16(end,count_);
        le32(end,uint32_t(directory_.size()));le32(end,uint32_t(offset));le16(end,0);
        write(end);
        stream_.close();
        need(bool(stream_),"PK3 write failed");
    }
private:
    void write(const Bytes& bytes) {
        if (!bytes.empty()) stream_.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
        need(bool(stream_),"PK3 write failed");
    }
    std::ofstream stream_;
    Bytes directory_;
    unsigned count_=0;
};

using Pixel=std::array<uint8_t,4>;
Pixel rgb565(unsigned v) {
    return {uint8_t((v>>11)*255/31),uint8_t(((v>>5)&63)*255/63),uint8_t((v&31)*255/31),255};
}
Pixel rgb555(unsigned v,unsigned alpha=255) {
    return {uint8_t((v&31)*255/31),uint8_t(((v>>5)&31)*255/31),uint8_t(((v>>10)&31)*255/31),uint8_t(alpha)};
}
template<class Read>
Bytes tga(unsigned width,unsigned height,Read pixel) {
    need(width && height && width<=1024 && height<=1024,"Unsupported texture dimensions");
    Bytes out(18,0);
    out[2]=2;
    out[12]=uint8_t(width);out[13]=uint8_t(width>>8);
    out[14]=uint8_t(height);out[15]=uint8_t(height>>8);
    out[16]=32;out[17]=0x28;
    out.reserve(18+4ull*width*height);
    for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x) {
        const auto rgba=pixel(x,y);
        out.insert(out.end(),{rgba[2],rgba[1],rgba[0],rgba[3]});
    }
    return out;
}
unsigned materialNumber(const std::string& name) {
    const auto pos=name.rfind("/tile_");
    need(pos!=std::string::npos,"Unknown material key");
    return unsigned(std::stoul(name.substr(pos+6)));
}

void packageDsTextures(const Materials& materials,const Assets& assets,PackWriter& pack,Materials& written) {
    const auto& shader=assets.at("shaders.bin");
    const auto& texels=assets.at("textures/texels.bin");
    const auto& palettes=assets.at("textures/palettes.bin");
    const size_t palCount=u32(shader,0),texCount=u32(shader,4),modelCount=u32(shader,8),shaderCount=u32(shader,12);
    need(std::max({palCount,texCount,modelCount,shaderCount})<=65536,"Invalid DS texture counts");
    const size_t palBase=16+11*texCount;
    size_t p=palBase+4*(palCount+modelCount);
    std::map<unsigned,std::pair<unsigned,unsigned>> binding;
    for (size_t i=0;i<shaderCount;++i) {
        const unsigned key=u16(shader,p+1), pal=u16(shader,p+3), tex=u16(shader,p+5);
        if (!(key&15) || !binding.count(key>>4)) binding[key>>4]={pal,tex};
        p+=8+shader.at(p+7);
    }
    for (const auto& mat:materials) {
        if (mat=="textures/oeds/untextured") {
            pack.add(mat+".tga",tga(2,2,[](unsigned,unsigned){return Pixel{200,200,200,255};}));
            written.insert(mat);continue;
        }
        const unsigned id=materialNumber(mat)&4095;
        const auto it=binding.find(id);
        if (it==binding.end()) continue;
        const auto [pal,index]=it->second;
        if (index>=texCount) continue;
        const size_t rec=16+11*index;
        const unsigned fmt=shader.at(rec)&15;
        if (fmt!=1 && fmt!=2 && fmt!=3 && fmt!=4 && fmt!=6 && fmt!=7) continue;
        const unsigned w=shader.at(rec+3) ? shader.at(rec+3) : 256;
        const unsigned h=shader.at(rec+4) ? shader.at(rec+4) : 256;
        const unsigned bw=8u<<(shader.at(rec+1)&7),bh=8u<<(shader.at(rec+2)&7);
        const size_t start=index ? u32(shader,rec-6) : 0,end=u32(shader,rec+5);
        need(end>start,"Invalid DS texel offsets");
        const auto raw=decompress(part(texels,start,end-start));
        const size_t palStart=pal && pal<=palCount ? u32(shader,palBase+4*(pal-1)) : 0;
        const size_t palEnd=pal<palCount ? u32(shader,palBase+4*pal) : palStart;
        pack.add(mat+".tga",tga(bw,bh,[&](unsigned x,unsigned y) {
            const auto pixel=std::min(y,h-1)*w+std::min(x,w-1);
            if (fmt==7) {
                const auto color=u16(raw,2*pixel);
                return rgb555(color,color&0x8000 ? 255 : 0);
            }
            unsigned idx=0,alpha=255;
            if (fmt==1 || fmt==6) {
                const auto packed=raw.at(pixel);
                idx=fmt==1 ? packed&31 : packed&7;
                alpha=fmt==1 ? (packed>>5)*255/7 : (packed>>3)*255/31;
            } else if (fmt==2) idx=(raw.at(pixel/4)>>((pixel&3)*2))&3;
            else if (fmt==3) idx=(raw.at(pixel/2)>>((pixel&1)*4))&15;
            else idx=raw.at(pixel);
            const size_t color=palStart+2*idx;
            return rgb555(color+2<=palEnd ? u16(palettes,color) : 0x7c1f,alpha);
        }));
        written.insert(mat);
    }
}

Bytes brewTexel(const Assets& assets,bool sequel,bool flat,unsigned index) {
    if (!sequel) {
        const auto it=assets.find(std::to_string((flat ? 7000 : 7512)+index));
        return it==assets.end() ? Bytes{} : it->second;
    }
    const auto& data=assets.at(flat ? "1008" : "1007");
    const size_t count=u32(data,0), base=4+count*4;
    if (index>=count || base>data.size()) return {};
    const size_t start=4+u32(data,4+4*index);
    const size_t end=index+1<count ? 4+u32(data,8+4*index) : data.size();
    return end>start ? part(data,start,end-start) : Bytes{};
}

void packageBrewTextures(const Materials& materials,const Assets& assets,PackWriter& pack,Materials& written,bool sequel,std::map<std::string,std::string>& hdKeys) {
    const auto& mapping=assets.at(sequel ? "1004" : "5007");
    const auto& palette=assets.at(sequel ? "1003" : "5005");
    const size_t walls=u32(mapping,0), flats=u32(mapping,4), sprites=u32(mapping,8), wallRemap=u32(mapping,12);
    const size_t remap=24+(walls+flats+sprites)*8;
    std::vector<size_t> palettes;
    for (size_t i=0,p=2;i<u16(palette,0);++i) {
        palettes.push_back(p);
        p+=2+2*u16(palette,p);
    }
    for (const auto& mat:materials) {
        const bool flat=mat.find("/flat_")!=std::string::npos;
        unsigned idx=0;
        if (flat) {
            idx=mat.find("/flat_ceiling")!=std::string::npos && flats>1 ? 1 : 0;
            if (sequel && mat.find_last_of('_')+1<mat.size() && std::isdigit(mat.back())) {
                const unsigned tile=unsigned(std::stoul(mat.substr(mat.find_last_of('_')+1)));
                if (tile>=u32(mapping,16)) continue;
                idx=u16(mapping,remap+2*(wallRemap+tile));
            }
            if (idx>=flats) continue;
        } else {
            const unsigned tile=materialNumber(mat);
            if (tile>=wallRemap) continue;
            idx=u16(mapping,remap+2*tile);
            if (idx>=walls) continue;
        }
        const size_t rec=24+8*(flat ? walls+idx : idx);
        const unsigned block=u32(mapping,rec), pal=u32(mapping,rec+4);
        if (sequel) hdKeys[mat]=(flat ? "FLAT" : "WALL")+std::to_string(block);
        if (pal>=palettes.size()) continue;
        const auto raw=brewTexel(assets,sequel,flat,block);
        if (raw.empty()) continue;
        const unsigned width=flat ? 64 : 117;
        const auto palOfs=palettes[pal];
        const unsigned colors=u16(palette,palOfs);
        if (!colors) continue;
        pack.add(mat+".tga",tga(width,width,[&](unsigned x,unsigned y) {
            // Native BREW walls/flats store vertical columns in reverse X order.
            const auto pixel=(width-1-x)*width+y;
            const unsigned packed=raw.front()==4 ? raw.at(1+pixel/2) : raw.at(1+pixel);
            const unsigned index=raw.front()==4 ? (packed>>((pixel&1)*4))&15 : packed;
            return rgb565(u16(palette,palOfs+2+2*(index%colors)));
        }));
        written.insert(mat);
    }
}

void packageDoomTextures(const Materials& materials,const Assets& assets,PackWriter& pack,Materials& written) {
    const auto& mappings=assets.at("mappings.bin");
    const auto& texels=assets.at("wtexels.bin");
    const auto& palette=assets.at("palettes.bin");
    const size_t records=u32(mappings,0), count=u32(mappings,8);
    const size_t lookup=16+8*(records+u32(mappings,4));
    for (const auto& mat:materials) {
        const unsigned tile=materialNumber(mat);
        if (tile>=count) continue;
        const unsigned media=u16(mappings,lookup+tile*2);
        if (media>=records) continue;
        const size_t texel=4+u32(mappings,16+8*media)/2, pal=4+2ull*u32(mappings,20+8*media);
        pack.add(mat+".tga",tga(64,64,[&](unsigned x,unsigned y) {
            const auto pixel=y*64+x;
            const unsigned index=(texels.at(texel+pixel/2)>>((pixel&1)*4))&15;
            return rgb565(u16(palette,pal+2*index));
        }));
        written.insert(mat);
    }
}

void packageIosTextures(const Materials& materials,const Assets& assets,PackWriter& pack,Materials& written) {
    const auto& mapping=assets.at("newmappings.bin");
    const auto& palette=assets.at("newpalettes.bin");
    constexpr size_t dimension=1024,paletteTable=10240,texelTable=14336;
    need(mapping.size()>=texelTable+4096,"Invalid iOS texture mappings");
    std::array<size_t,1024> palOffset{}, texelOffset{};
    std::array<unsigned,1024> texelFile{};
    for (unsigned i=0, page=0; i<1024; ++i) {
        const auto pal=u32(mapping,paletteTable+4*i), tex=u32(mapping,texelTable+4*i);
        palOffset[i]=i ? palOffset[i-1] : 0;
        if (i) {
            const auto prev=u32(mapping,paletteTable+4*(i-1));
            if (!(prev&0x80000000)) palOffset[i]+=2ull*(prev&0x3fffffff)+4;
        }
        static constexpr size_t pageLimit=0x40000;
        if (i) {
            texelOffset[i]=texelOffset[i-1];
            const auto prev=u32(mapping,texelTable+4*(i-1));
            if (!(prev&0x80000000)) texelOffset[i]+=(prev&0x3fffffff)+5ull;
            if (texelOffset[i]>pageLimit) { ++page; texelOffset[i]=0; }
        }
        texelFile[i]=page;
        (void)pal;(void)tex;
    }
    for (const auto& mat:materials) {
        const unsigned tile=materialNumber(mat);
        if (tile>=511) continue;
        const unsigned image=u16(mapping,2*tile);
        if (image>=1024 || image==u16(mapping,2*(tile+1))) continue;
        const auto resolve=[&](size_t table) {
            const auto record=u32(mapping,table+4*image);
            return record&0x80000000 ? record&1023 : image;
        };
        const auto tex=resolve(texelTable),pal=resolve(paletteTable);
        const auto colorCount=u32(mapping,paletteTable+4*pal)&0x3fffffff;
        const auto texelCount=(u32(mapping,texelTable+4*tex)&0x3fffffff)+1;
        const auto dim=mapping[dimension+image];
        const unsigned width=1u<<(dim>>4), height=1u<<(dim&15);
        if (!colorCount || width>1024 || height>1024 || width*height>texelCount) continue;
        std::ostringstream name;
        name<<"newtexels"<<std::setw(3)<<std::setfill('0')<<texelFile[tex]<<".bin";
        const auto file=assets.find(name.str());
        if (file==assets.end()) continue;
        pack.add(mat+".tga",tga(width,height,[&](unsigned x,unsigned y) {
            const unsigned idx=file->second.at(texelOffset[tex]+y*width+x);
            if (idx>=colorCount) return Pixel{0,0,0,0};
            const auto color=u16(palette,palOffset[pal]+2*idx);
            return color==0xf81f ? Pixel{255,0,255,0} : rgb565(color);
        }));
        written.insert(mat);
    }
}
