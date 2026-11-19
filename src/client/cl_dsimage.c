/* Original Nintendo DS UI assets: shaders.bin and sparse UI_Shapes scanlines.
 * Recovered from ARM9 USA 02063510/02063594/020643d4. No game assets are embedded. */
#include "client.h"
static unsigned U16(const byte *p){return p[0]|p[1]<<8;}
static unsigned U32(const byte *p){return U16(p)|(U16(p+2)<<16);}
static byte *Read(const char *name,int *size){
    byte *p;*size=CL_DsFile(name,NULL,0);if(*size<=0)return NULL;
    p=malloc(*size);if(!p)return NULL;
    if(CL_DsFile(name,p,*size)!=*size){free(p);return NULL;}return p;
}
static unsigned short Color(unsigned c){return ((c&31)<<11)|(((c>>5)&31)<<6)|((c>>10)&31);}
static byte *Lz(const byte *b,int size,int *len){
    byte *out;int n,p=0,k=0,bit,f;
    if(size<1)return NULL;
    n=b[0]==16 && size>=4 ? U32(b)>>8 : size;
    if(n<1 || n>4*1024*1024)return NULL;
    out=malloc(n);if(!out)return NULL;
    if(b[0]!=16){memcpy(out,b,n);*len=n;return out;}
    p=4;
    while(k<n && p<size){
        f=b[p++];for(bit=7;bit>=0 && k<n;bit--){
            if(f&(1<<bit)){
                int count,back;if(p+2>size)goto bad;
                count=(b[p]>>4)+3;back=((b[p]&15)<<8|b[p+1])+1;p+=2;
                if(back>k)goto bad;while(count-- && k<n){out[k]=out[k-back];k++;}
            }else{if(p>=size)goto bad;out[k++]=b[p++];}
        }
    }
    if(k!=n)goto bad;*len=n;return out;
bad:free(out);return NULL;
}
static int Shape(unsigned key,unsigned short *dst,int max,int *info){
    byte *offset=NULL,*shapes=NULL,*paloff=NULL,*pal=NULL,*s,*colors;
    int a,b,c,d,ok=0,w,h,bpp,rowSize,at,y,i,np;unsigned id=key&65535,pid=key>>16,start,end,ps;
    offset=Read("images/UI_Shape_Offset.bin",&a);shapes=Read("images/UI_Shapes.bin",&b);
    paloff=Read("images/UI_Palette_Offset.bin",&c);pal=Read("images/UI_Palettes.bin",&d);
    if(!offset||!shapes||!paloff||!pal||id>=(unsigned)a/4||pid>=(unsigned)c/4)goto done;
    start=id?U32(offset+4*(id-1)):0;end=U32(offset+4*id);
    ps=pid?U32(paloff+4*(pid-1)):0;
    if(start>end||end>(unsigned)b||end-start<7||ps>=(unsigned)d)goto done;
    s=shapes+start;bpp=s[0];w=U16(s+1);h=U16(s+3);rowSize=U16(s+5);
    if((bpp!=4&&bpp!=8)||w<1||w>512||h<1||h>2048||rowSize>end-start-7)goto done;
    info[0]=w;info[1]=h;ok=1;if(!dst)goto done;
    if(max<w*h){ok=0;goto done;}
    np=pal[ps]?pal[ps]:256;if(ps+1+np*2>(unsigned)d){ok=0;goto done;}
    colors=pal+ps+1;for(i=0;i<w*h;i++)dst[i]=0xf81f;
    at=7;
    for(y=0;y<h;y++){
        int runs,pxIndex=0,r;
        if(at>=7+rowSize){ok=0;goto done;}runs=s[at++];
        if(runs){if(at+2>7+rowSize){ok=0;goto done;}pxIndex=U16(s+at);at+=2;}
        for(r=0;r<runs;r++){
            int x,n,j;if(at+2>7+rowSize){ok=0;goto done;}x=s[at++];n=s[at++];if(!n)n=256;
            if(x+n>w){ok=0;goto done;}
            for(j=0;j<n;j++,pxIndex++){
                unsigned pi=7+rowSize+(bpp==4?pxIndex/2:pxIndex),v;
                if(pi>=end-start){ok=0;goto done;}v=s[pi];if(bpp==4)v=(v>>((pxIndex&1)*4))&15;
                if(v>=(unsigned)np){ok=0;goto done;}dst[y*w+x+j]=Color(U16(colors+v*2));
            }
        }
    }
done:free(offset);free(shapes);free(paloff);free(pal);return ok;
}
static int Texture(unsigned key,unsigned short *dst,int max,int *info){
    byte *b=NULL,*tex=NULL,*pal=NULL,*raw=NULL;int size,ts,ps,rawSize=0,p=16,i,ok=0;
    unsigned np,nt,nm,ns,ti=0,pi=0,start=0,end,fmt,w,h,last=0;const byte *t=NULL;
    b=Read("shaders.bin",&size);if(!b||size<16)goto done;
    np=U32(b);nt=U32(b+4);nm=U32(b+8);ns=U32(b+12);
    if(np>65536||nt>65536||nm>65536||ns>65536||16+nt*11+(np+nm)*4>(unsigned)size)goto done;
    p=16+nt*11+(np+nm)*4;
    for(i=0;i<(int)ns;i++){
        int n;if(p+8>size)goto done;n=b[p+7];if(p+8+n>size)goto done;
        if(U16(b+p+1)==(key&65535)*16+(key>>16)){pi=U16(b+p+3);ti=U16(b+p+5);t=b+16+ti*11;break;}p+=8+n;
    }
    if(!t||ti>=nt||pi>=np)goto done;
    fmt=t[0]&15;w=t[3]?t[3]:256;h=t[4]?t[4]:256;
    info[0]=w;info[1]=h;ok=1;if(!dst)goto done;if(max<(int)(w*h)){ok=0;goto done;}
    tex=Read("textures/texels.bin",&ts);pal=Read("textures/palettes.bin",&ps);if(!tex||!pal){ok=0;goto done;}
    start=ti?U32(b+16+(ti-1)*11+5):0;end=U32(t+5);
    if(start>=end||end>(unsigned)ts){ok=0;goto done;}
    raw=Lz(tex+start,end-start,&rawSize);if(!raw){ok=0;goto done;}
    last=pi?U32(b+16+nt*11+(pi-1)*4):0;
    for(i=0;i<(int)(w*h);i++){
        unsigned v=0,alpha=255,color=0,idx=0;int k=(h-1-i/w)*w+i%w;
        if(fmt==7){if(k*2+2>rawSize){ok=0;goto done;}color=U16(raw+k*2);alpha=color&32768?255:0;}
        else{
            int off=fmt==2?k/4:fmt==3?k/2:k;if(off>=rawSize){ok=0;goto done;}v=raw[off];
            if(fmt==1){idx=v&31;alpha=(v>>5)*255/7;}else if(fmt==6){idx=v&7;alpha=(v>>3)*255/31;}
            else if(fmt==2){idx=(v>>((k&3)*2))&3;alpha=idx?255:0;}
            else if(fmt==3){idx=(v>>((k&1)*4))&15;alpha=idx?255:0;}
            else if(fmt==4){idx=v;alpha=idx?255:0;}else{ok=0;goto done;}
            if(last+idx*2+2>(unsigned)ps){ok=0;goto done;}color=U16(pal+last+idx*2);
        }
        if(info[2]){
            unsigned tint=(unsigned)info[2];
            unsigned r=(color&31)*((tint>>16)&255)/255;
            unsigned g=((color>>5)&31)*((tint>>8)&255)/255;
            unsigned blue=((color>>10)&31)*(tint&255)/255;
            color=r|(g<<5)|(blue<<10);
        }
        dst[i]=alpha<128?0xf81f:Color(color);
    }
done:free(b);free(tex);free(pal);free(raw);return ok;
}
int CL_DsUiImage(unsigned key,int shape,unsigned short *dst,int max,int *info){
    return shape?Shape(key,dst,max,info):Texture(key,dst,max,info);
}
