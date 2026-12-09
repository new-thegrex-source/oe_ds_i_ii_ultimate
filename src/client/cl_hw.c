/*
===========================================================================
This file is part of the Orcs & Elves client, based on Tremulous.

It is free software; you can redistribute it and/or modify it under the
terms of the GNU General Public License as published by the Free Software
Foundation; either version 2 of the License, or (at your option) any later
version.
===========================================================================
*/
// cl_hw.c -- the games' 3D view drawn with the Quake 3 renderer (oe_renderer 1),
// and Quake 3 maps (map, devmap, oe_playover, oe_idtech3freecam).
//
// The game module keeps running its own software renderer at the game's
// resolution (the game logic depends on some of what it does) and describes
// what it drew in world space (oe_public.h, OE_TRAP_HW_*): textures converted
// from its palettes, and every frame the camera, textured quads and the
// floor/ceiling tiles. Here that becomes polygons for RE_AddPolyToScene with
// shaders made by RE_RegisterShaderText, drawn by RE_RenderScene without a
// world model, at the window's resolution. The game's 2D (HUD, menus, the
// weapon) goes on top: its screen, transparent where the 3D view is still
// exactly what the game's own renderer drew there.

#include "client.h"
#include "../oe/oe_local.h"
#include "../oe/oe_ds_sprite_fit.h"
#include "../qcommon/qfiles.h"
#include "../renderer/tr_oe_raster.h"
#include "../sdl/sdl_gamepad.h"
#include <math.h>

static cvar_t	*oe_renderer;		// 0 the game draws everything, 1 the 3D view on the GPU
static cvar_t	*oe_hwFilter;		// 0 blocky texels (like the phone), 1 smooth
static cvar_t	*doom_hwFilter;		// Doom RPG only: default smooth filtering for its 3D textures
static cvar_t	*oe_playoverScale;	// Quake 3 units per game unit in oe_playover

/*
=======================================================================

TEXTURES

The game's textures are kept in their source form, so that they can be
uploaded again after a vid_restart and with another filter.

=======================================================================
*/

typedef struct {
	oeHwTexture_t	desc;			// desc.id == 0: unused
	byte			*pixels;		// a copy of the source (Z_Malloc)
	byte			*mask;
	oeDsSpriteRect_t	spriteBounds;
	unsigned short	palette[256];
	qboolean relief;
	qboolean pbr;
	qhandle_t pbrShader;
	int				uploaded;		// renderer and texture generations it was uploaded for
	qhandle_t		shaders[4];		// per oeHwBlend_t
	int				shaderGen;
} hwTexture_t;

static hwTexture_t	hwTextures[OE_HW_MAX_TEXTURES];
static int			rendererGen = 1;	// bumped by every renderer start (images and shaders are gone)
static int			textureGen = 1;		// bumped when the textures must be uploaded again (filter)
static int			filterUsed = -1;

static int CL_HwPow2( int n ) {
	int p = 1;
	while ( p < n && p < 4096 ) {
		p <<= 1;
	}
	return p;
}

static void CL_HwFreeTexture( hwTexture_t *t ) {
	if ( t->pixels ) {
		Z_Free( t->pixels );
	}
	if ( t->mask ) {
		Z_Free( t->mask );
	}
	Com_Memset( t, 0, sizeof( *t ) );
}

/* the games' colour effects on an RGB565 colour (Render_setPalette) */
static unsigned CL_HwEffect( unsigned c, int flags ) {
	unsigned r = c >> 11, g = ( c >> 5 ) & 63, b = c & 31;
	if ( flags & OE_HWTEX_GREY ) {
		unsigned y = ( r * 2 + g + b * 2 ) / 6;	// on a 5-bit scale
		r = b = y;
		g = y * 2;
	}
	if ( flags & OE_HWTEX_BRIGHT ) {
		r = r + 8 > 31 ? 31 : r + 8;
		g = g + 16 > 63 ? 63 : g + 16;
		b = b + 8 > 31 ? 31 : b + 8;
	}
	return ( r << 11 ) | ( g << 5 ) | b;
}

static int CL_HwImageFlags( const oeHwTexture_t *d ) {
	int flags = IMGFLAG_MIPMAP;
	int filter = !Q_stricmp( Cvar_VariableString( "fs_game" ), "doomrpg" ) ?
		doom_hwFilter->integer : oe_hwFilter->integer;
	if ( !filter ) {
		flags |= IMGFLAG_NEAREST;
	}
	if ( d->flags & OE_HWTEX_REPEAT ) {
		flags |= IMGFLAG_REPEAT;
	}
	return flags;
}

/* Albedo occupies the left half. The right half packs material properties
 * above the tangent normal and height. Staging uses the process heap. */
static qboolean CL_HwUploadPbr( const oeHwTexture_t *desc, const char *path,
	const byte *rgba, int width, int height ) {
	static const char *suffixes[] = {
		"_roughness.png", "_metallic.png", "_specular.png", "_ao.png", "_norm.png", "_height.png"
	};
	char base[MAX_QPATH], name[MAX_QPATH];
	byte *atlas;
	int index, x, y;
	const int tileHeight = height / 2;
	const char *file = COM_SkipPath( path );

	if ( ((desc->source >> 24) & 255) != OE_HWSRC_WALL ||
	     !Cvar_VariableIntegerValue( "r_dx12RTXActive" ) || tileHeight == 0 ||
	     (Q_stricmp( file, "WALL4.png" ) && Q_stricmp( file, "WALL5.png" )) ) {
		return qfalse;
	}
	COM_StripExtension( path, base, sizeof(base) );
	for ( index = 0; index < 4; ++index ) {
		Com_sprintf( name, sizeof(name), "%s%s", base, suffixes[index] );
		if ( FS_ReadFile( name, NULL ) <= 0 ) return qfalse;
	}
	atlas = malloc( (size_t)width * height * 8 );
	if ( !atlas ) return qfalse;
	for ( y = 0; y < height; ++y )
		Com_Memcpy( atlas + y * width * 8, rgba + y * width * 4, width * 4 );
	for ( index = 0; index < ARRAY_LEN(suffixes); ++index ) {
		const int channel = index < 4 ? index : (index == 4 ? 0 : 3);
		const int components = index == 4 ? 3 : 1;
		const int top = index < 4 ? 0 : tileHeight;
		byte *map = NULL;
		int mapWidth, mapHeight, c;
		Com_sprintf( name, sizeof(name), "%s%s", base, suffixes[index] );
		if ( FS_ReadFile( name, NULL ) > 0 ) map = OE_LoadImageRGBA( name, &mapWidth, &mapHeight );
		if ( !map && index < 4 ) {
			free( atlas );
			return qfalse;
		}
		for ( y = 0; y < tileHeight; ++y ) {
			static const byte flat[] = { 128, 128, 255 };
			byte *row = atlas + ((top + y) * width * 2 + width) * 4;
			const byte *mapRow = map ? map + (y * mapHeight / tileHeight) * mapWidth * 4 : NULL;
			for ( x = 0; x < width; ++x )
				for ( c = 0; c < components; ++c )
					row[x * 4 + channel + c] = mapRow ? mapRow[(x * mapWidth / width) * 4 + c] : flat[c];
		}
		if ( map ) Z_Free( map );
	}
	re.UploadImageEx( va( "*oetex/%d/pbr", desc->id ), atlas, width * 2, height, CL_HwImageFlags( desc ) );
	free( atlas );
	Com_DPrintf( "DX12 RTX: projected material maps for %s (texture %d)\n", file, desc->id );
	return qtrue;
}

/* a mod's picture for the texture (WTEXELS / STEXELS / FTEXELS.txt): uploaded in its place, any
 * size (it covers what the original covers), with the game's colour effects; qfalse without one */
static qboolean CL_HwUploadReplacement( hwTexture_t *t ) {
	const oeHwTexture_t *d = &t->desc;
	const char *path = d->source ? OE_TexelOverride( d->source ) : NULL;
	byte *pic, *rgba;
	int w, h, tw, th, x, y;

	if ( !path || !( pic = OE_LoadImageRGBA( path, &w, &h ) ) ) {
		return qfalse;
	}
	tw = CL_HwPow2( w );
	th = CL_HwPow2( h );
	rgba = malloc( (size_t)tw * th * 4 );
	if ( !rgba ) {
		Z_Free( pic );
		return qfalse;
	}
	for ( y = 0; y < th; y++ ) {
		for ( x = 0; x < tw; x++ ) {
			const byte *s = pic + ( ( y * h / th ) * w + x * w / tw ) * 4;
			byte *o = rgba + ( y * tw + x ) * 4;
			int r = s[0], g = s[1], b = s[2];
			if ( d->flags & OE_HWTEX_GREY ) {
				r = g = b = ( r * 299 + g * 587 + b * 114 ) / 1000;
			}
			if ( d->flags & OE_HWTEX_BRIGHT ) {
				r = r + 64 > 255 ? 255 : r + 64;
				g = g + 64 > 255 ? 255 : g + 64;
				b = b + 64 > 255 ? 255 : b + 64;
			}
			o[0] = (byte)r, o[1] = (byte)g, o[2] = (byte)b, o[3] = s[3];
		}
	}
    Z_Free( pic );
    t->relief = qfalse;
    if (((d->source >> 24) & 255) == OE_HWSRC_SPRITE &&
        Cvar_VariableIntegerValue("r_dx12RTXActive") &&
        Cvar_VariableIntegerValue("r_id4RayLighting")) {
        char heightPath[MAX_QPATH];
        int hw, hh;
        byte *height;
        COM_StripExtension(path, heightPath, sizeof(heightPath));
        Q_strcat(heightPath, sizeof(heightPath), "_height.png");
        if (FS_ReadFile(heightPath, NULL) > 0 && (height = OE_LoadImageRGBA(heightPath, &hw, &hh)) != NULL) {
            /* Diffuse and linear height share a descriptor in the projected sprite pass. */
            byte *atlas = malloc((size_t)tw * th * 8);
            if (atlas) {
                for (y = 0; y < th; ++y) {
                    byte *row = atlas + y * tw * 8;
                    Com_Memcpy(row, rgba + y * tw * 4, tw * 4);
                    for (x = 0; x < tw; ++x)
                        Com_Memcpy(row + (tw + x)*4, height + ((y*hh/th)*hw + x*hw/tw)*4, 4);
                }
                re.UploadImageEx(va("*oetex/%d/relief", d->id), atlas, tw*2, th, CL_HwImageFlags(d));
                free(atlas);
                t->relief = qtrue;
            }
            Z_Free(height);
        }
    }
    t->pbr = CL_HwUploadPbr( d, path, rgba, tw, th );
    re.UploadImageEx( va( "*oetex/%d", d->id ), rgba, tw, th, CL_HwImageFlags( d ) );
	free( rgba );
	t->uploaded = rendererGen * 1024 + textureGen;
	return qtrue;
}

