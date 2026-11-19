/* Orcs & Elves software bitmap backend. Independent of the id Tech 3 world
 * renderer: operates synchronously on validated RGB565 surfaces. */
#include <string.h>
#include <stdint.h>
#include "tr_oe_raster.h"
#include "tr_oe_blend.inc"
static void imageCommand(const oeRaster_t *c,unsigned short *dst,const unsigned short *src) {
    int dx=c->dx,dy=c->dy,sx=c->sx,sy=c->sy,w=c->w,h=c->h;
    int s=c->dstScale,t=c->srcScale,x,y,custom;
    int sampleStep=t/s,sampleRemainder=t%s;
    if((c->game==1 && c->blend==255) || (c->game==2 && c->blend==12))return;
    custom=c->game==1?((c->blend>=4 && c->blend<=10) || c->blend==14 || c->blend==15):((c->blend>=1 && c->blend<=7) || c->blend==10 || c->blend==11);
    if(dx<0){w+=dx;sx-=dx;dx=0;}if(w>c->dstW-dx)w=c->dstW-dx;
    /* Preserve the original top clipping quirk: sy is not advanced. */
    if(dy<0){h+=dy;dy=0;}if(h>c->dstH-dy)h=c->dstH-dy;
    if(sx<0){dx-=sx;w+=sx;sx=0;}if(sy<0){dy-=sy;h+=sy;sy=0;}
    if(w>c->srcW-sx)w=c->srcW-sx;if(h>c->srcH-sy)h=c->srcH-sy;
    if(w<=0 || h<=0)return;
    for(y=0;y<h*s;y++) {
        unsigned short *d=dst+(dy*s+y)*c->dstPitch+dx*s;
        const unsigned short *p=src+(sy*t+y*t/s)*c->srcPitch+sx*t;
        int sourceX=0,sampleError=0;
        for(x=0;x<w*s;x++) {
            unsigned short v=p[sourceX];
            sourceX+=sampleStep;sampleError+=sampleRemainder;
            if(sampleError>=s){sampleError-=s;sourceX++;}
            if(c->keyed && v==(unsigned short)(custom?0xf81f:c->color))continue;
            d[x]=custom?oeImageBlend(c->game,c->blend,d[x],v,c->keyFrom,c->keyTo):v;
        }
    }
}
void R_OE_Raster(const oeRaster_t *c,unsigned short *dst,const unsigned short *src) {
    int dx=c->dx,dy=c->dy,sx=c->sx,sy=c->sy,w=c->w,h=c->h;
    int x,y,s=c->dstScale,t=c->srcScale;
    if(c->operation>=OE_RASTER_LINE) { R_OE_Primitive(c,dst);return; }
    if(c->operation==OE_RASTER_IMAGE) { imageCommand(c,dst,src);return; }
    if(c->operation==OE_RASTER_FADE || c->operation==OE_RASTER_TINT) {
        for(y=0;y<c->h;y++) for(x=0;x<c->w;x++) {
            unsigned short *p=dst+y*c->dstPitch+x;
            unsigned v=*p,r=v>>11,g=(v>>5)&63,b=v&31;
            if(c->operation==OE_RASTER_FADE) { unsigned a=(unsigned)c->color>>3,z=(unsigned)c->color>>2;if(r>a)r=a;if(g>z)g=z;if(b>a)b=a; }
            else { r+=10;b+=14;if(r>31)r=31;if(b>31)b=31; }
            *p=(unsigned short)((r<<11)|(g<<5)|b);
        }
        return;
    }
    if(c->operation==OE_RASTER_BITMAP) {
        if(sx<0) { dx-=sx;w+=sx;sx=0; }
        if(sy<0) { dy-=sy;h+=sy;sy=0; }
        if(w>c->srcW-sx) w=c->srcW-sx;
        if(h>c->srcH-sy) h=c->srcH-sy;
    }
    if(dx<0) { if(c->operation==OE_RASTER_BITMAP)sx-=dx;w+=dx;dx=0; }
    if(dy<0) { if(c->operation==OE_RASTER_BITMAP)sy-=dy;h+=dy;dy=0; }
    if(w>c->dstW-dx) w=c->dstW-dx;
    if(h>c->dstH-dy) h=c->dstH-dy;
    if(w<=0 || h<=0) return;
    for(y=0;y<h*s;y++) {
        unsigned short *d=dst+(dy*s+y)*c->dstPitch+dx*s;
        if(c->operation==OE_RASTER_FILL) { for(x=0;x<w*s;x++) d[x]=(unsigned short)c->color; }
        else if(s==1 && t==1 && !c->keyed) {
            memmove(d,src+(sy+y)*c->srcPitch+sx,w*sizeof(*d));
        } else {
            const unsigned short *p=src+(sy*t+y*t/s)*c->srcPitch+sx*t;
            int sourceX=0,sampleError=0,sampleStep=t/s,sampleRemainder=t%s;
            for(x=0;x<w*s;x++) {
                unsigned short v=p[sourceX];sourceX+=sampleStep;sampleError+=sampleRemainder;
                if(sampleError>=s){sampleError-=s;sourceX++;}
                if(!c->keyed || v!=(unsigned short)c->color)d[x]=v;
            }
        }
    }
}

