/* HD first-person sprite sampling, kept out of game DLL/QVM. */
#include "tr_oe_raster.h"
void R_OE_HdSprite(const oeHdSprite_t *c,unsigned short *dst,const unsigned char *rgba,int sw,int sh){
    int x,y,left=c->x<0?0:c->x,top=c->y<0?0:c->y;
    int right=c->x+c->drawW,bottom=c->y+c->drawH;
    if(right>c->width)right=c->width;if(bottom>c->height)bottom=c->height;
    for(y=top;y<bottom;y++)for(x=left;x<right;x++){
        int u=(int)(((long long)(2*(x-c->x)+1)*sw*128)/c->drawW)-128;
        int v=(int)(((long long)(2*(y-c->y)+1)*sh*128)/c->drawH)-128;
        int ix,iy,fx,fy,i,j;unsigned sums[4]={0,0,0,0},alpha,old,r,g,b;
        if(c->flip)u=(sw-1)*256-u;
        if(u<0)u=0;if(v<0)v=0;if(u>(sw-1)*256)u=(sw-1)*256;if(v>(sh-1)*256)v=(sh-1)*256;
        ix=u>>8;iy=v>>8;fx=u&255;fy=v&255;
        for(j=0;j<2;j++)for(i=0;i<2;i++){
            int sx=ix+i<sw?ix+i:sw-1,sy=iy+j<sh?iy+j:sh-1;
            const unsigned char *p=rgba+(sy*sw+sx)*4;
            unsigned w=(i?fx:256-fx)*(j?fy:256-fy),a=p[3];
            if(p[0]==255&&p[1]==0&&p[2]==255)a=0;
            sums[0]+=p[0]*a*w;sums[1]+=p[1]*a*w;sums[2]+=p[2]*a*w;sums[3]+=a*w;
        }
        alpha=sums[3]>>16;if(!alpha)continue;
        old=dst[y*c->pitch+x];
        r=((sums[0]>>16)+((old>>11)&31)*255/31*(255-alpha))/255;
        g=((sums[1]>>16)+((old>>5)&63)*255/63*(255-alpha))/255;
        b=((sums[2]>>16)+(old&31)*255/31*(255-alpha))/255;
        dst[y*c->pitch+x]=(unsigned short)(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
    }
}