/* converts a texture to RGBA (power-of-two, texels repeated nearest) and uploads it */
static void CL_HwUpload( hwTexture_t *t ) {
	const oeHwTexture_t *d = &t->desc;
	int tw = CL_HwPow2( d->width ), th = CL_HwPow2( d->height );
	byte *rgba;
	int x, y;

	if ( CL_HwUploadReplacement( t ) ) {
		return;
	}
	t->pbr = qfalse;
	rgba = Hunk_AllocateTempMemory( tw * th * 4 );

	for ( y = 0; y < th; y++ ) {
		int sy = y * d->height / th;
		byte *out = rgba + y * tw * 4;
		for ( x = 0; x < tw; x++, out += 4 ) {
			int sx = x * d->width / tw;
			unsigned c;
			int a = 255;
			switch ( d->format ) {
			case OE_HWTEX_COLS8:
				c = t->palette[t->pixels[sx * d->height + sy]];
				break;
			case OE_HWTEX_ROWS8:
				c = t->palette[t->pixels[sy * d->width + sx]];
				a = t->mask[sy * d->width + sx] ? 255 : 0;
				break;
			default:
				c = ( (unsigned short *)t->pixels )[sy * d->width + sx];
				break;
			}
			c = CL_HwEffect( c, d->flags );
			out[0] = (byte)( ( ( c >> 11 ) & 31 ) * 255 / 31 );
			out[1] = (byte)( ( ( c >> 5 ) & 63 ) * 255 / 63 );
			out[2] = (byte)( ( c & 31 ) * 255 / 31 );
			out[3] = (byte)a;
		}
	}

	re.UploadImageEx( va( "*oetex/%d", d->id ), rgba, tw, th, CL_HwImageFlags( d ) );
	Hunk_FreeTempMemory( rgba );
	t->uploaded = rendererGen * 1024 + textureGen;
}

/* the search path changed (fs_usepk3): upload the textures again, a mod's replacements may differ */
void CL_HwTexturesChanged( void ) {
	textureGen++;
    CL_DsTexturesChanged();
}

byte *CL_LoadImageRGBA( const char *name, int *w, int *h ) {
	byte *pic = NULL;
	*w = *h = 0;
	if ( !cls.rendererStarted || !re.LoadImageRGBA ) {
		return NULL;
	}
	re.LoadImageRGBA( name, &pic, w, h );
	return pic;
}

void CL_HwTexture( const oeHwTexture_t *desc, const void *pixels, const byte *mask, const unsigned short *palette ) {
	hwTexture_t *t;
	int n;

	if ( desc->id <= 0 || desc->id >= OE_HW_MAX_TEXTURES || desc->width <= 0 || desc->height <= 0 ||
		desc->width > 1024 || desc->height > 1024 ) {
		return;
	}
	t = &hwTextures[desc->id];
	CL_HwFreeTexture( t );
	t->desc = *desc;
	n = desc->width * desc->height;
	if ( desc->format == OE_HWTEX_RGB565 ) {
		t->pixels = Z_Malloc( n * 2 );
		Com_Memcpy( t->pixels, pixels, n * 2 );
	} else {
		t->pixels = Z_Malloc( n );
		Com_Memcpy( t->pixels, pixels, n );
		if ( palette ) {
			Com_Memcpy( t->palette, palette, sizeof( t->palette ) );
		}
		if ( desc->format == OE_HWTEX_ROWS8 ) {
			t->mask = Z_Malloc( n );
			Com_Memcpy( t->mask, mask, n );
			if ( ((desc->source >> 24) & 255) == OE_HWSRC_SPRITE ) {
				int x, y, left = desc->width, right = 0, top = desc->height, bottom = 0;
				for ( y = 0; y < desc->height; ++y ) {
					for ( x = 0; x < desc->width; ++x ) {
						if ( !mask[y * desc->width + x] ) continue;
						left = MIN(left, x);
						right = MAX(right, x + 1);
						top = MIN(top, y);
						bottom = MAX(bottom, y + 1);
					}
				}
				t->spriteBounds.left = (float)left / desc->width;
				t->spriteBounds.right = (float)right / desc->width;
				t->spriteBounds.top = (float)top / desc->height;
				t->spriteBounds.bottom = (float)bottom / desc->height;
			}
		}
	}
	t->uploaded = 0;	// uploaded when first drawn
	t->shaderGen = 0;
}

static qhandle_t CL_HwShader( int id, int blend, qboolean rayWorld ) {
	static const char *stages[4] = {
		"alphaFunc GE128 rgbGen vertex",
		"blendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA rgbGen vertex alphaGen vertex",
		"blendFunc GL_SRC_ALPHA GL_ONE rgbGen vertex alphaGen vertex",
		"alphaFunc GE128 blendFunc GL_DST_COLOR GL_ZERO rgbGen vertex"
	};
	hwTexture_t *t;

	if ( id <= 0 || id >= OE_HW_MAX_TEXTURES || blend < 0 || blend > 3 ) {
		return 0;
	}
	t = &hwTextures[id];
	if ( !t->desc.id ) {
		return 0;
	}
	if ( t->uploaded != rendererGen * 1024 + textureGen ) {
		CL_HwUpload( t );
	}
	if ( t->shaderGen != rendererGen ) {
		Com_Memset( t->shaders, 0, sizeof( t->shaders ) );
		t->pbrShader = 0;
		t->shaderGen = rendererGen;
	}
	if ( rayWorld && t->pbr && blend == OE_HWB_OPAQUE ) {
		if ( !t->pbrShader ) {
			t->pbrShader = re.RegisterShaderText( va( "*oetex/%d/pbr/%d", id, blend ),
				va( "{ cull none nopicmip { clampMap *oetex/%d/pbr %s } }", id, stages[blend] ) );
		}
		if ( t->pbrShader ) return t->pbrShader;
	}
	if ( !t->shaders[blend] ) {
		// the image name is that of the texture; a shader name per blend mode
		t->shaders[blend] = re.RegisterShaderText( va( "*oetex/%d%s/%d", id, t->relief && blend == OE_HWB_OPAQUE ? "/relief" : "", blend ),
			va( "{ cull none nopicmip { %s *oetex/%d %s } }",
				( t->desc.flags & OE_HWTEX_REPEAT ) ? "map" : "clampMap", id, stages[blend] ) );
	}
	return t->shaders[blend];
}

/*
=======================================================================

SCENE

=======================================================================
*/

typedef struct {
	oeHwScene_t		scene;
	oeHwQuad_t		quads[OE_HW_MAX_QUADS];
	short			tiles[2048];
	unsigned short	*snapshot;			// the game's own 3D view (scene.rect), to find what was drawn over it
	int				snapshotSize;
	qboolean		valid;
} hwFrame_t;

static hwFrame_t	hwPending;			// described since the last presented frame
static hwFrame_t	hwShown;			// goes with the presented frame

// the game's screen with the untouched 3D view transparent (RGBA, texture-sized)
static byte			*hwOverlay;
static int			hwOverlaySize;
static qboolean		hwOverlayValid, hwOverlayDirty;
static int			hwOverlayW, hwOverlayH, hwOverlayTexW, hwOverlayTexH;
static qhandle_t	hwOverlayShader;
static int			hwOverlayShaderGen;

/* Deferred normal weapon sprites. Read/modify/write effects insert a barrier,
 * which replays pending sprites into the legacy surface before that effect. */
#define HW_GPU_SPRITES 32
typedef struct {
    oeHdSprite_t cmd;
    unsigned short *dst;
    const byte *rgba;
    int w,h,tw,th;
    qhandle_t shader;
} hwGpuSprite_t;
static hwGpuSprite_t gpuPending[HW_GPU_SPRITES],gpuShown[HW_GPU_SPRITES];
static int gpuPendingCount,gpuShownCount,gpuQueuedTotal,gpuPresentedTotal,gpuFallbackTotal;
static qboolean gpuSpriteBlocked;
static int gpuSpriteEpoch=1;
static cvar_t *oe_gpuWeapons;
void CL_HwDiscardSprites(void) {
    gpuPendingCount=gpuShownCount=0;gpuSpriteBlocked=qfalse;gpuSpriteEpoch++;
}
void CL_HwSpriteBarrier(void) {
    int i;
    if(!gpuPendingCount){gpuSpriteBlocked=qtrue;return;}
    for(i=0;i<gpuPendingCount;i++) {
        hwGpuSprite_t *p=&gpuPending[i];
        {int start=Sys_Milliseconds();R_OE_HdSprite(&p->cmd,p->dst,p->rgba,p->w,p->h);
        OE_RenderMetric(2,Sys_Milliseconds()-start);gpuFallbackTotal++;}
    }
    gpuPendingCount=0;gpuSpriteBlocked=qtrue;
}
/* Only destination-reading effects that touch a deferred sprite need its
 * CPU pixels. Text elsewhere on the HUD must not force a weapon readback. */
