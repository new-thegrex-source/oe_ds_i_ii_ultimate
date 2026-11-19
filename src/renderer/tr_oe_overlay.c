/* Exact RGB565 overlay conversion. No game state or visibility decisions. */
#include <string.h>
#include <stdint.h>
#include "tr_oe_raster.h"
void R_OE_OverlayRGBA(unsigned char *out,int outPitch,const unsigned short *screen,int width,int height,int pitch,const unsigned short *snapshot,const int *rect) {
    static uint32_t colors[65536];static unsigned short keyRow[8192];static int initialized;
    int x,y,left=rect?rect[0]:0,right=rect?rect[0]+rect[2]:0;
    if(!initialized) {
        for(x=0;x<65536;x++) {
            unsigned char c[4];c[0]=(unsigned char)(((x>>11)&31)*255/31);
            c[1]=(unsigned char)(((x>>5)&63)*255/63);c[2]=(unsigned char)((x&31)*255/31);c[3]=255;
            memcpy(&colors[x],c,4);
        }
        for(x=0;x<8192;x++)keyRow[x]=0x0821;
        initialized=1;
    }
    if(left<0)left=0;if(right>width)right=width;
    for(y=0;y<height;y++) {
        const unsigned short *src=screen+y*pitch,*snap=NULL;
        uint32_t *dst=(uint32_t *)(out+y*outPitch*4);
        if(snapshot && rect && y>=rect[1] && y<rect[1]+rect[3] && right>left)
            snap=snapshot+(y-rect[1])*rect[2]+left-rect[0];
        if(!snap) {for(x=0;x<width;x++)dst[x]=colors[src[x]];continue;}
        for(x=0;x<left;x++)dst[x]=colors[src[x]];
        if(right-left<=8192 && !memcmp(src+left,keyRow,(right-left)*2) && !memcmp(snap,keyRow,(right-left)*2)) {
            uint32_t c=colors[0x0821];((unsigned char *)&c)[3]=0;
            for(x=left;x<right;x++)dst[x]=c;
        } else {
            for(x=left;x<right;x++) {
                dst[x]=colors[src[x]];
                if(src[x]==snap[x-left])((unsigned char *)&dst[x])[3]=0;
            }
        }
        for(x=right;x<width;x++)dst[x]=colors[src[x]];
    }
}
