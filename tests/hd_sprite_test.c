#include "../src/renderer/tr_oe_raster.h"
#include <stdio.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
int main(void){
    unsigned short dst[64];unsigned char rgba[16]={255,0,0,255,255,0,0,255,255,0,0,255,255,0,0,255};
    oeHdSprite_t c={0};int i;c.drawW=c.drawH=c.width=c.height=c.pitch=8;
    memset(dst,0,sizeof(dst));R_OE_HdSprite(&c,dst,rgba,2,2);
    for(i=0;i<64;i++)assert(dst[i]==0xf800);
    c.x=-4;memset(dst,0,sizeof(dst));R_OE_HdSprite(&c,dst,rgba,2,2);
    for(i=0;i<64;i++)assert(dst[i]==(i%8<4?0xf800:0));
    c.x=0;c.drawW=2;c.drawH=1;c.flip=1;rgba[4]=0;rgba[6]=255;
    memset(dst,0,sizeof(dst));R_OE_HdSprite(&c,dst,rgba,2,1);assert(dst[0]==0x1f&&dst[1]==0xf800);
    c.flip=0;rgba[3]=0;rgba[7]=0;dst[0]=0x7e0;
    R_OE_HdSprite(&c,dst,rgba,2,1);assert(dst[0]==0x7e0);
    puts("HD sprite scaling, clipping, mirroring and transparency: PASS");return 0;
}