void CL_HwRasterBarrier(const oeRaster_t *c,unsigned short *dst) {
    int i,left=c->dx*c->dstScale,top=c->dy*c->dstScale;
    int right=left+c->w*c->dstScale,bottom=top+c->h*c->dstScale;
    size_t first,last;
    if(left<0)left=0;if(top<0)top=0;
    if(right>c->dstW*c->dstScale)right=c->dstW*c->dstScale;
    if(bottom>c->dstH*c->dstScale)bottom=c->dstH*c->dstScale;
    if(right<=left||bottom<=top)return;
    first=(size_t)dst+((size_t)top*c->dstPitch+left)*2;
    last=(size_t)dst+((size_t)(bottom-1)*c->dstPitch+right)*2;
    for(i=0;i<gpuPendingCount;i++) {
        const hwGpuSprite_t *p=&gpuPending[i];const oeHdSprite_t *q=&p->cmd;
        int l=q->x<0?0:q->x,t=q->y<0?0:q->y,r=q->x+q->drawW,b=q->y+q->drawH;
        size_t a,z,offset;int bx,by;
        if(r>q->width)r=q->width;if(b>q->height)b=q->height;
        if(r<=l||b<=t)continue;
        a=(size_t)p->dst+((size_t)t*q->pitch+l)*2;
        z=(size_t)p->dst+((size_t)(b-1)*q->pitch+r)*2;
        if(first>=z || a>=last)continue;
        if(c->dstPitch!=q->pitch || (size_t)p->dst<(size_t)dst){CL_HwSpriteBarrier();return;}
        offset=((size_t)p->dst-(size_t)dst)/2;bx=(int)(offset%c->dstPitch);by=(int)(offset/c->dstPitch);
        if(bx+r>c->dstPitch || (left<bx+r && right>bx+l && top<by+b && bottom>by+t)) {
            CL_HwSpriteBarrier();return;
        }
    }
}
void CL_HwSpriteSourceBarrier(const unsigned short *source,int pitch,int rows) {
    size_t start=(size_t)source,end=start+(size_t)pitch*rows*2;int i;
    for(i=0;i<gpuPendingCount;i++) {
        const hwGpuSprite_t *p=&gpuPending[i];size_t a=(size_t)p->dst,b=a+(size_t)p->cmd.pitch*p->cmd.height*2;
        if(start<b && a<end){CL_HwSpriteBarrier();break;}
    }
}
qboolean CL_HwGpuSprite(const oeHdSprite_t *cmd,unsigned short *dst,const byte *rgba,int w,int h) {
    typedef struct {int source,gen,stamp,w,h,tw,th;qhandle_t shader;} texture_t;
    static texture_t textures[32];static int stamp;
    texture_t *t;hwGpuSprite_t *p;int i,slot=0,gen=gpuSpriteEpoch;
    const char *game=Cvar_VariableString("fs_game");
    if(!oe_gpuWeapons || !oe_gpuWeapons->integer || !CL_HwAvailable() || gpuSpriteBlocked ||
       (Q_stricmp(game,"oe")&&Q_stricmp(game,"oe2")))return qfalse;
    if(gpuPendingCount==HW_GPU_SPRITES){CL_HwSpriteBarrier();return qfalse;}
    for(i=0;i<32;i++) {
        if(textures[i].source==cmd->source && textures[i].gen==gen){slot=i;break;}
        if(textures[i].stamp<textures[slot].stamp)slot=i;
    }
    t=&textures[slot];
    if(t->source!=cmd->source || t->gen!=gen || !t->shader) {
        byte *pixels;int x,y;
        memset(t,0,sizeof(*t));t->source=cmd->source;t->gen=gen;t->w=w;t->h=h;
        for(t->tw=1;t->tw<w;t->tw<<=1){}for(t->th=1;t->th<h;t->th<<=1){}
        pixels=calloc((size_t)t->tw*t->th,4);if(!pixels)return qfalse;
        for(y=0;y<h;y++)for(x=0;x<w;x++) {
            const byte *in=rgba+(y*w+x)*4;byte *out=pixels+(y*t->tw+x)*4;
            memcpy(out,in,4);
            if(in[0]==255 && in[1]==0 && in[2]==255)out[3]=0;
            /* Bleed edge colours into transparent texels to avoid coloured
             * fringes when the GPU interpolates the straight-alpha image. */
            if(!out[3]) {
                int xx,yy,found=0;
                out[0]=out[1]=out[2]=0;
                for(yy=y-2;yy<=y+2 && !found;yy++)for(xx=x-2;xx<=x+2;xx++) {
                    const byte *n;
                    if(xx<0||xx>=w||yy<0||yy>=h)continue;
                    n=rgba+(yy*w+xx)*4;
                    if(n[3] && !(n[0]==255&&n[1]==0&&n[2]==255)) {
                        memcpy(out,n,3);found=1;break;
                    }
                }
            }
        }
        t->shader=re.UpdateRawImage(va("*oe_gpu_weapon/%d",cmd->source),pixels,t->tw,t->th,qfalse);
        free(pixels);if(!t->shader)return qfalse;
    }
    t->stamp=++stamp;p=&gpuPending[gpuPendingCount++];gpuQueuedTotal++;
    p->cmd=*cmd;p->dst=dst;p->rgba=rgba;p->w=w;p->h=h;p->tw=t->tw;p->th=t->th;p->shader=t->shader;
    return qtrue;
}
void CL_HwPrepareSprites(const unsigned short *screen,int width,int height,int pitch) {
    int i;const oeHwScene_t *s=&hwPending.scene;
    if(gpuPendingCount && (!hwPending.valid || s->rect[0]<0 || s->rect[1]<0 ||
        s->rect[0]+s->rect[2]>width || s->rect[1]+s->rect[3]>height))CL_HwSpriteBarrier();
    for(i=0;i<gpuPendingCount;i++) {
        hwGpuSprite_t *p=&gpuPending[i];
        if(p->cmd.width!=s->rect[2] || p->cmd.height!=s->rect[3] || p->cmd.pitch!=pitch ||
           p->dst!=screen+s->rect[1]*pitch+s->rect[0]){CL_HwSpriteBarrier();break;}
    }
    gpuShownCount=gpuPendingCount;gpuPresentedTotal+=gpuShownCount;
    memcpy(gpuShown,gpuPending,(size_t)gpuShownCount*sizeof(*gpuShown));
    gpuPendingCount=0;gpuSpriteBlocked=qfalse;
}
static void CL_HwGpuStats_f(void) {
    if(Cmd_Argc()>1 && !Q_stricmp(Cmd_Argv(1),"reset")){gpuQueuedTotal=gpuPresentedTotal=gpuFallbackTotal=0;return;}
    Com_Printf("GPU weapon stats: queued %d, presented %d, CPU fallback %d\n",gpuQueuedTotal,gpuPresentedTotal,gpuFallbackTotal);
}
static void CL_HwDrawGpuSprites(float x,float y,float dw,float dh,int width,int height) {
    int i;const oeHwScene_t *s=&hwShown.scene;
    for(i=0;i<gpuShownCount;i++) {
        const hwGpuSprite_t *p=&gpuShown[i];const oeHdSprite_t *c=&p->cmd;
        int l=c->x<0?0:c->x,t=c->y<0?0:c->y;
        int r=c->x+c->drawW,b=c->y+c->drawH;
        float u1,u2,v1,v2;
        if(r>c->width)r=c->width;if(b>c->height)b=c->height;
        if(r<=l||b<=t)continue;
        u1=(float)(l-c->x)/c->drawW;u2=(float)(r-c->x)/c->drawW;
        if(c->flip){u1=1-u1;u2=1-u2;}
        u1*= (float)p->w/p->tw;u2*= (float)p->w/p->tw;
        v1=(float)(t-c->y)/c->drawH*p->h/p->th;v2=(float)(b-c->y)/c->drawH*p->h/p->th;
        re.SetColor(NULL);
        re.DrawStretchPic(x+(s->rect[0]+l)*dw/width,y+(s->rect[1]+t)*dh/height,
            (r-l)*dw/width,(b-t)*dh/height,u1,v1,u2,v2,p->shader);
    }
}

static void CL_HwGameStopped( void );
static float CL_HwViewPitch( void );

qboolean CL_HwAvailable( void ) {
	int w, h;
	CL_WindowSize( &w, &h );
	return oe_renderer && oe_renderer->integer && w > 0 && h > 0;
}

void CL_HwReset( void ) {
	int i;
    CL_HwDiscardSprites();
	for ( i = 0; i < OE_HW_MAX_TEXTURES; i++ ) {
		if ( hwTextures[i].desc.id ) {
			CL_HwFreeTexture( &hwTextures[i] );
		}
	}
	hwPending.valid = qfalse;
	hwShown.valid = qfalse;
	hwOverlayValid = qfalse;
	CL_DsModuleMap( "" );	// (a DS module loads its map again)
	CL_HwGameStopped();
}

static void CL_HwCopyFrame( hwFrame_t *dst, const hwFrame_t *src ) {
	int n = src->scene.rect[2] * src->scene.rect[3];
	dst->scene = src->scene;
	Com_Memcpy( dst->quads, src->quads, src->scene.numQuads * sizeof( oeHwQuad_t ) );
	Com_Memcpy( dst->tiles, src->tiles, sizeof( dst->tiles ) );
	if ( dst->snapshotSize < n ) {
		if ( dst->snapshot ) {
			free( dst->snapshot );
		}
		dst->snapshot = calloc( n, sizeof( unsigned short ) );	// (malloc: at the window's size it outgrows the zone)
		dst->snapshotSize = n;
	}
	Com_Memcpy( dst->snapshot, src->snapshot, n * sizeof( unsigned short ) );
	dst->valid = src->valid;
}

void CL_HwScene( const oeHwScene_t *scene, const oeHwQuad_t *quads, const short *flatTiles,
		const unsigned short *screen ) {
	int n, y;

	if ( !screen || scene->numQuads < 0 || scene->numQuads > OE_HW_MAX_QUADS ||
		scene->numLights < 0 || scene->numLights > OE_HW_MAX_LIGHTS ||
		scene->rect[2] <= 0 || scene->rect[3] <= 0 || scene->rect[2] > 4096 || scene->rect[3] > 4096 ) {
		hwPending.valid = qfalse;
		return;
	}
	hwPending.scene = *scene;
	Com_Memcpy( hwPending.quads, quads, scene->numQuads * sizeof( oeHwQuad_t ) );
	Com_Memcpy( hwPending.tiles, flatTiles, sizeof( hwPending.tiles ) );

	n = scene->rect[2] * scene->rect[3];
	if ( hwPending.snapshotSize < n ) {
		if ( hwPending.snapshot ) {
			free( hwPending.snapshot );
		}
		hwPending.snapshot = calloc( n, sizeof( unsigned short ) );
		hwPending.snapshotSize = n;
	}
	for ( y = 0; y < scene->rect[3]; y++ ) {
		Com_Memcpy( hwPending.snapshot + y * scene->rect[2], screen + y * scene->screenPitch,
			scene->rect[2] * sizeof( unsigned short ) );
	}
	hwPending.valid = qtrue;
}

void CL_HwScreen( const unsigned short *px, int w, int h, int pitch ) {
	int tw, th,profileStart=Sys_Milliseconds();
	const oeHwScene_t *s;

	if ( !CL_HwAvailable() ) {
		return;
	}
	// the 3D view described since the last frame belongs to this one
	if ( hwPending.valid ) {
		CL_HwCopyFrame( &hwShown, &hwPending );
		hwPending.valid = qfalse;
	} else {
		hwShown.valid = qfalse;
	}

	// the game's screen with the untouched 3D view made transparent
	tw = 1;
	while ( tw < w ) tw <<= 1;
	th = 1;
	while ( th < h ) th <<= 1;
	if ( hwOverlaySize < tw * th * 4 ) {
		if ( hwOverlay ) {
			free( hwOverlay );
		}
		hwOverlaySize = tw * th * 4;
		hwOverlay = calloc( hwOverlaySize, 1 );	// (an HD screen's is tens of MB)
	}
	s = &hwShown.scene;
    R_OE_OverlayRGBA(hwOverlay,tw,px,w,h,pitch,hwShown.valid?hwShown.snapshot:NULL,hwShown.valid?s->rect:NULL);
	hwOverlayW = w;
	hwOverlayH = h;
	hwOverlayTexW = tw;
	hwOverlayTexH = th;
	hwOverlayValid = qtrue;
	hwOverlayDirty = qtrue;	// uploaded when drawn
	OE_RenderMetric(1,Sys_Milliseconds()-profileStart);
}

/* game world (16.16, y south) -> Quake 3 world (y north) */
static void CL_HwPoint( const int *p, vec3_t out ) {
	out[0] = p[0] / 65536.0f;
	out[1] = -p[1] / 65536.0f;
	out[2] = p[2] / 65536.0f;
}

static void CL_HwColor( polyVert_t *v, int fade, int alpha ) {
	v->modulate[0] = v->modulate[1] = v->modulate[2] = (byte)fade;
	v->modulate[3] = (byte)alpha;
}

/* The Remastered source uses per-surface lighting and visibility. The OE
 * hardware scene is submitted as textured polygons, so evaluate colored
 * emitter falloff at each polygon vertex and let the renderer interpolate it. */
static void CL_HwRemasteredColor( polyVert_t *v, const int *p, const oeHwScene_t *s, int fade, int alpha ) {
	float x = p[0] / 65536.0f, y = -p[1] / 65536.0f, z = p[2] / 65536.0f;
	float lit[3] = { 0.22f, 0.22f, 0.22f };
	int i, c;
	for ( i = 0; i < s->numLights && i < OE_HW_MAX_LIGHTS; i++ ) {
		const oeHwLight_t *light = &s->lights[i];
		float dx = x - light->x, dy = y + light->y, dz = z - light->z;
		float distance = sqrtf( dx * dx + dy * dy + dz * dz );
		float falloff;
		if ( light->radius <= 0 || distance >= light->radius ) continue;
		falloff = 1.0f - distance / light->radius;
		falloff *= falloff * (light->power / 100.0f) * 0.9f;
		for ( c = 0; c < 3; c++ )
			lit[c] += falloff * (light->color[c] / 255.0f);
	}
	for ( c = 0; c < 3; c++ ) {
		float value = lit[c] * fade;
		v->modulate[c] = (byte)( value > 255.0f ? 255 : value < 0.0f ? 0 : value );
	}
	v->modulate[3] = (byte)alpha;
}

/* view axes for a yaw and pitch in degrees (pitch > 0 looks down, as in Quake 3) */
static void CL_HwViewAxis( float yaw, float pitch, vec3_t axis[3] ) {
	vec3_t angles;
	angles[PITCH] = pitch;
	angles[YAW] = yaw;
	angles[ROLL] = 0;
	AnglesToAxis( angles, axis );
}

/* the refdef of the game's 3D view rectangle in the window (phone screen at sx, sy, scale) */
static void CL_HwViewRect( refdef_t *rd, const oeHwScene_t *s, float sx, float sy, float scale ) {
	rd->x = (int)( sx + ( s->rect[0] + s->shiftX ) * scale );
	rd->y = (int)( sy + ( s->rect[1] + s->shiftY ) * scale );
	rd->width = (int)( s->rect[2] * scale + 0.5f );
	rd->height = (int)( s->rect[3] * scale + 0.5f );
	// the games project with a 90 degree horizontal field and square pixels
	rd->fov_x = 90.0f;
	rd->fov_y = (float)( atan2( s->rect[3], s->rect[2] ) * 360.0 / M_PI );
	rd->time = cls.realtime;
}

