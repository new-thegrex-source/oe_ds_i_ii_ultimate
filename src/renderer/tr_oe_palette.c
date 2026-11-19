#include <stdint.h>
#include <string.h>
#include "tr_oe_raster.h"
static void palette1(const uint16_t *input,uint16_t *work,int flags,int mode) {
 const uint16_t *current=input,*src;int i;
	if (flags & 4) { /* grey */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			uint32_t g = (((c & 0x7ff) >> 6) + (c >> 11) + (c & 0x1f)) / 3;
			work[i] = (uint16_t)((g & 0xff) | ((g & 0x7f) << 6) | ((g & 0xff) << 11));
		}
		current = work;
	}
	if (flags & 8) { /* brighten */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			uint32_t red = (c >> 11) + 8;
			uint32_t green = ((c & 0x7ff) >> 5) + 0x10;
			uint32_t blue = (c & 0x1f) + 8;
			if (red > 0x1f) red = 0x1f;
			if (green > 0x3f) green = 0x3f;
			if (blue > 0x1f) blue = 0x1f;
			work[i] = (uint16_t)((red << 11) | (green << 5) | blue);
		}
		current = work;
	}

	src = current;
	switch (mode) {
	case 1:  break;
	case 2:  break;
	case 3:  break;
	case 4: /* 1/4 texture over 3/4 screen */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 2) & 0xf9e7);
		current = work;
		break;
	case 5: /* half and half */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 1) & 0xfbef);
		current = work;
		break;
	case 6: /* 3/4 texture over 1/4 screen */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)(((src[i] >> 1) & 0xfbef) + ((src[i] >> 2) & 0xf9e7));
		current = work;
		break;
	case 7: /* additive */
	case 0xb: /* subtractive */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)(src[i] & 0xf7de);
		current = work;
		break;
	case 8: /* additive, 3/4 strength */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)(((src[i] >> 1) & 0xf3ce) + ((src[i] >> 2) & 0xf1c6));
		current = work;
		break;
	case 9: /* additive, 1/2 strength */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 1) & 0xf3ce);
		current = work;
		break;
	case 10: /* additive, 1/4 strength */
		
		for (i = 0; i < 256; i++)
			work[i] = (uint16_t)((src[i] >> 2) & 0xf1c6);
		current = work;
		break;
	case 0xc:  break;
	case 0xf:  break;
	case 0xff:  break;
	default: break; /* 0 and anything else: normal */
	}

 if(current!=work)memcpy(work,current,512);
}
static void palette2(const uint16_t *input,uint16_t *tmp,int flags,int shade) {
 const uint16_t *current=input;int i;
	if (flags & 4) { /* grayscale */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			uint32_t g = ((c >> 11) + (((c >> 5) & 0x3f) >> 1) + (c & 0x1f)) / 3;
			g &= 0xff;
			tmp[i] = (uint16_t)((g << 11) | (((g << 1) & 0xff) << 5) | g);
		}
		current = tmp;
	}
	if (flags & 8) { /* brighten */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			uint32_t red = (c >> 11) + 8;
			uint32_t green = ((((c >> 5) & 0x3f) + 0x10) & 0xff);
			uint32_t blue = ((c & 0x1f) + 8) & 0xff;
			if (red > 0x1f) red = 0x1f;
			if (green > 0x3f) green = 0x3f;
			if (blue > 0x1f) blue = 0x1f;
			tmp[i] = (uint16_t)((red << 11) | (green << 5) | blue);
		}
		current = tmp;
	}
	if (flags & 0x10) { /* blue tint */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			uint32_t blue = (c & 0x1f) + 8;
			if (blue > 0x1f) blue = 0x1f;
			tmp[i] = (uint16_t)(((c >> 11) << 11) | (((c >> 5) & 0x3f) << 5) | blue);
		}
		current = tmp;
	}
	if (flags & 0x20) { /* green tint */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			uint32_t green = ((c >> 5) & 0x3f) + 0x10;
			if (green > 0x3f) green = 0x3f;
			tmp[i] = (uint16_t)(((c >> 11) << 11) | (green << 5) | (c & 0x1f));
		}
		current = tmp;
	}
	if (flags & 0x40) { /* red tint */
		for (i = 0; i < 256; i++) {
			uint32_t c = current[i];
			int red = (int)(c >> 11) + 8;
			int green = (int)((c >> 5) & 0x3f) - 2;
			int blue = (int)(c & 0x1f) - 1;
			if (red > 0x1f) red = 0x1f;
			if (green < 0) green = 0;
			if (blue < 0) blue = 0;
			tmp[i] = (uint16_t)((red << 11) | (green << 5) | (blue & 0xff));
		}
		current = tmp;
	}

	
	if (shade >= 1 && shade <= 7) {
		const uint16_t *src = current;
		switch (shade) {
		case 1: /* 75% screen + 25% texture */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x1860u) >> 2);
			break;
		case 2: /* 50/50 */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x820u) >> 1);
			break;
		case 3: /* 25% screen + 75% texture */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)(((src[i] & ~0x820u) >> 1) + ((src[i] & ~0x1860u) >> 2));
			break;
		case 4: /* additive */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)(src[i] & 0xf7de);
			break;
		case 5: /* additive, 3/4 strength */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)(((src[i] & ~0x1862u) >> 1) + ((src[i] & ~0x38e4u) >> 2));
			break;
		case 6: /* additive, 1/2 strength */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x1862u) >> 1);
			break;
		case 7: /* additive, 1/4 strength */
			
			for (i = 0; i < 256; i++)
				tmp[i] = (uint16_t)((src[i] & ~0x38e4u) >> 2);
			break;
		}
		current = tmp;
	}

 if(current!=tmp)memcpy(tmp,current,512);
}
void R_OE_Palette(int game,const unsigned short *src,unsigned short *dst,int flags,int mode) {
    if(game==1)palette1(src,dst,flags,mode);else palette2(src,dst,flags,mode);
}

void R_OE_Convert(const oeConvert_t *c,const void *src,unsigned short *dst,const unsigned short *pal) {
    int i,x,y;
    if(c->mode==0) {
        for(y=0;y<c->height;y++) {
            const unsigned char *row=(const unsigned char *)src+(c->height-1-y)*c->srcPitch;
            for(x=0;x<c->width;x++)dst[y*c->dstPitch+x]=pal[c->bpp==8?row[x]:(x&1?row[x/2]&15:row[x/2]>>4)];
        }
    } else for(i=0;i<c->count;i++) {
        if(c->mode==3) {
            unsigned v=dst[i],g=((v>>11)*2+((v>>5)&63)+(v&31)*2)/3;
            dst[i]=(unsigned short)((g<<5)|((g>>1)<<11)|(g>>1));
        } else {
            int packed=c->bpp==4;
            unsigned v=c->mode==4?((const unsigned short *)src)[packed?i/2:i]:((const unsigned char *)src)[packed?i/2:i];
            dst[i]=pal[packed?(i&1?(v>>4)&15:v&15):v&255];
        }
    }
}
