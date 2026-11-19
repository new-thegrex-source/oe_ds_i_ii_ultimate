#include "../src/renderer/tr_oe_raster.h"
#include <stdio.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>
static unsigned short screen[37*19],snap[29*11];
static unsigned char out[64*19*4],reference[64*19*4];
static void check(const int *rect,int constant) {
 int x,y;unsigned v;
 for(y=0;y<19;y++)for(x=0;x<37;x++)screen[y*37+x]=constant?0x0821:(unsigned short)(x*345+y*137);
 for(y=0;y<11;y++)for(x=0;x<29;x++)snap[y*29+x]=screen[(y+3)*37+x+4];
 if(!constant){screen[5*37+9]=0xffff;screen[6*37+10]=0;}
 memset(out,0xcd,sizeof(out));memset(reference,0xcd,sizeof(reference));
 for(y=0;y<19;y++)for(x=0;x<37;x++) {
  unsigned char *p=reference+(y*64+x)*4;v=screen[y*37+x];
  p[0]=(unsigned char)(((v>>11)&31)*255/31);p[1]=(unsigned char)(((v>>5)&63)*255/63);p[2]=(unsigned char)((v&31)*255/31);p[3]=255;
  if(rect && x>=4 && x<33 && y>=3 && y<14 && snap[(y-3)*29+x-4]==v)p[3]=0;
 }
 R_OE_OverlayRGBA(out,64,screen,37,19,37,rect?snap:NULL,rect);
 assert(!memcmp(out,reference,sizeof(out)));
}
int main(void){int rect[4]={4,3,29,11};check(rect,0);check(rect,1);check(NULL,0);check(NULL,1);puts("Overlay RGB565 conversion and transparency match the original byte for byte: PASS");return 0;}