/* Doom II RPG and Wolf RPG keep a 480x320 compatibility surface for their
 * menus and HUD. When their geometry is submitted to the id Tech 3 renderer,
 * render the 3D world over the whole client window while the 2D overlay stays
 * in its normal phone-screen rectangle. */
static qboolean CL_HwRpgFullWindow( void ) {
	return OE_RpgHardwareActive();
}

/* the polygons of the shown frame's 3D view into a new scene, seen along axis (Orcs & Elves DS:
 * the cartridge's map and the module's sprites, cl_dsmap.c) */
static float CL_HwViewYaw(float base);
static vec3_t q3GameOffset;
static qboolean q3CustomPlayover;
static qboolean CL_HwAddSpriteModel(const oeHwQuad_t *quad, const hwTexture_t *texture,
                                  const vec3_t viewForward, qboolean customWorld) {
    const char *path;
    qhandle_t model;
    refEntity_t ent;
    vec3_t left, right, top, horizontal;
    float spanS, spanT, height, planarWidth, modelScale;
    qboolean dsFit;

    const int blend = quad->blend & ~OE_HW_BLEND_FLAGS;
    if (blend != OE_HWB_OPAQUE && blend != OE_HWB_ALPHA)
        return qfalse;
    path = OE_SpriteModelOverride(texture->desc.source);
    if (!path || (blend == OE_HWB_ALPHA && !strstr(path, "/ds_")))
        return qfalse;
    dsFit = strstr(path, "/ds_") && strstr(path, "_fit.md3") ? qtrue : qfalse;
    spanS = (quad->st[1][0] - quad->st[0][0]) / 65536.0f;
    spanT = (quad->st[3][1] - quad->st[0][1]) / 65536.0f;
    if (fabsf(spanS) < 0.001f || fabsf(spanT) < 0.001f)
        return qfalse;
    CL_HwPoint(quad->xyz[3], left);
    CL_HwPoint(quad->xyz[2], right);
    CL_HwPoint(quad->xyz[0], top);
    VectorSubtract(right, left, horizontal);
    height = (top[2]-left[2]) / fabsf(spanT);
    planarWidth = VectorLength(horizontal) / fabsf(spanS);
    if (planarWidth < 0.01f || height <= 0)
        return qfalse;

    model = re.RegisterModel(path);
    if (!model) return qfalse;
    Com_Memset(&ent,0,sizeof(ent));
    ent.reType = RT_MODEL;
    ent.hModel = model;
    ent.nonNormalizedAxes = qtrue;
    modelScale = height / 64.0f;
    if (quad->blend & OE_HW_BILLBOARD_ORIGIN) {
        const unsigned origin = (unsigned)quad->alpha;
        ent.origin[0] = (short)(origin & 0xffffu);
        ent.origin[1] = -(short)(origin >> 16);
        ent.axis[0][0] = modelScale;
        ent.axis[1][1] = modelScale;
    } else {
        VectorMA(left, (0.5f - quad->st[3][0] / 65536.0f) / spanS, horizontal, ent.origin);
        VectorScale(horizontal, 1.0f / (64.0f * spanS), ent.axis[0]);
        VectorSet(ent.axis[1], -ent.axis[0][1], ent.axis[0][0], 0);
    }
    ent.origin[2] = left[2] + (quad->st[3][1] / 65536.0f - 1.0f) * height;
    if (dsFit) {
        const oeDsSpriteRect_t *rect = &texture->spriteBounds;
        const oeDsSpriteFacing_t facing = OE_DsSpriteFacing(path);
        const qboolean billboard = (quad->blend & OE_HW_BILLBOARD_ORIGIN) != 0;
        const float uLeft = quad->st[3][0] / 65536.0f;
        const float vBottom = quad->st[3][1] / 65536.0f;
        const float z0 = left[2] + (vBottom - rect->top) * (top[2] - left[2]) / spanT;
        const float z1 = left[2] + (vBottom - rect->bottom) * (top[2] - left[2]) / spanT;
        vec3_t mins, maxs, front;
        re.ModelBounds(model, mins, maxs);
        modelScale = OE_DsSpriteFitScale(mins, maxs, (rect->right - rect->left) * planarWidth,
                                       (rect->bottom - rect->top) * height, facing);
        if (!modelScale) return qfalse;
        if (!billboard)
            VectorMA(left, (0.5f * (rect->left + rect->right) - uLeft) / spanS, horizontal, ent.origin);
        ent.origin[2] = MIN(z0, z1);
        if (billboard && facing != OE_DS_FACE_OUT)
            ent.origin[2] = MAX(ent.origin[2], hwShown.scene.floorZ / 65536.0f + 1.0f / 64.0f);
        if (facing == OE_DS_FACE_CAMERA || (facing == OE_DS_FACE_OUT && billboard)) {
            VectorSet(front, -viewForward[0], -viewForward[1], 0);
        } else if (facing == OE_DS_FACE_OUT) {
            VectorSet(front, horizontal[1], -horizontal[0], 0);
            if (DotProduct(front, viewForward) > 0) VectorInverse(front);
        } else if (!billboard) {
            VectorCopy(ent.axis[0], front);
        } else {
            VectorSet(front, 1, 0, 0);
        }
        if (!VectorNormalize(front)) VectorSet(front, 1, 0, 0);
        VectorScale(front, modelScale, ent.axis[0]);
        VectorSet(ent.axis[1], -ent.axis[0][1], ent.axis[0][0], 0);
        VectorMA(ent.origin, -0.5f * (mins[0] + maxs[0]), ent.axis[0], ent.origin);
        VectorMA(ent.origin, -0.5f * (mins[1] + maxs[1]), ent.axis[1], ent.origin);
        ent.origin[2] -= mins[2] * modelScale;
        if (facing == OE_DS_FACE_OUT && !billboard) {
            VectorMA(ent.origin, 0.5f * (maxs[0] - mins[0]) * modelScale + 0.125f, front, ent.origin);
            ent.origin[2] += 0.5f * ((rect->bottom - rect->top) * height - (maxs[2] - mins[2]) * modelScale);
        }
    }
    if (customWorld) VectorAdd(ent.origin, q3GameOffset, ent.origin);
    ent.axis[2][2] = modelScale;
    Com_Memset(ent.shaderRGBA, 255, sizeof(ent.shaderRGBA));
    re.AddRefEntityToScene(&ent);
    return qtrue;
}

static void CL_HwAddScene( vec3_t axis[3], qboolean spritesOnly ) {
	const oeHwScene_t *s = &hwShown.scene;
	polyVert_t	v[4];
	int			i, k, fade;
	qboolean	remasteredLighting = Cvar_VariableIntegerValue( "r_oe_remasteredlighting" ) ? qtrue : qfalse;
	const qboolean customWorld = spritesOnly && q3CustomPlayover;
    qboolean converted;
    qboolean modelOverrides;
    qboolean spriteModels = Cvar_VariableIntegerValue("oe_replaceSpritesWithModels") &&
        (spritesOnly || !Cvar_VariableIntegerValue("r_dx12RTXActive"));

	re.ClearScene();
	if ( CL_DsModuleMapActive() ) {
		CL_DsAddSceneAt( axis, spritesOnly, customWorld ? q3GameOffset : NULL );
		return;
	}
	fade = s->fade < 0 ? 0 : s->fade > 255 ? 255 : s->fade;
    converted=!spritesOnly && CL_BrewDsActive();
    if(converted)CL_BrewDsAddScene(fade);
    modelOverrides = CL_DsModelOverridesActive();

	for ( i = 0; i < s->numQuads; i++ ) {
		const oeHwQuad_t *q = &hwShown.quads[i];
		if (spritesOnly && !(q->blend & OE_HW_DYNAMIC_GEOMETRY) && (q->tex<=0 || q->tex>=OE_HW_MAX_TEXTURES || ((hwTextures[q->tex].desc.source>>24)&255)!=OE_HWSRC_SPRITE)) continue;
		if (spriteModels && q->tex > 0 && q->tex < OE_HW_MAX_TEXTURES &&
			CL_HwAddSpriteModel(q, &hwTextures[q->tex], axis[0], customWorld))
			continue;
		if ( modelOverrides && !customWorld && q->tex > 0 && q->tex < OE_HW_MAX_TEXTURES &&
			CL_DsModelOverrideQuad( hwTextures[q->tex].desc.source, q, axis, fade ) ) continue;
        if(converted && q->tex>0 && q->tex<OE_HW_MAX_TEXTURES &&
           ((hwTextures[q->tex].desc.source>>24)&255)==OE_HWSRC_WALL && CL_BrewDsStaticQuad(q,hwTextures[q->tex].desc.source))continue;
        int blend = q->blend & ~OE_HW_BLEND_FLAGS;
		qhandle_t sh = CL_HwShader( q->tex, blend, spritesOnly );
		int alpha = blend == OE_HWB_ALPHA || blend == OE_HWB_ADD ? q->alpha : 255;
		if ( !sh ) {
			continue;
		}
		for ( k = 0; k < 4; k++ ) {
			CL_HwPoint( q->xyz[k], v[k].xyz );
			if (customWorld) VectorAdd(v[k].xyz, q3GameOffset, v[k].xyz);
			v[k].st[0] = q->st[k][0] / 65536.0f;
			v[k].st[1] = q->st[k][1] / 65536.0f;
			if ( !spritesOnly && remasteredLighting && blend == OE_HWB_OPAQUE )
				CL_HwRemasteredColor( &v[k], q->xyz[k], s, fade, alpha );
			else
				CL_HwColor( &v[k], blend == OE_HWB_MULTIPLY ? 255 : fade, alpha );
		}
		re.AddPolyToScene( sh, 4, v, 1 );
	}

	if (spritesOnly) return;
	// floor and ceiling tiles
	for ( i = 0; i < 2048; i++ ) {
		int tex = hwShown.tiles[i], tx = ( i & 1023 ) & 31, ty = ( i & 1023 ) >> 5;
		int z = i < 1024 ? s->floorZ : s->ceilZ;
		int p[4][3];
		qhandle_t sh;
		if ( tex <= 0 || !( sh = CL_HwShader( tex, OE_HWB_OPAQUE, qfalse ) ) ) {
			continue;
		}
		p[0][0] = p[3][0] = tx * 64 << 16;
		p[1][0] = p[2][0] = ( tx + 1 ) * 64 << 16;
		p[0][1] = p[1][1] = ty * 64 << 16;
		p[2][1] = p[3][1] = ( ty + 1 ) * 64 << 16;
		for ( k = 0; k < 4; k++ ) {
			p[k][2] = z;
			CL_HwPoint( p[k], v[k].xyz );
			if ( remasteredLighting )
				CL_HwRemasteredColor( &v[k], p[k], s, fade, 255 );
			else
				CL_HwColor( &v[k], fade, 255 );
		}
		v[0].st[0] = v[3].st[0] = 0;
		v[1].st[0] = v[2].st[0] = 1;
		v[0].st[1] = v[1].st[1] = 0;
		v[2].st[1] = v[3].st[1] = 1;
		re.AddPolyToScene( sh, 4, v, 1 );
	}

}

