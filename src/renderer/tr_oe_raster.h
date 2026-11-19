#ifndef TR_OE_RASTER_H
#define TR_OE_RASTER_H
#include "../cgame_common/oe_public.h"
void R_OE_Raster(const oeRaster_t *cmd, unsigned short *dst, const unsigned short *src);
void R_OE_Span(const oeSpan_t *c,unsigned short *dst,const unsigned char *tex,const unsigned short *pal);
void R_OE_Flat(const oeFlat_t *c,unsigned short *dst,const unsigned short *const *tiles);
void R_OE_Primitive(const oeRaster_t *c,unsigned short *dst);
void R_OE_Palette(int game,const unsigned short *src,unsigned short *dst,int flags,int mode);
void R_OE_Convert(const oeConvert_t *c,const void *src,unsigned short *dst,const unsigned short *pal);
void R_OE_HdSprite(const oeHdSprite_t *c,unsigned short *dst,const unsigned char *rgba,int sw,int sh);
void R_OE_OverlayRGBA(unsigned char *out,int outPitch,const unsigned short *screen,int width,int height,int pitch,const unsigned short *snapshot,const int *rect);
#endif