/* All colour arithmetic is the original RGB565 integer arithmetic. */
void R_OE_Span(const oeSpan_t *c,unsigned short *dst,const unsigned char *tex,const unsigned short *pal) {
    unsigned long long u=((unsigned long long)(unsigned)c->uHi<<32)|(unsigned)c->uLo;
    int n=c->count;
    while(n-->0) {
        unsigned d=*dst,s=c->mode==8?0:pal[tex[(unsigned)(u>>12)]],v=s,carry;
        switch(c->mode) {
        case 1: v=s+(d&0xf7de);carry=v&0x10820;v=(v&0xf7de)|(carry>>1)|(carry>>2)|(carry>>3);break;
        case 2:v=s&d;break;
        case 3:v=s+((d>>1)&0xfbef)+((d>>2)&0xf9e7);break;
        case 4:v=s+((d>>1)&0xfbef);break;
        case 5:v=s+((d>>2)&0xf9e7);break;
        case 6:v=(((s&31)*(d&31))>>5)|(((s>>11)*(d>>11)*64)&0xf800)|(((((s&0x7ff)>>5)*((d&0x7ff)>>5))>>1)&0x7e0);break;
        case 7:v=s|d;break;
        case 8:{ int g=(int)((d>>11)*2+((d&0x7ff)>>5)+(d&31)*2)/6;v=((g>>1)<<11)|(g<<5)|(g>>1);break; }
        case 9:{ int diff=(int)((d|0x10820)-s),keep=diff|(int)0xfffef7df;v=(keep>>1)&diff&(keep>>2)&(keep>>3)&0xf7de;break; }
        case 10:v=s^d;break;
        }
        *dst=(unsigned short)v;dst+=c->pitch;
        u+=(long long)c->du;if(c->game==2)u=(unsigned)(int)u;
    }
}
static int oeMul(int a,int b) { return (int)((unsigned)a*(unsigned)b); }
static int oeShift(int a,int n) { return (int)((unsigned)a<<n); }
void R_OE_Flat(const oeFlat_t *c,unsigned short *dst,const unsigned short *const *tiles) {
    int y;
    for(y=c->y0;y<c->y1;y++,dst+=c->pitch) {
        int rows=y*2<c->viewH?c->viewH-y*2:y*2-c->viewH;
        int dz=y*2<c->viewH?c->ceilZ-c->viewZ:c->viewZ-c->floorZ;
        int dist=oeMul(oeMul(c->viewW,dz),8)/(rows+1);
        int k=oeShift(dist,19)/oeShift(c->viewW,5);
        int du=oeMul(k>>8,c->sinA>>8),dv=oeMul(k>>8,c->cosA>>8),center=c->x*2-c->viewW+1,x;
        unsigned u=(unsigned)(oeMul(du,center)>>1)+(unsigned)(oeMul(c->cosA,dist)>>3)+(unsigned)oeShift(c->viewX,16);
        unsigned v=(unsigned)(oeMul(dv,center)>>1)+(unsigned)(oeMul(-c->sinA,dist)>>3)+(unsigned)oeShift(c->viewY,16);
        for(x=0;x<c->width;x++) {
            const unsigned short *flat=tiles[c->perTile?((u&0x7ffffff)>>22)+((v>>17)&0x3e0):0];
            dst[x]=flat[((u&0x3fffff)>>16)+((v>>10)&0xfc0)];u+=(unsigned)du;v+=(unsigned)dv;
        }
    }
}