/* the 3D view of the shown frame into the window rectangle of the phone screen (x, y, scale) */
static void CL_HwDrawScene( float sx, float sy, float scale ) {
	const oeHwScene_t *s = &hwShown.scene;
	refdef_t	rd;

	Com_Memset( &rd, 0, sizeof( rd ) );
	CL_HwViewRect( &rd, s, sx, sy, scale );
	if ( CL_HwRpgFullWindow() && cls.glconfig.vidWidth > 0 && cls.glconfig.vidHeight > 0 ) {
		rd.x = 0;
		rd.y = 0;
		rd.width = cls.glconfig.vidWidth;
		rd.height = cls.glconfig.vidHeight;
		rd.fov_x = 90.0f;
		rd.fov_y = (float)( atan2( rd.height, rd.width ) * 360.0 / M_PI );
	}
	rd.vieworg[0] = s->viewX / 65536.0f;
	rd.vieworg[1] = -s->viewY / 65536.0f;
	rd.vieworg[2] = s->viewZ / 65536.0f;
	CL_HwViewAxis( CL_HwViewYaw(s->angle * (360.0f / 1024.0f)), CL_HwViewPitch(), rd.viewaxis );
	{
		static int traceFrames;
		if ( Cvar_VariableIntegerValue( "oe_dsTrace" ) && ( traceFrames++ % 60 ) == 0 ) {
			Com_Printf( "cl_hw: drawing %.0f %.0f %.0f angle %d\n", rd.vieworg[0], -rd.vieworg[1], rd.vieworg[2], s->angle );
		}
	}
	CL_HwAddScene( rd.viewaxis, qfalse );
	rd.rdflags = RDF_NOWORLDMODEL;
	if ( CL_HwRpgFullWindow() ) {
		rd.rdflags |= RDF_OE_RPGSCENE;
	}
	re.RenderScene( &rd );
}

/*
=======================================================================

QUAKE 3 MAPS

map <name> / devmap <name> load maps/<name>.bsp (textures, shaders and all
from the search path, pk3 files included) into the renderer. Then:

oe_playover        the game goes on as before (its steps, HUD, menus,
                   weapon), but its 3D view shows the Quake 3 map: the
                   player's moves and turns since oe_playover started are
                   applied from the map's spawn point (info_player_start,
                   else info_player_intermission, else info_player_*)
oe_idtech3freecam  a spectator's free camera, as in Tremulous before joining a
                   team: no HUD, the mouse looks around, W/A/S/D (or the
                   arrows) fly, space rises, C/Ctrl sinks, Shift is faster,
                   Escape lands. Over the Quake 3 map in oe_playover or after
                   devmap, else over the game's own map: the game then renders
                   its view from the camera, the whole map, without what
                   seeing does in the game (OE_TRAP_HW_FREEVIEW); the game
                   itself waits, it gets no keys.

The same command again goes back to where it started (oemap: to the game's own
view). A map stays loaded until another one is loaded (which restarts the
renderer).

=======================================================================
*/

typedef enum {
	Q3_NONE,
	Q3_PLAYOVER,
	Q3_FREECAM,			// the free camera over the Quake 3 map
	GAME_FREECAM,		// the free camera over the game's own map
	DS_VIEW				// the free camera over an Orcs & Elves DS map (cl_dsmap.c)
} q3Mode_t;

static q3Mode_t	q3Mode;
static char		q3MapName[MAX_QPATH];		// loaded into the renderer
static qboolean	q3AutoPlayover;
static qboolean	q3ManualWorld;
static int		q3AutoFormats = -1;
static const char *CL_MapExtension( const char *path ) {
	const char *dot = strrchr(path,'.');
	const char *slash = strrchr(path,'/');
	return dot && (!slash || dot>slash) ? dot+1 : "";
}
static qboolean CL_HwNativeProc( void ) {
	return q3AutoPlayover && !Q_stricmp(CL_MapExtension(q3MapName),"proc");
}
static qboolean CL_HwMappedGameplay(void) {
	return CL_HwNativeProc() || q3CustomPlayover;
}
static vec3_t	q3SpawnOrigin;
static float	q3SpawnYaw;

// oe_playover: the game's camera when it started, mapped to the spawn point
static qboolean	poAnchored;
static int		poAnchorX, poAnchorY, poAnchorZ, poAnchorAngle;

// oe_idtech3freecam (Quake 3 axes, in the game's map too)
static vec3_t	fcOrigin;
static float	fcYaw, fcPitch;
static int		fcLastTime;
static q3Mode_t	fcReturnMode;		// back to this when it ends
static cvar_t	*oe_freecamSpeed;	// units per second (Shift: twice)
static cvar_t	*oe_freecamSensitivity;	// like Quake 3's sensitivity (degrees per count: 0.022 times it)
static cvar_t	*oe_use_q3bsp_on_oe;
static cvar_t	*oe_use_q3bsp_on_oe2;
static cvar_t	*oe_use_q3bsp_on_oeds;
static cvar_t	*doom_use_q3bsp;
static char		q3PendingGameMap[MAX_QPATH];

static void CL_Q3PlayoverView( refdef_t *rd, float *yawOut );

/* finds the spawn point of the loaded map */
static void CL_Q3FindSpawn( void ) {
	static const char *spawns[] = { "info_player_start", "info_player_intermission", "info_player" };
	char	key[MAX_TOKEN_CHARS], value[MAX_TOKEN_CHARS], classname[MAX_TOKEN_CHARS];
	vec3_t	entOrigin;
	float	entYaw = 0;
	int		best = ARRAY_LEN( spawns ), k;
	qboolean hasOrigin = qfalse;

	VectorClear( q3SpawnOrigin );
	q3SpawnYaw = 0;
	classname[0] = 0;
	while ( re.GetEntityToken( key, sizeof( key ) ) ) {
		if ( !strcmp( key, "{" ) ) {
			classname[0] = 0;
			hasOrigin = qfalse;
			entYaw = 0;
			continue;
		}
		if ( !strcmp( key, "}" ) ) {
			for ( k = 0; k < best && hasOrigin; k++ ) {
				if ( k < 2 ? !Q_stricmp( classname, spawns[k] ) : !Q_stricmpn( classname, spawns[k], 11 ) ) {
					best = k;
					VectorCopy( entOrigin, q3SpawnOrigin );
					q3SpawnYaw = entYaw;
					break;
				}
			}
			continue;
		}
		if ( !re.GetEntityToken( value, sizeof( value ) ) ) {
			break;
		}
		if ( !Q_stricmp( key, "classname" ) ) {
			Q_strncpyz( classname, value, sizeof( classname ) );
		} else if ( !Q_stricmp( key, "origin" ) ) {
			hasOrigin = sscanf( value, "%f %f %f", &entOrigin[0], &entOrigin[1], &entOrigin[2] ) == 3;
		} else if ( !Q_stricmp( key, "angle" ) ) {
			entYaw = atof( value );
		} else if ( !Q_stricmp( key, "angles" ) ) {
			vec3_t a;
			if ( sscanf( value, "%f %f %f", &a[0], &a[1], &a[2] ) == 3 ) {
				entYaw = a[1];
			}
		}
	}
	Com_Printf( "%s: from %.0f %.0f %.0f, facing %.0f (%s)\n", q3MapName, q3SpawnOrigin[0], q3SpawnOrigin[1],
		q3SpawnOrigin[2], q3SpawnYaw, best < 2 ? spawns[best] : best < (int)ARRAY_LEN( spawns ) ? "info_player_*" :
		"no spawn point: the map's origin" );
}

/* loads maps/<name>.bsp into the renderer (restarting it when another map is loaded) */
static qboolean CL_Q3LoadMap( const char *arg, qboolean reload ) {
	char name[MAX_QPATH];

	Q_strncpyz( name, arg, sizeof( name ) );
	if ( !strchr( name, '/' ) ) {
		Com_sprintf( name, sizeof( name ), "maps/%s", arg );
	}
	COM_DefaultExtension( name, sizeof( name ), ".bsp" );
	if ( FS_ReadFile( name, NULL ) < 0 ) {	// anywhere on the search path, like the map loader
		Com_Printf( "%s not found\n", name );
		return qfalse;
	}
	if ( !reload && q3MapName[0] && !Q_stricmp( q3MapName, name ) ) {
		return qtrue;	// already loaded
	}
	if ( !q3MapName[0] || !CL_ReloadRendererWorld( name ) ) {
		if ( q3MapName[0] ) {
			CL_Vid_Restart_f();
		}
		re.LoadWorld( name );
	}
	OE_RegisterSpriteModelOverrides( re.RegisterModel );
	Q_strncpyz( q3MapName, name, sizeof( q3MapName ) );
	CL_Q3FindSpawn();
	return qtrue;
}

static void CL_Q3StartPlayover( void ) {
	q3Mode = Q3_PLAYOVER;
	poAnchored = qfalse;	// at the game's next frame with a 3D view
	Com_Printf( "oe_playover: the game's steps on %s\n", q3MapName );
}

typedef enum { CL_BSP_MISSING, CL_BSP_Q3, CL_BSP_NATIVE, CL_BSP_UNSUPPORTED } clBspFormat_t;

static clBspFormat_t CL_MapBSPFormat( const char *path ) {
	fileHandle_t file = 0;
	byte header[8];
	int length, count = 0;
	length = FS_FOpenFileRead(path,&file,qtrue);
	if ( file ) {
		count = FS_Read(header,sizeof(header),file);
		FS_FCloseFile(file);
	}
	if ( length < 0 ) return CL_BSP_MISSING;
	if ( count != sizeof(header) ) return CL_BSP_UNSUPPORTED;
	if ( !memcmp(header,"IBSP",4) ) {
		if ( !header[5] && !header[6] && !header[7] &&
		     (header[4]==BSP_VERSION || (header[4]==BSP_VERSION_RTCW &&
		       !Cvar_VariableIntegerValue("r_dx12RTXActive"))) )
			return CL_BSP_Q3;
		return CL_BSP_UNSUPPORTED;
	}
	return header[0]==7 || header[0]==10 ? CL_BSP_NATIVE : CL_BSP_UNSUPPORTED;
}

qboolean CL_MapIsQuakeBSP(const char *path) {
	return CL_MapBSPFormat(path)==CL_BSP_Q3;
}

/* The original cgame still owns map state and gameplay. This only switches
 * the 3D view drawn inside its existing viewport to a converted IBSP map. */
void CL_HwSelectGameBSP( const char *name ) {
	if ( !name ) name = "";
	if ( !Q_stricmp(q3PendingGameMap,name) ) return;
	q3ManualWorld = qfalse;
	q3AutoFormats = -1;
	Q_strncpyz( q3PendingGameMap, name, sizeof( q3PendingGameMap ) );
}

static qboolean CL_HwGameBSPEnabled( void ) {
	const char *game = Cvar_VariableString( "fs_game" );
	if ( !Q_stricmp( game, "oe" ) ) return oe_use_q3bsp_on_oe && oe_use_q3bsp_on_oe->integer;
	if ( !Q_stricmp( game, "oe2" ) ) return oe_use_q3bsp_on_oe2 && oe_use_q3bsp_on_oe2->integer;
	if ( !Q_stricmp( game, "oeds" ) ) return oe_use_q3bsp_on_oeds && oe_use_q3bsp_on_oeds->integer;
	if ( !Q_stricmp( game, "doomrpg" ) ) return doom_use_q3bsp && doom_use_q3bsp->integer;
	return qfalse;
}

static void CL_HwApplyGameBSP( void ) {
	char proc[MAX_QPATH], bsp[MAX_QPATH];
	const char *game = Cvar_VariableString("fs_game");
	const qboolean procEnabled = (!Q_stricmp(game,"oe") || !Q_stricmp(game,"oe2") || !Q_stricmp(game,"oeds")) &&
		Cvar_VariableIntegerValue("r_dx12RTXActive") && Cvar_VariableIntegerValue("r_id4RayLighting");
	const qboolean bspEnabled = CL_HwGameBSPEnabled();
	const qboolean rtx = Cvar_VariableIntegerValue("r_dx12RTXActive") != 0;
	const int formats = procEnabled | (bspEnabled ? 2 : 0) | (rtx ? 4 : 0);
	qboolean loaded = qfalse;
	qboolean custom = qfalse;
	char world[MAX_QPATH];
	vec3_t offset;
	if ( q3ManualWorld || q3Mode==Q3_FREECAM || formats==q3AutoFormats ) return;
	if (OE_CustomMapWorld(q3PendingGameMap,world,offset)) {
		if (rtx || Q_stricmp(CL_MapExtension(world),"proc")) {
			loaded = CL_Q3LoadMap(world,qtrue);
			custom = loaded;
			VectorCopy(offset,q3GameOffset);
		}
	} else if ( q3PendingGameMap[0] ) {
		Com_sprintf(proc,sizeof(proc),"maps/%s.proc",q3PendingGameMap);
		Com_sprintf(bsp,sizeof(bsp),"maps/%s.bsp",q3PendingGameMap);
		if ( procEnabled && FS_ReadFile(proc,NULL)>0 )
			loaded = CL_Q3LoadMap(proc,qtrue);
		if ( !loaded && bspEnabled && CL_MapBSPFormat(bsp)==CL_BSP_Q3 )
			loaded = CL_Q3LoadMap(bsp,qtrue);
		if ( !loaded && bspEnabled )
			Com_Printf("Converted game BSP unavailable; keeping the original Orcs & Elves view.\n");
	}
	if ( loaded ) CL_Q3StartPlayover();
	else if ( q3AutoPlayover && q3Mode==Q3_PLAYOVER ) q3Mode = Q3_NONE;
	q3AutoPlayover = loaded;
	q3CustomPlayover = custom;
	q3AutoFormats = formats;
}

static void CL_FreecamBegin( q3Mode_t mode, const char *over ) {
	fcPitch = 0;
	fcLastTime = cls.realtime;
	fcReturnMode = q3Mode == Q3_PLAYOVER ? Q3_PLAYOVER : Q3_NONE;
	q3Mode = mode;
	Key_ClearStates();	// the game's keys held until now are let go
	Com_Printf( "oe_idtech3freecam: flying over %s (mouse looks, W/A/S/D fly, space up, C down, Shift faster, "
		"Escape %s)\n", over, mode == DS_VIEW ? "opens the console" : "lands" );
}

static void CL_Q3StartFreecam( void ) {
	if ( q3Mode == Q3_PLAYOVER && poAnchored && hwShown.valid ) {
		// go on from where the game's camera is on the map
		refdef_t rd;
		CL_Q3PlayoverView( &rd, &fcYaw );
		VectorCopy( rd.vieworg, fcOrigin );
	} else {
		VectorCopy( q3SpawnOrigin, fcOrigin );
		fcOrigin[2] += 26;	// eye height
		fcYaw = q3SpawnYaw;
	}
	CL_FreecamBegin( Q3_FREECAM, q3MapName );
}

/* over the game's own map, from the eye of its shown frame */
static void CL_GameStartFreecam( void ) {
	const oeHwScene_t *s = &hwShown.scene;

	fcOrigin[0] = s->viewX / 65536.0f;
	fcOrigin[1] = -s->viewY / 65536.0f;
	fcOrigin[2] = s->viewZ / 65536.0f;
	fcYaw = s->angle * ( 360.0f / 1024.0f );
	CL_FreecamBegin( GAME_FREECAM, "the game's map" );
}

/* Orcs & Elves DS: its map loaded by cl_dsmap.c, the camera from the map's spawn tile */
void CL_HwDsView( const vec3_t origin, float yaw, const char *map ) {
	VectorCopy( origin, fcOrigin );
	fcYaw = yaw;
	CL_FreecamBegin( DS_VIEW, map );
	fcReturnMode = DS_VIEW;	// there is nothing else to go back to
	Con_Close();			// (open at startup until there is something to show)
}

qboolean CL_HwDsViewActive( void ) {
	return q3Mode == DS_VIEW;
}

static void CL_FreecamEnd( void ) {
	if ( q3Mode == DS_VIEW ) {
		Com_Printf( "Orcs & Elves DS: the map's free camera stays (oe_dsmap <map> loads another one)\n" );
		return;
	}
	q3Mode = fcReturnMode;
	if ( q3Mode==Q3_NONE ) {
		q3ManualWorld=qfalse;
		q3AutoFormats=-1;
	}
	if ( q3Mode == Q3_PLAYOVER ) {
		Com_Printf( "oe_idtech3freecam off: back to oe_playover\n" );
	} else {
		Com_Printf( "oe_idtech3freecam off: the game's own view\n" );
	}
}

/* OE_TRAP_HW_FREEVIEW: the camera for the game's renderer, in its world units and angles */
qboolean CL_HwFreeView( int *view ) {
	if ( q3Mode != GAME_FREECAM ) {
		return qfalse;
	}
	view[0] = (int)floor( fcOrigin[0] );
	view[1] = (int)floor( -fcOrigin[1] );
	view[2] = (int)floor( fcOrigin[2] );
	view[3] = (int)floor( fcYaw * ( 1024.0f / 360.0f ) + 0.5f ) & 1023;
	return qtrue;
}

static void CL_OpenMap( qboolean dev ) {
	const char *game = Cvar_VariableString("fs_game");
	const char *arg = Cmd_Argv(1);
	const qboolean rtx = Cvar_VariableIntegerValue("r_dx12RTXActive") != 0;
	const qboolean oeGame = !Com_IsNetworkMod() &&
		(!Q_stricmp(game,"oe") || !Q_stricmp(game,"oe2") || !Q_stricmp(game,"oeds"));
	char stem[MAX_QPATH], path[MAX_QPATH], bsp[MAX_QPATH], proc[MAX_QPATH], source[MAX_QPATH];
	const char *ext = CL_MapExtension(arg);
	clBspFormat_t format;
	qboolean loaded = qfalse, renderOnly = qfalse;
	if ( !arg[0] ) {
		Com_Printf("usage: %s <name>   (native OE map, Quake 3 .bsp, or DX12 RTX .map/.proc)\n",Cmd_Argv(0));
		return;
	}
	/* Keep the historical BSP route in other games and for r_testbsp. */
	if ( !oeGame || !Q_stricmp(Cmd_Argv(0),"r_testbsp") ) {
		loaded = CL_Q3LoadMap(arg,qfalse);
	} else {
		if ( strlen(arg)>=sizeof(path)-9 ) {
			Com_Printf("Map path is too long: %s\n",arg);
			return;
		}
		if ( strchr(arg,'/') ) Q_strncpyz(path,arg,sizeof(path));
		else Com_sprintf(path,sizeof(path),"maps/%s",arg);
		COM_StripExtension(path,stem,sizeof(stem));
		Com_sprintf(bsp,sizeof(bsp),"%s.bsp",stem);
		Com_sprintf(proc,sizeof(proc),"%s.proc",stem);
		Com_sprintf(source,sizeof(source),"%s.map",stem);
		format = CL_MapBSPFormat(bsp);
		if ( (!ext[0] || (!Q_stricmp(ext,"bsp") && format!=CL_BSP_Q3)) &&
		     OE_LoadNamedMap(COM_SkipPath(stem),format==CL_BSP_NATIVE ? bsp : NULL,dev) )
			return;
		if ( rtx && (!ext[0] || !Q_stricmp(ext,"proc") || !Q_stricmp(ext,"map")) &&
		     FS_ReadFile(proc,NULL)>0 ) {
			loaded = CL_Q3LoadMap(proc,qtrue);
			renderOnly = qtrue;
		} else if ( (!ext[0] || !Q_stricmp(ext,"bsp") || !Q_stricmp(ext,"map")) && format==CL_BSP_Q3 ) {
			loaded = CL_Q3LoadMap(bsp,qfalse);
		} else {
			if ( FS_ReadFile(source,NULL)>0 || FS_ReadFile(proc,NULL)>0 )
				Com_Printf("%s: build %s for the active renderer.\n",stem,
					rtx ? "the matching .proc (with its .map)" : "a Quake 3 or native OE .bsp");
			else
				Com_Printf("%s: no compatible map found.\n",stem);
			return;
		}
	}
	if ( !loaded ) return;
	q3AutoPlayover = qfalse;
	q3CustomPlayover = qfalse;
	q3ManualWorld = qtrue;
	const qboolean gameplay = OE_GameRunning() && CL_HwAvailable() &&
		(!oeGame || (hwShown.valid && q3PendingGameMap[0] &&
		  Q_stricmp(q3PendingGameMap,"oe1_6009") && Q_stricmp(q3PendingGameMap,"oe2_1999") &&
		  Q_stricmp(q3PendingGameMap,"oeds_map_menu")));
	if ( dev || renderOnly || !gameplay ) {
		q3Mode = Q3_NONE;
		CL_Q3StartFreecam();
	} else {
		CL_Q3StartPlayover();
	}
}

static void CL_Map_f( void ) { CL_OpenMap(qfalse); }
static void CL_Devmap_f( void ) { CL_OpenMap(qtrue); }

static void CL_Playover_f( void ) {
	if ( q3Mode == Q3_PLAYOVER ) {
		q3Mode = Q3_NONE;
		q3ManualWorld = qfalse;
		q3AutoFormats = -1;
		Com_Printf( "oe_playover off: the game's own view\n" );
		return;
	}
	if ( !q3MapName[0] ) {
		Com_Printf( "oe_playover: load a Quake 3 map first (map <name>)\n" );
		return;
	}
	if ( !OE_GameRunning() || !CL_HwAvailable() ) {
		Com_Printf( "oe_playover: needs a running game with oe_renderer 1\n" );
		return;
	}
	CL_Q3StartPlayover();
}

static void CL_Freecam_f( void ) {
	if ( q3Mode == Q3_FREECAM || q3Mode == GAME_FREECAM || q3Mode == DS_VIEW ) {
		CL_FreecamEnd();
	} else if ( q3Mode == Q3_PLAYOVER ) {
		CL_Q3StartFreecam();
	} else if ( OE_GameRunning() && CL_HwAvailable() && hwShown.valid ) {
		CL_GameStartFreecam();
	} else if ( q3MapName[0] ) {
		CL_Q3StartFreecam();
	} else {
		Com_Printf( "oe_idtech3freecam: needs the game's 3D view on screen (with oe_renderer 1) "
			"or a Quake 3 map (map/devmap <name>)\n" );
	}
}

/* back to the game's own view (oemap, devoemap) */
void CL_HwLeaveQ3( void ) {
	q3Mode = Q3_NONE;
	q3ManualWorld = qfalse;
	q3AutoPlayover = qfalse;
	q3CustomPlayover = qfalse;
	q3AutoFormats = -1;
}

/* a game started or stopped: no free camera over its map any more */
static void CL_HwGameStopped( void ) {
	if ( q3Mode == GAME_FREECAM ) {
		q3Mode = Q3_NONE;
	}
}

/* the game's camera of the shown frame, moved onto the map */
static void CL_Q3PlayoverView( refdef_t *rd, float *yawOut ) {
	const oeHwScene_t *s = &hwShown.scene;
	if (CL_HwMappedGameplay()) {
        rd->vieworg[0]=s->viewX/65536.0f;
        rd->vieworg[1]=-s->viewY/65536.0f;
        rd->vieworg[2]=s->viewZ/65536.0f;
        if (q3CustomPlayover) VectorAdd(rd->vieworg,q3GameOffset,rd->vieworg);
        *yawOut=CL_HwViewYaw(s->angle*(360.0f/1024.0f));
        CL_HwViewAxis(*yawOut,CL_HwViewPitch(),rd->viewaxis);
        return;
    }
    float scale = oe_playoverScale->value > 0 ? oe_playoverScale->value : 1.0f;
	float dx = ( s->viewX - poAnchorX ) / 65536.0f, dy = -( s->viewY - poAnchorY ) / 65536.0f;	// Quake 3 axes
	float rot = DEG2RAD( q3SpawnYaw - poAnchorAngle * ( 360.0f / 1024.0f ) );
	float yaw = q3SpawnYaw + ( s->angle - poAnchorAngle ) * ( 360.0f / 1024.0f );

	rd->vieworg[0] = q3SpawnOrigin[0] + scale * ( dx * cos( rot ) - dy * sin( rot ) );
	rd->vieworg[1] = q3SpawnOrigin[1] + scale * ( dx * sin( rot ) + dy * cos( rot ) );
	rd->vieworg[2] = q3SpawnOrigin[2] + 26 + scale * ( s->viewZ - poAnchorZ ) / 65536.0f;
	CL_HwViewAxis( yaw, 0, rd->viewaxis );
	*yawOut = yaw;
}

/* Use the last game scene in freecam as well. Flying past a tile does
 * not execute its scripts; the BREW player owns the active ceiling. */
static void CL_OE2ApplyCeiling( refdef_t *rd ) {
	const qboolean oe2 = !Q_stricmpn(q3MapName,"maps/oe2_",9) ||
		(q3CustomPlayover && !Q_stricmp(Cvar_VariableString("fs_game"),"oe2"));
	if ( hwShown.valid && oe2 && !Q_stricmp(CL_MapExtension(q3MapName),"proc") &&
	     hwShown.scene.ceilZ > 0 &&
	     hwShown.scene.ceilZ <= (64 << 16) )
		rd->rdflags |= RDF_OE2_LOW_CEILING;
}

static float lanternRaise;
static int lanternUpdateTime;

static qboolean CL_OE2Playover(void) {
    return !Q_stricmpn(q3MapName, "maps/oe2_", 9) ||
        (q3AutoPlayover && !Q_stricmp(Cvar_VariableString("fs_game"), "oe2"));
}

static void CL_UpdateLantern(void) {
    int now = Sys_Milliseconds();
    qboolean active = Cvar_VariableIntegerValue("r_dx12RTXActive") &&
        q3Mode == Q3_PLAYOVER && CL_OE2Playover() &&
        strstr(q3MapName, ".proc") && Cvar_VariableIntegerValue("r_oeDarkMode");
    if (!active) {
        lanternRaise = 0;
    } else if (lanternUpdateTime) {
        float step = Com_Clamp(0, 1, (now-lanternUpdateTime) / 220.0f);
        if (!Cvar_VariableIntegerValue("oe_lantern"))
            step = -step;
        lanternRaise = Com_Clamp(0, 1, lanternRaise + step);
    }
    lanternUpdateTime = now;
}

static void CL_ProcLiveLights(refdef_t *rd) {
    const oeHwScene_t *s = &hwShown.scene;
    int i;
    const qboolean stockOe2 = !Q_stricmpn(q3MapName, "maps/oe2_", 9);
    const qboolean oe2 = CL_OE2Playover();
    const qboolean ds = !Q_stricmpn(q3MapName, "maps/oeds_", 10);
    const qboolean authoredDlc = !Q_stricmp(q3MapName, "maps/dlc01_entrance.proc") ||
        !Q_stricmp(q3MapName, "maps/dlc01_dragon_lair.proc");
    if (!Cvar_VariableIntegerValue("r_dx12RTXActive") || !hwShown.valid ||
        (!oe2 && !ds) || !strstr(q3MapName,".proc")) return;
    if (oe2 && q3Mode == Q3_PLAYOVER && lanternRaise > 0) {
        vec3_t origin;
        VectorMA(rd->vieworg, 6, rd->viewaxis[0], origin);
        re.AddLightToScene(origin, 230, lanternRaise*1.8f, lanternRaise*1.12f, lanternRaise*0.54f);
    }
    if (authoredDlc) {
        rd->rdflags |= RDF_OE_CUSTOM_WORLD | RDF_OE_AUTHORED_LIGHTS;
    } else if (oe2 && !stockOe2 && !s->numLights) {
        rd->rdflags |= RDF_OE_CUSTOM_WORLD;
        return; // Authored .map lights also light levels without live light sprites.
    }
    if (Cvar_VariableIntegerValue("developer")) {
        static int lastCount = -1;
        static char lastMap[MAX_QPATH];
        if (lastCount != s->numLights || Q_stricmp(lastMap, q3MapName)) {
            Com_DPrintf("%s: %d active RTX lights on %s\n", oe2 ? "OE2" : "OE DS", s->numLights, q3MapName);
            Q_strncpyz(lastMap, q3MapName, sizeof(lastMap));
            lastCount = s->numLights;
        }
    }
    if (!authoredDlc)
        rd->rdflags |= oe2 ? RDF_OE2_LIVE_LIGHTS : RDF_OEDS_RTX_LIGHTS;
    for (i = 0; i < s->numLights; ++i) {
        const oeHwLight_t *l = &s->lights[i];
        vec3_t pos = {(float)l->x, (float)-l->y, (float)l->z};
        float gain = l->power * (0.009f / 255.0f);
        re.AddLightToScene(pos, l->radius, gain*l->color[0], gain*l->color[1], gain*l->color[2]);
    }
}

static void CL_Q3DrawPlayover( float sx, float sy, float scale ) {
	refdef_t rd;
	float yaw;

	if ( !poAnchored ) {
		poAnchorX = hwShown.scene.viewX;
		poAnchorY = hwShown.scene.viewY;
		poAnchorZ = hwShown.scene.viewZ;
		poAnchorAngle = hwShown.scene.angle;
		poAnchored = qtrue;
	}
	re.ClearScene();
	Com_Memset( &rd, 0, sizeof( rd ) );
	CL_HwViewRect( &rd, &hwShown.scene, sx, sy, scale );
	CL_Q3PlayoverView( &rd, &yaw );
	CL_OE2ApplyCeiling( &rd );
	if (CL_HwMappedGameplay()) CL_HwAddScene(rd.viewaxis, qtrue);
	if (q3CustomPlayover) rd.rdflags |= RDF_OE_CUSTOM_WORLD;
    CL_ProcLiveLights(&rd);
	re.RenderScene( &rd );
}

qboolean CL_HwWorldViewActive( void ) {
	return ( q3Mode == Q3_FREECAM && q3MapName[0] ) || q3Mode == GAME_FREECAM || q3Mode == DS_VIEW;
}

#define FC_KEY( a, b ) ( ( keys[a].down || keys[b].down ) ? 1.0f : 0.0f )

/*
=======================================================================

FREE MOVEMENT (oe_moveMode, see oeFreeMove_t)

While the game explores in a free mode it asks for the input every tick
(OE_TRAP_FREE_MOVE): W/S or up/down move, A/D step sideways, left/right
turn, the mouse looks around (up and down only in the GPU view: the game's
view is level) and the left button acts (the phone's select). The game's
own movement keys do nothing there; in its menus they work as before.

=======================================================================
*/

static cvar_t	*oe_moveMode;		// OE_MOVE_*
static cvar_t	*oe_moveSpeed;		// world units per second (64 a tile)
static cvar_t	*oe_turnTime;		// ms per turn in OE_MOVE_TIMER
static int		fpLastAsk;			// cls.realtime of the game's last OE_TRAP_FREE_MOVE
static float	fpYaw;				// turned since then, degrees
static float	fpPitch;			// looking up/down, degrees (the GPU view only)

/* the game is exploring in a free mode (it asked for the input lately) */
qboolean CL_FreePlayActive( void ) {
	return oe_moveMode->integer > 0 && OE_GameRunning() && q3Mode != GAME_FREECAM && q3Mode != Q3_FREECAM &&
		cls.realtime - fpLastAsk < 250;
}

int CL_FreeMove( oeFreeMove_t *move ) {
	static int lastTime;
	float pad[4];
	float dt = ( cls.realtime - lastTime ) * 0.001f;
	int mode = oe_moveMode->integer;

	lastTime = cls.realtime;
	Com_Memset( move, 0, sizeof( *move ) );
	if ( mode < OE_MOVE_TURNS || mode > OE_MOVE_TIMER ) {
		mode = OE_MOVE_TURNS;
	}
	move->mode = mode;
	if ( mode == OE_MOVE_TURNS ) {
		return mode;
	}
	if ( !CL_FreePlayActive() ) {
		fpYaw = 0;	// the mouse moved for something else
	}
	fpLastAsk = cls.realtime;
	move->speed = oe_moveSpeed->integer > 0 ? oe_moveSpeed->integer : 192;
	move->turnMs = oe_turnTime->integer >= 100 ? oe_turnTime->integer : 100;
	if ( q3Mode == GAME_FREECAM || q3Mode == Q3_FREECAM ) {
		return mode;	// the keys and the mouse fly the free camera
	}
	if ( dt < 0 || dt > 0.1f ) {
		dt = dt < 0 ? 0 : 0.1f;
	}
	if ( !( Key_GetCatcher() & KEYCATCH_CONSOLE ) ) {
		IN_GamepadGetAxes(pad);
		move->forward = (int)( 256 * ( FC_KEY( 'w', K_UPARROW ) - FC_KEY( 's', K_DOWNARROW ) ) );
		move->side = (int)( 256 * ( FC_KEY( 'd', 'd' ) - FC_KEY( 'a', 'a' ) ) );
		fpYaw += 150.0f * dt * ( FC_KEY( K_LEFTARROW, K_LEFTARROW ) - FC_KEY( K_RIGHTARROW, K_RIGHTARROW ) );
		move->forward += (int)(pad[1]*256);
		move->side += (int)(pad[0]*256);
		if(move->forward>256)move->forward=256;if(move->forward < -256)move->forward=-256;
		if(move->side>256)move->side=256;if(move->side < -256)move->side=-256;
		fpYaw -= pad[2]*150.0f*dt;
		fpPitch += pad[3]*90.0f*dt;
		if(fpPitch>60)fpPitch=60;if(fpPitch < -60)fpPitch=-60;
	}
	move->yaw = (int)( fpYaw * ( 1024.0f * 64.0f / 360.0f ) );
	fpYaw -= move->yaw * ( 360.0f / ( 1024.0f * 64.0f ) );	// keep the remainder
	move->pitch = (int)( fpPitch * ( 1024.0f / 360.0f ) );
	return mode;
}

/* the left button acts while exploring freely: qtrue if taken */
qboolean CL_FreePlayKey( int key, qboolean down ) {
	if ( down && CL_FreePlayActive() &&
		( key == 'w' || key == 'a' || key == 's' || key == 'd' ||
		  key == K_UPARROW || key == K_DOWNARROW || key == K_LEFTARROW || key == K_RIGHTARROW ) ) {
		const char *game = Cvar_VariableString( "fs_game" );
		if ( !Q_stricmp( game, "doomrpg" ) || !Q_stricmp( game, "d2rpg" ) ||
			!Q_stricmp( game, "wolf" ) )
			return qtrue;
	}
	if ( key != K_MOUSE1 || ( down && !CL_FreePlayActive() ) ) {
		return qfalse;
	}
	OE_PhoneKey( 0xE035, down );	// AVK_SELECT: use / attack
	return qtrue;
}

/* the free camera, or free movement, takes the mouse (relative, the cursor hidden) unless the console is down */
qboolean CL_HwWantsMouse( void ) {
	return ( CL_HwWorldViewActive() || CL_FreePlayActive() ) && !( Key_GetCatcher() & KEYCATCH_CONSOLE );
}

/* mouse movement (counts): looks around, like Quake 3's m_yaw / m_pitch 0.022 */
void CL_HwFreecamMouse( int dx, int dy ) {
	float k = 0.022f * oe_freecamSensitivity->value;

	if ( !CL_HwWantsMouse() ) {
		return;
	}
	if ( !CL_HwWorldViewActive() ) {
		// free movement: the game turns, the GPU view also looks up and down
		fpYaw -= dx * k;
		fpPitch += dy * k;
		fpPitch = fpPitch > 60 ? 60 : fpPitch < -60 ? -60 : fpPitch;
		return;
	}
	fcYaw -= dx * k;
	fcPitch += dy * k;
	fcPitch = fcPitch > 89 ? 89 : fcPitch < -89 ? -89 : fcPitch;
	fcYaw = AngleNormalize360( fcYaw );
}

/* Present pending mouse input between simulation ticks (OE2 ticks at 25 Hz). */
static float CL_HwViewYaw(float base) {
    return base + (CL_FreePlayActive() ? fpYaw : 0);
}
/* the pitch of the game's view on the GPU */
static float CL_HwViewPitch( void ) {
	return CL_FreePlayActive() ? fpPitch : 0;
}

/* oe_idtech3freecam: the map over the whole window */
void CL_HwDrawWorldView( void ) {
	refdef_t	rd;
	vec3_t		dir;
	float		dt = ( cls.realtime - fcLastTime ) * 0.001f;
	float		move = 0, side = 0, up = 0, speed;

	if ( dt < 0 ) {
		dt = 0;
	} else if ( dt > 0.1f ) {
		dt = 0.1f;
	}
	fcLastTime = cls.realtime;
	if ( !( Key_GetCatcher() & KEYCATCH_CONSOLE ) ) {
		move = FC_KEY( 'w', K_UPARROW ) - FC_KEY( 's', K_DOWNARROW );
		side = FC_KEY( 'd', K_RIGHTARROW ) - FC_KEY( 'a', K_LEFTARROW );
		up = FC_KEY( K_SPACE, K_SPACE ) - FC_KEY( 'c', K_CTRL );
	}
	speed = oe_freecamSpeed->value * ( keys[K_SHIFT].down ? 2.0f : 1.0f ) * dt;

	// where it looks, sideways level, up and down straight
	Com_Memset( &rd, 0, sizeof( rd ) );
	CL_HwViewAxis( fcYaw, fcPitch, rd.viewaxis );
	dir[0] = (float)sin( DEG2RAD( fcYaw ) );
	dir[1] = (float)-cos( DEG2RAD( fcYaw ) );
	dir[2] = 0;
	if ( q3Mode == DS_VIEW && CL_DsWalking() ) {
		// walking on a DS map: level, at eye height, sliding along the walls
		vec3_t step;
		step[0] = speed * ( move * (float)cos( DEG2RAD( fcYaw ) ) + side * dir[0] );
		step[1] = speed * ( move * (float)sin( DEG2RAD( fcYaw ) ) + side * dir[1] );
		step[2] = 0;
		CL_DsWalk( fcOrigin, step );
	} else {
		VectorMA( fcOrigin, speed * move, rd.viewaxis[0], fcOrigin );
		VectorMA( fcOrigin, speed * side, dir, fcOrigin );
		fcOrigin[2] += speed * up;
	}

	if ( q3Mode == GAME_FREECAM ) {
		// the game's last frame, rendered from (about) here
		re.ClearScene();
		if ( hwShown.valid ) {
			CL_HwAddScene( rd.viewaxis, qfalse );
		}
		rd.rdflags = RDF_NOWORLDMODEL;
	} else if ( q3Mode == DS_VIEW ) {
		re.ClearScene();
		CL_DsAddScene( rd.viewaxis, qfalse );
		rd.rdflags = RDF_NOWORLDMODEL;
	} else {
		re.ClearScene();
		if (fcReturnMode == Q3_PLAYOVER) {
            CL_OE2ApplyCeiling(&rd);
            if (hwShown.valid && CL_HwNativeProc())
                CL_HwAddScene(rd.viewaxis, qtrue);
            CL_ProcLiveLights(&rd);
        }
	}
	rd.width = cls.glconfig.vidWidth;
	rd.height = cls.glconfig.vidHeight;
	rd.fov_x = 90.0f;
	rd.fov_y = (float)( atan2( rd.height, rd.width ) * 360.0 / M_PI );	// with fov_x 90
	VectorCopy( fcOrigin, rd.vieworg );
	rd.time = cls.realtime;
	re.RenderScene( &rd );
}

/*
=======================================================================

DRAWING

=======================================================================
*/

/* the phone screen at (x, y) size (dw, dh): qtrue if drawn here (the 3D view and the 2D on top) */
qboolean CL_HwDraw( float x, float y, float dw, float dh ) {
	int w, h, texW, texH, version;
	CL_HwApplyGameBSP();
    CL_UpdateLantern();

	if ( !CL_HwAvailable() || !hwOverlayValid || !OE_ScreenImage( &w, &h, &texW, &texH, &version ) ||
		w != hwOverlayW || h != hwOverlayH ) {
		return qfalse;
	}
	{
		int filter = !Q_stricmp( Cvar_VariableString( "fs_game" ), "doomrpg" ) ?
			doom_hwFilter->integer : oe_hwFilter->integer;
		if ( filterUsed != filter ) {
			filterUsed = filter;
		textureGen++;	// upload the textures again with the other filter
		}
	}
	if ( hwOverlayDirty || hwOverlayShaderGen != rendererGen || cl_screenFilter->modified ) {
		hwOverlayShader = re.UpdateRawImage( "*oe_overlay", hwOverlay, hwOverlayTexW, hwOverlayTexH,
			!cl_screenFilter->integer );
		hwOverlayShaderGen = rendererGen;
		hwOverlayDirty = qfalse;
	}
	if ( hwShown.valid ) {
		if ( q3Mode == Q3_PLAYOVER && q3MapName[0] ) {
			CL_Q3DrawPlayover( x, y, dw / w );
		} else {
			CL_HwDrawScene( x, y, dw / w );
		}
	}
	if(hwShown.valid)CL_HwDrawGpuSprites(x,y,dw,dh,w,h);
	if (hwShown.valid && lanternRaise > 0) {
        const oeHwScene_t *scene = &hwShown.scene;
        float size = scene->rect[3] * dh / h * 0.70f;
        float left = x + scene->rect[0] * dw / w;
        float bottom = y + (scene->rect[1] + scene->rect[3]) * dh / h;
        qhandle_t lantern = re.RegisterShaderNoMip("Textures/STEXELS_HD/lantern_hand.png");
        float eased = lanternRaise * lanternRaise * (3.0f - 2.0f*lanternRaise);
        float visibleHeight = size * eased;
        re.DrawStretchPic(left, bottom-visibleHeight, size, visibleHeight, 0, 0, 1, eased, lantern);
    }
    re.DrawStretchPic( x, y, dw, dh, 0, 0, (float)w / hwOverlayTexW, (float)h / hwOverlayTexH, hwOverlayShader );
	return qtrue;
}

void CL_HwRendererStarted( void ) {
    CL_HwDiscardSprites();
	rendererGen++;
	hwOverlayShader = 0;
	CL_DsRendererStarted();
}

void CL_HwInit( void ) {
	Cvar_Get("oe_hwBillboardOrigins", "1", CVAR_ROM);
	Cmd_AddCommand("oe_gpuWeaponStats",CL_HwGpuStats_f);
	oe_gpuWeapons = Cvar_Get("oe_gpuWeapons","1",CVAR_ARCHIVE);
	oe_renderer = Cvar_Get( "oe_renderer", "1", CVAR_ARCHIVE );	// read when a game starts
	// Map selection reads this before the DXR world or its lights exist.
	Cvar_Get( "r_id4RayLighting", "1", CVAR_ARCHIVE );
    Cvar_Get("r_oeDarkMode", "0", CVAR_ARCHIVE);
    Cvar_Get("r_oeRTXLightingQuality", "3", CVAR_ARCHIVE);
    Cvar_Get("r_useHBAOplus", "0", CVAR_ARCHIVE);
    Cvar_Get("r_useDLSS", "0", CVAR_ARCHIVE);
    Cvar_Get("oe_lantern", "0", CVAR_TEMP);
    Cvar_Get("r_useFXAA", "0", CVAR_ARCHIVE);
    Cvar_Get("oe_replaceSpritesWithModels", "1", CVAR_ARCHIVE);
	Cvar_Get( "r_oe_remasteredlighting", "0", CVAR_ARCHIVE );
	oe_hwFilter = Cvar_Get( "oe_hwFilter", "0", CVAR_ARCHIVE );
	doom_hwFilter = Cvar_Get( "doom_hwFilter", "1", CVAR_ARCHIVE );
	oe_playoverScale = Cvar_Get( "oe_playoverScale", "1", CVAR_ARCHIVE );
	oe_use_q3bsp_on_oe = Cvar_Get( "oe_use_q3bsp_on_oe", "0", CVAR_ARCHIVE );
	oe_use_q3bsp_on_oe2 = Cvar_Get( "oe_use_q3bsp_on_oe2", "0", CVAR_ARCHIVE );
	oe_use_q3bsp_on_oeds = Cvar_Get( "oe_use_q3bsp_on_oeds", "0", CVAR_ARCHIVE );
	doom_use_q3bsp = Cvar_Get( "doom_useQ3BSP", "0", CVAR_ARCHIVE );
	oe_freecamSpeed = Cvar_Get( "oe_freecamSpeed", "320", CVAR_ARCHIVE );
	oe_freecamSensitivity = Cvar_Get( "oe_freecamSensitivity", "5", CVAR_ARCHIVE );	// also free movement's mouse
	oe_moveMode = Cvar_Get( "oe_moveMode", "0", CVAR_ARCHIVE );
	Cvar_Get( "doom_gameStyle", "0", CVAR_ARCHIVE );
	oe_moveSpeed = Cvar_Get( "oe_moveSpeed", "192", CVAR_ARCHIVE );
	oe_turnTime = Cvar_Get( "oe_turnTime", "500", CVAR_ARCHIVE );
	// the games' scenes are polygons, a few thousand per frame (a DS map: up to about 30000 triangles)
	Cvar_Get( "r_maxpolys", "65536", 0 );
	Cvar_Get( "r_maxpolyverts", "196608", 0 );
	// Old configs may keep Q3's small 600-poly/3000-vertex limits. Enforce
	// enough room for captured RPG scenes before renderer initialization.
	if ( Cvar_VariableIntegerValue( "r_maxpolys" ) < 16384 ) {
		Cvar_Set( "r_maxpolys", "16384" );
	}
	if ( Cvar_VariableIntegerValue( "r_maxpolyverts" ) < 65536 ) {
		Cvar_Set( "r_maxpolyverts", "65536" );
	}
	Cmd_AddCommand( "map", CL_Map_f );
	Cmd_AddCommand( "devmap", CL_Devmap_f );
	Cmd_AddCommand( "r_testbsp", CL_Devmap_f );	// the older name
	Cmd_AddCommand( "oe_playover", CL_Playover_f );
	Cmd_AddCommand( "oe_idtech3freecam", CL_Freecam_f );
	CL_DsInit();
}

void CL_HwVidRestart( void ) {
	q3MapName[0] = 0;	// the renderer drops its world
	q3ManualWorld = qfalse;
	q3AutoFormats = -1;
	if ( q3Mode != GAME_FREECAM && q3Mode != DS_VIEW ) {	// (a DS map is not in the renderer)
		q3Mode = Q3_NONE;
	}
	fcReturnMode = Q3_NONE;
}
