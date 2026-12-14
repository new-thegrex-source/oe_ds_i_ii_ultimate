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
#include "cl_oe2models.h"
#include "../oe/oe_local.h"
#include "../oe/oe_ds_sprite_fit.h"
#include "../qcommon/qfiles.h"
#include "../renderer/tr_oe_wallmesh.h"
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
	char wallImage[MAX_QPATH];
	int wallGeneration;
	qhandle_t wallModel;
	int				uploaded;		// renderer and texture generations it was uploaded for
	qhandle_t		shaders[4];		// per oeHwBlend_t
	int				shaderGen;
} hwTexture_t;

static hwTexture_t	hwTextures[OE_HW_MAX_TEXTURES];
static int wallGeneration=1;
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
	const char *zoneTag = rayWorld && (t->desc.source >> 24) == OE_HWSRC_SPRITE &&
		((t->desc.source & 0xffffff) == 235 || (t->desc.source & 0xffffff) == 236) ? "/tree" : "";
	if ( rayWorld && t->pbr && blend == OE_HWB_OPAQUE ) {
		if ( !t->pbrShader ) {
			t->pbrShader = re.RegisterShaderText( va( "*oetex/%d/pbr%s/%d", id, zoneTag, blend ),
				va( "{ cull none nopicmip { clampMap *oetex/%d/pbr %s } }", id, stages[blend] ) );
		}
		if ( t->pbrShader ) return t->pbrShader;
	}
	if ( !t->shaders[blend] ) {
		// the image name is that of the texture; a shader name per blend mode
		t->shaders[blend] = re.RegisterShaderText( va( "*oetex/%d%s%s/%d", id, t->relief && blend == OE_HWB_OPAQUE ? "/relief" : "", zoneTag, blend ),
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
static cvar_t *oe_wandModel;
static cvar_t *oe_staffModel;
static cvar_t *oe_bobModel;
static oeHdSprite_t weaponPending, weaponShown;
static struct {
    int lastTime, lastMoveTime;
    float x, y, travel, phaseDistance, walk, attack;
    float swingSide;
    int bobFrom, bobTo, bobChangeTime;
    qboolean swingReady, swingStartLeft, wasSwinging, wasStepping;
} weaponMotion;
static void CL_HwAddViewWeapon(refdef_t *rd);
static void CL_HwAddLantern(refdef_t *rd);
static float lanternRaise, lanternSide;
static qboolean lanternSubmitted;
void CL_HwDiscardSprites(void) {
    weaponPending.drawW = weaponShown.drawW = 0;
    memset(&weaponMotion, 0, sizeof(weaponMotion));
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
    if (!weaponPending.drawW || (weaponPending.source >> 24) != (weaponShown.source >> 24))
        memset(&weaponMotion, 0, sizeof(weaponMotion));
    weaponShown = weaponPending;
    weaponPending.drawW = 0;
    gpuPendingCount=0;gpuSpriteBlocked=qfalse;
}
static void CL_HwGpuStats_f(void) {
    const char *name;
    if(Cmd_Argc()>1 && !Q_stricmp(Cmd_Argv(1),"reset")){gpuQueuedTotal=gpuPresentedTotal=gpuFallbackTotal=0;return;}
    Com_Printf("GPU weapon stats: queued %d, presented %d, CPU fallback %d\n",gpuQueuedTotal,gpuPresentedTotal,gpuFallbackTotal);
    if ((weaponShown.source >> 24) == OE_HWSRC_BOB_HELD || (weaponShown.source >> 24) == OE_HWSRC_BOB_CRAWL) {
        Com_Printf("Bob MD3: %s, frames %d/%d, travel %.1f\n",
                   !weaponShown.drawW ? "hidden" : (weaponShown.source >> 24) == OE_HWSRC_BOB_CRAWL ? "crawl" : "held",
                   weaponMotion.bobFrom, weaponMotion.bobTo, weaponMotion.travel);
        return;
    }
    switch (weaponShown.source>>24) {
        case OE_HWSRC_DAGGER_VIEW: name="Dagger";break;
        case OE_HWSRC_BLADE_VIEW: name="Black blade";break;
        case OE_HWSRC_HANDS_VIEW: name="Spell hands";break;
        case OE_HWSRC_STAFF_VIEW: name="Staff";break;
        default: name="Wand";break;
    }
    Com_Printf("%s MD3: %s, travel %.1f, walk %.2f, attack %.2f, swing side %.2f\n",name,
        weaponShown.drawW ? "shown" : "hidden", weaponMotion.travel, weaponMotion.walk, weaponMotion.attack,
        weaponMotion.swingSide);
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
static float CL_FreeEyeOffset( void );
int CL_FreePose( int enabled, int reset );
static void CL_HwResetActorMotion(void);

qboolean CL_HwAvailable( void ) {
	int w, h;
	CL_WindowSize( &w, &h );
	return oe_renderer && oe_renderer->integer && w > 0 && h > 0;
}

void CL_HwReset( void ) {
	int i;
	CL_HwResetActorMotion();
	CL_FreePose( 0, 1 );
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

static void CL_HwPresentFrame( hwFrame_t *dst, hwFrame_t *src ) {
	unsigned short *oldSnapshot = dst->snapshot;
	int oldSize = dst->snapshotSize;
	dst->scene = src->scene;
	Com_Memcpy( dst->quads, src->quads, src->scene.numQuads * sizeof( oeHwQuad_t ) );
	Com_Memcpy( dst->tiles, src->tiles, sizeof( dst->tiles ) );
	/* Hand off the captured view and recycle the previous buffer next tick. */
	dst->snapshot = src->snapshot;
	dst->snapshotSize = src->snapshotSize;
	src->snapshot = oldSnapshot;
	src->snapshotSize = oldSize;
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

void CL_HwScreen( const unsigned short *px, int w, int h, int pitch, qboolean unchanged ) {
	int tw, th,profileStart=Sys_Milliseconds();
	const oeHwScene_t *s;

	if ( !CL_HwAvailable() ) {
		hwOverlayValid = qfalse;
		return;
	}
	/* Transparency depends on both the final pixels and the underlying view.
	 * Only reuse the overlay if both inputs match. Always submit the new scene. */
	unchanged = unchanged && hwOverlayValid && w == hwOverlayW && h == hwOverlayH &&
	            hwPending.valid == hwShown.valid;
	// the 3D view described since the last frame belongs to this one
	if ( hwPending.valid ) {
		const int *rect = hwPending.scene.rect;
		unchanged = unchanged && !memcmp(rect, hwShown.scene.rect, sizeof(hwShown.scene.rect)) &&
		           !memcmp(hwPending.snapshot, hwShown.snapshot, (size_t)rect[2]*rect[3]*sizeof(unsigned short));
		CL_HwPresentFrame( &hwShown, &hwPending );
		hwPending.valid = qfalse;
	} else {
		hwShown.valid = qfalse;
	}
	if ( unchanged ) {
		OE_RenderMetric(1,Sys_Milliseconds()-profileStart);
		return;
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
#define OE_ORC_DIR "models/monsters/oe2_orc/"
#define OE_ORC_MODEL OE_ORC_DIR "rank0/orc.md3"

static const char *const orcJoints[] = {
    "body", "head", "arm_r", "hand_r", "arm_l", "hand_l", "thigh_r", "boot_r",
    "thigh_l", "boot_l", "axe", "bow", "string_a", "string_b"
};
static struct {
    int generation;
    qboolean ready, dxr;
    qhandle_t model, part[ARRAY_LEN(orcJoints)];
} orcRanks[3];
typedef struct {
    int time, lastMove, changed, source, pose;
    float x, y, travel, yaw;
    qboolean valid;
} hwActorMotion_t;
static hwActorMotion_t orcMotion[800];

static void CL_HwResetActorMotion(void) {
    Com_Memset(orcMotion, 0, sizeof(orcMotion));
    CL_OE2ResetMotion();
}

static qboolean CL_HwRegisterOrc(int rank, qboolean dxr) {
    int i;
    if (orcRanks[rank].generation == rendererGen && orcRanks[rank].dxr == dxr)
        return orcRanks[rank].ready;
    orcRanks[rank].generation = rendererGen;
    orcRanks[rank].dxr = dxr;
    orcRanks[rank].model = re.RegisterModel(dxr ? OE_ORC_DIR "rig.md3" : va(OE_ORC_DIR "rank%d/orc.md3", rank));
    orcRanks[rank].ready = orcRanks[rank].model != 0;
    if (dxr && orcRanks[rank].ready) {
        for (i = 0; i < ARRAY_LEN(orcJoints); i++) {
            orcRanks[rank].part[i] = re.RegisterModel(va(OE_ORC_DIR "rank%d/%s.md3", rank, orcJoints[i]));
            if (!orcRanks[rank].part[i]) orcRanks[rank].ready = qfalse;
        }
    }
    return orcRanks[rank].ready;
}

/* Rigid MD3 skin pieces share their DXR acceleration structures between actors and poses. */
void CL_HwTaggedEntity(const refEntity_t *root, const orientation_t *pose, qhandle_t model) {
    refEntity_t part = *root;
    int j, k;
    part.hModel = model;
    for (j = 0; j < 3; j++) {
        VectorMA(part.origin, pose->origin[j], root->axis[j], part.origin);
        VectorClear(part.axis[j]);
        for (k = 0; k < 3; k++) VectorMA(part.axis[j], pose->axis[j][k], root->axis[k], part.axis[j]);
    }
    VectorCopy(part.origin, part.oldorigin);
    re.AddRefEntityToScene(&part);
}

/* OE2 texels 49..56 are the active combat poses shared by the three orc ranks.
 * The monster slot, rather than its position or texture, identifies its motion. */
static qboolean CL_HwAddOrc(refEntity_t *ent, int flags, int texel, float scale, qboolean customWorld) {
    static const int keyframes[] = {0, 10, 11, 12, 13, 14, 16, 0};
    const int slot = (flags >> OE_HW_ACTOR_SLOT_SHIFT) & 1023;
    const int rank = (flags >> OE_HW_ACTOR_RANK_SHIFT) & 3;
    const int facing = (flags >> OE_HW_ACTOR_FACING_SHIFT) & 7;
    const qboolean dxr = Cvar_VariableIntegerValue("r_dx12RTXActive") != 0;
    const int now = cls.realtime;
    float x = ent->origin[0], y = ent->origin[1];
    float yaw = atan2f(-hwShown.scene.viewY / 65536.f - y, hwShown.scene.viewX / 65536.f - x);
    int from, to, i;
    float fraction;
    hwActorMotion_t *m;
    if (!(flags & OE_HW_ACTOR) || slot >= ARRAY_LEN(orcMotion) || rank >= ARRAY_LEN(orcRanks) ||
        texel < 49 || texel > 56 || !CL_HwRegisterOrc(rank, dxr)) return qfalse;
    m = &orcMotion[slot];
    if (!m->valid || now < m->time || (m->source == 55 && texel != 55)) {
        Com_Memset(m, 0, sizeof(*m));
        m->valid = qtrue;
        m->source = texel;
        m->changed = now - 500;
        m->pose = keyframes[texel-49];
        m->yaw = yaw;
    } else {
        float distance = hypotf(x - m->x, y - m->y);
        if (now - m->time < 350 && distance > .05f && distance <= 65.f) {
            m->travel += distance;
            m->lastMove = now;
        }
        if (texel != m->source) {
            m->changed = (texel == 55 && now - m->time > 400) ? now - 400 : now;
            m->source = texel;
        }
    }
    m->x = x; m->y = y; m->time = now;
    if (texel == 56 && facing >= 1 && facing <= 4) {
        static const float sleepingYaw[] = {0, 90, -90, 0, 180};
        yaw = DEG2RAD(sleepingYaw[facing]);
    } else if (texel == 56) yaw += (float)M_PI;
    if (texel != 55) m->yaw = yaw;
    if (texel == 55) {
        int elapsed = now - m->changed;
        from = elapsed < 150 ? m->pose : 15;
        to = elapsed < 150 ? 15 : 16;
        fraction = Com_Clamp(0, 1, elapsed < 150 ? elapsed / 150.f : (elapsed - 150) / 220.f);
    } else if (texel == 49 || texel == 56) {
        if (m->lastMove && now - m->lastMove < 160) {
            float phase = fmodf(m->travel / 46.f, 1.f) * 8.f;
            int step = (int)phase;
            from = 2 + step; to = 2 + (step + 1) % 8; fraction = phase - step;
        } else {
            float breath = (now % 2400) / 2400.f + slot * .173f;
            from = 0; to = 1; fraction = .5f - .5f * cosf(2.f * (float)M_PI * breath);
        }
        m->pose = fraction < .5f ? from : to;
    } else {
        from = m->pose; to = keyframes[texel-49];
        fraction = Com_Clamp(0, 1, (now - m->changed) / (texel == 50 || texel == 52 ? 140.f : 90.f));
        if (fraction >= 1) m->pose = to;
    }
    VectorSet(ent->axis[0], scale*cosf(m->yaw), scale*sinf(m->yaw), 0);
    VectorSet(ent->axis[1], -ent->axis[0][1], ent->axis[0][0], 0);
    VectorSet(ent->axis[2], 0, 0, scale);
    if (customWorld) VectorAdd(ent->origin, q3GameOffset, ent->origin);
    VectorCopy(ent->origin, ent->oldorigin);
    Com_Memset(ent->shaderRGBA, 255, sizeof(ent->shaderRGBA));
    if (!dxr) {
        ent->hModel = orcRanks[rank].model;
        ent->oldframe = from; ent->frame = to; ent->backlerp = 1.f - fraction;
        re.AddRefEntityToScene(ent);
    } else {
        for (i = 0; i < ARRAY_LEN(orcJoints); i++) {
            orientation_t tag;
            if (re.LerpTag(&tag, orcRanks[rank].model, from, to, fraction, orcJoints[i]))
                CL_HwTaggedEntity(ent, &tag, orcRanks[rank].part[i]);
        }
    }
    return qtrue;
}

static qhandle_t CL_HwPreloadSpriteModel(const char *path) {
    oe2ModelId_t id=CL_OE2ModelByPath(path);
    if (id!=HD_NONE) {
        if (id==HD_RAT) {CL_OE2RegisterModel(HD_RAT_MID);CL_OE2RegisterModel(HD_RAT_BLUE);}
        if (id==HD_DWARF) CL_OE2RegisterModel(HD_DWARF_GREEN);
        if (id==HD_CHEST) CL_OE2RegisterModel(HD_MIMIC);
        return CL_OE2RegisterModel(id);
    }
    if (!Q_stricmp(path, OE_ORC_MODEL) && Cvar_VariableIntegerValue("r_dx12RTXActive")) {
        int rank;
        for (rank = 0; rank < ARRAY_LEN(orcRanks); rank++) CL_HwRegisterOrc(rank, qtrue);
        return orcRanks[0].model;
    }
    return re.RegisterModel(path);
}

static qboolean CL_HwAddSpriteModel(const oeHwQuad_t *quad, const hwTexture_t *texture,
                                  const vec3_t viewForward, qboolean customWorld) {
    const char *path;
    qhandle_t model;
    refEntity_t ent;
    vec3_t left, right, top, horizontal;
    float spanS, spanT, height, planarWidth, modelScale;
    qboolean dsFit;
    qboolean isOrc;
    oe2ModelId_t hd;

    const int blend = quad->blend & ~OE_HW_BLEND_FLAGS;
    if (blend != OE_HWB_OPAQUE && blend != OE_HWB_ALPHA)
        return qfalse;
    path = OE_SpriteModelOverride(texture->desc.source);
    if (!path) return qfalse;
    hd=CL_OE2ModelByPath(path);
    if (blend == OE_HWB_ALPHA && !(hd>=HD_RAIDER && hd<=HD_SKELETON) && !strstr(path, "/ds_"))
        return qfalse;
    isOrc = !Q_stricmp(path, OE_ORC_MODEL);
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

    model = isOrc || hd!=HD_NONE ? 0 : re.RegisterModel(path);
    if (!isOrc && hd==HD_NONE && !model) return qfalse;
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
    if (hd!=HD_NONE) {
        vec3_t viewer,front;
        VectorSet(viewer,hwShown.scene.viewX/65536.f,-hwShown.scene.viewY/65536.f,0);
        VectorSet(front,horizontal[1],-horizontal[0],0);
        if (DotProduct(front,viewForward)>0) VectorInverse(front);
        VectorNormalize(front);
        ent.origin[2]=left[2];
        return CL_OE2WorldModel(hd,&ent,quad->blend,texture->desc.source&0xffffff,modelScale,
                                viewer,front,customWorld?q3GameOffset:NULL);
    }
    if (isOrc) {
        /* Native bitshapes span the full vertical box even when a pose flips its UVs. */
        ent.origin[2] = left[2];
        return CL_HwAddOrc(&ent, quad->blend, texture->desc.source & 0xffffff, modelScale, customWorld);
    }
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

static void CL_HwPreloadWall(const char *image) {
    char path[MAX_QPATH];
    if (OE_WallModelPath(image,path) && FS_ReadFile(path,NULL)>0) re.RegisterModel(path);
}

static qboolean CL_HwAddWallModel(const oeHwQuad_t *q,hwTexture_t *texture,int fade,qboolean customWorld) {
    const char *image=OE_TexelOverride(texture->desc.source);
    char path[MAX_QPATH],stem[MAX_QPATH];
    float s0,s1,t0,t1,smin,smax,tmin,tmax;
    vec3_t top,right,bottom,du,dv,eye,normal;
    refEntity_t ent={0};
    int sx,sy,count=0;
    struct { int x,y; qhandle_t model; } tiles[64];
    if (!image) return qfalse;
    if (texture->wallGeneration!=wallGeneration || Q_stricmp(image,texture->wallImage)) {
        Q_strncpyz(texture->wallImage,image,sizeof(texture->wallImage));
        texture->wallGeneration=wallGeneration;
        texture->wallModel=OE_WallModelPath(image,path) && FS_ReadFile(path,NULL)>0 ? re.RegisterModel(path) : 0;
    }
    if (!texture->wallModel || !OE_WallModelPath(image,path)) return qfalse;
    COM_StripExtension(path,stem,sizeof(stem));
    s0=q->st[0][0]/65536.f;s1=q->st[1][0]/65536.f;
    t0=q->st[0][1]/65536.f;t1=q->st[3][1]/65536.f;
    if (fabsf(s1-s0)<.0001f || fabsf(t1-t0)<.0001f) return qfalse;
    smin=fminf(s0,s1);smax=fmaxf(s0,s1);tmin=fminf(t0,t1);tmax=fmaxf(t0,t1);
    if ((ceilf(smax)-floorf(smin))*(ceilf(tmax)-floorf(tmin))>ARRAY_LEN(tiles)) return qfalse;
    CL_HwPoint(q->xyz[0],top);CL_HwPoint(q->xyz[1],right);CL_HwPoint(q->xyz[3],bottom);
    VectorSubtract(right,top,du);VectorScale(du,1.f/(s1-s0),du);
    VectorSubtract(bottom,top,dv);VectorScale(dv,1.f/(t1-t0),dv);
    CrossProduct(du,dv,normal);
    if (VectorNormalize(normal)<.0001f) return qfalse;
    VectorSet(eye,hwShown.scene.viewX/65536.f-top[0],-hwShown.scene.viewY/65536.f-top[1],0);
    if (DotProduct(normal,eye)<0) VectorInverse(normal);
    ent.reType=RT_MODEL;ent.nonNormalizedAxes=qtrue;
    VectorScale(normal,VectorLength(dv)/64.f,ent.axis[0]);
    VectorScale(du,1.f/64,ent.axis[1]);VectorScale(dv,-1.f/64,ent.axis[2]);
    ent.shaderRGBA[0]=ent.shaderRGBA[1]=ent.shaderRGBA[2]=(byte)fade;ent.shaderRGBA[3]=255;
    // Collect the whole line before submitting so a failed section can fall back atomically.
    for (sy=(int)floorf(tmin);sy<(int)ceilf(tmax);sy++) for (sx=(int)floorf(smin);sx<(int)ceilf(smax);sx++) {
        int u0=(int)lroundf(64*fmaxf(0,smin-sx)),u1=(int)lroundf(64*fminf(1,smax-sx));
        int v0=(int)lroundf(64*fmaxf(0,tmin-sy)),v1=(int)lroundf(64*fminf(1,tmax-sy));
        qhandle_t model=texture->wallModel;
        if (u0 || v0 || u1!=64 || v1!=64) {
            char section[MAX_QPATH];
            if (strlen(stem)+14>sizeof(section)) return qfalse;
            Com_sprintf(section,sizeof(section),"%s~%02x%02x%02x%02x.md3",stem,u0,v0,u1,v1);
            model=re.RegisterModel(section);
            if (!model) return qfalse;
        }
        tiles[count].x=sx;tiles[count].y=sy;tiles[count++].model=model;
    }
    for (sx=0;sx<count;sx++) {
        VectorMA(top,tiles[sx].x-s0,du,ent.origin);
        VectorMA(ent.origin,tiles[sx].y+1-t0,dv,ent.origin);
        if (customWorld) VectorAdd(ent.origin,q3GameOffset,ent.origin);
        ent.hModel=tiles[sx].model;
        re.AddRefEntityToScene(&ent);
    }
    return count>0;
}

/* The DXR world and its projected sprites do not share a raster depth buffer.
 * Hw_wall emits top-left, top-right, bottom-right, bottom-left. Keep the
 * original box for MD3 placement and crop only the submitted sprite quad. */
static qboolean CL_HwClipSpriteFloor(polyVert_t v[4], float floorZ) {
    int i;
    if (v[0].xyz[2] <= floorZ) return qfalse;
    for (i = 0; i < 2; ++i) {
        polyVert_t *bottom = &v[3-i];
        if (bottom->xyz[2] < floorZ) {
            const float t = (floorZ - bottom->xyz[2]) / (v[i].xyz[2] - bottom->xyz[2]);
            bottom->st[1] += t * (v[i].st[1] - bottom->st[1]);
            bottom->xyz[2] = floorZ;
        }
    }
    return qtrue;
}

static void CL_HwAddScene( vec3_t axis[3], qboolean spritesOnly ) {
	const oeHwScene_t *s = &hwShown.scene;
	polyVert_t	v[4];
	int			i, k, fade;
	qboolean	remasteredLighting = Cvar_VariableIntegerValue( "r_oe_remasteredlighting" ) ? qtrue : qfalse;
	const qboolean customWorld = spritesOnly && q3CustomPlayover;
    const qboolean clipFloor = !Q_stricmp(Cvar_VariableString("fs_game"), "oe2");
    qboolean converted;
    qboolean modelOverrides;
    qboolean supportsModels = spritesOnly || !Cvar_VariableIntegerValue("r_dx12RTXActive");
    int lastModelQuad = -2;
    qboolean spriteModels = Cvar_VariableIntegerValue("oe_replaceSpritesWithModels") && supportsModels;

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
        if (spritesOnly && (q->blend & OE_HW_CAMPFIRE) && Cvar_VariableIntegerValue("r_dx12RTXActive")) {
            refEntity_t fire = {0};
            fire.reType = RT_OE_CAMPFIRE;
            fire.origin[0] = (short)(q->alpha & 0xffff);
            fire.origin[1] = -(short)((unsigned)q->alpha >> 16);
            fire.origin[2] = q->xyz[3][2] / 65536.f;
            if (customWorld) VectorAdd(fire.origin, q3GameOffset, fire.origin);
            fire.radius = (q->xyz[0][2] - q->xyz[3][2]) / (65536.f * 64.f);
            re.AddRefEntityToScene(&fire);
            continue;
        }
		if (spriteModels && q->tex > 0 && q->tex < OE_HW_MAX_TEXTURES &&
			CL_HwAddSpriteModel(q, &hwTextures[q->tex], axis[0], customWorld)) {
            lastModelQuad = i;
            continue;
        }
        if (spritesOnly && (q->blend & OE_HW_BRAZIER_GLOW) && lastModelQuad == i-1)
            continue;
		if ( modelOverrides && !customWorld && q->tex > 0 && q->tex < OE_HW_MAX_TEXTURES &&
			CL_DsModelOverrideQuad( hwTextures[q->tex].desc.source, q, axis, fade ) ) continue;
        if(converted && q->tex>0 && q->tex<OE_HW_MAX_TEXTURES &&
           ((hwTextures[q->tex].desc.source>>24)&255)==OE_HWSRC_WALL && CL_BrewDsStaticQuad(q,hwTextures[q->tex].desc.source))continue;
        int blend = q->blend & ~OE_HW_BLEND_FLAGS;
        if (supportsModels && blend==OE_HWB_OPAQUE && q->tex>0 && q->tex<OE_HW_MAX_TEXTURES &&
            ((hwTextures[q->tex].desc.source>>24)&255)==OE_HWSRC_WALL &&
            CL_HwAddWallModel(q,&hwTextures[q->tex],fade,customWorld)) continue;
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
        if (clipFloor && q->tex > 0 && q->tex < OE_HW_MAX_TEXTURES &&
            (hwTextures[q->tex].desc.source >> 24) == OE_HWSRC_SPRITE &&
            !CL_HwClipSpriteFloor(v, s->floorZ / 65536.f + (customWorld ? q3GameOffset[2] : 0)))
            continue;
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
	rd.vieworg[2] = s->viewZ / 65536.0f + CL_FreeEyeOffset();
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
	CL_HwAddViewWeapon(&rd);
	CL_HwAddLantern(&rd);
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

#define OE_WAND_MODEL "models/weapons/oe2_wand/view.md3"
#define OE_STAFF_MODEL "models/weapons/oe2_staff/view.md3"
#define OE_BOB_DIR "models/players/bob/"

/* The ray renderer instances static meshes. Each joint shares one BLAS across every
 * pose. OpenGL can interpolate the same vertices directly from the complete MD3. */
static const char *const bobJoints[] = {
    "body", "head", "eyes", "arm_l", "hand_l", "arm_r", "hand_r",
    "thigh_l", "foot_l", "thigh_r", "foot_r", "tail0", "tail1", "tail2", "tail3", "tail4",
    "pad_hand_l", "pad_hand_r", "pad_foot_l", "pad_foot_r",
    "tail5", "tail6", "tail7", "tail8"
};
/* Classic MD3 stores at most 16 attachment tags per frame. The paws and the tip
 * of the tail share a second tag table with the same animation timebase. */
#define BOB_PRIMARY_TAGS 16
static struct {
    int generation;
    qboolean ready, dxr;
    qhandle_t model, feet, hands, part[ARRAY_LEN(bobJoints)];
} bobModels;

static qboolean CL_HwRegisterBob(void) {
    const qboolean dxr = Cvar_VariableIntegerValue("r_dx12RTXActive") != 0;
    orientation_t bind;
    int i;
    if (bobModels.generation == rendererGen && bobModels.dxr == dxr)
        return bobModels.ready;
    bobModels.generation = rendererGen;
    bobModels.dxr = dxr;
    bobModels.model = re.RegisterModel(dxr ? OE_BOB_DIR "rig.md3" : OE_BOB_DIR "bob.md3");
    bobModels.hands = re.RegisterModel(OE_BOB_DIR "palms.md3");
    bobModels.ready = bobModels.model && bobModels.hands &&
        re.LerpTag(&bind, bobModels.model, 0, 0, 0, "body");
    if (dxr && bobModels.ready) {
        bobModels.feet = re.RegisterModel(OE_BOB_DIR "feet.md3");
        if (!bobModels.feet) bobModels.ready = qfalse;
        for (i = 0; i < ARRAY_LEN(bobJoints); ++i) {
            bobModels.part[i] = re.RegisterModel(va(OE_BOB_DIR "parts/%s.md3", bobJoints[i]));
            if (!bobModels.part[i]) bobModels.ready = qfalse;
        }
    }
    return bobModels.ready;
}

qboolean CL_HwQueueViewWeapon(const oeHdSprite_t *cmd) {
    orientation_t bind;
    qhandle_t model;
    const qboolean staff = (cmd->source >> 24) == OE_HWSRC_STAFF_VIEW;
    const int kind = cmd->source >> 24;
    const qboolean bob = kind == OE_HWSRC_BOB_HELD || kind == OE_HWSRC_BOB_CRAWL;
    const cvar_t *enabled = bob ? oe_bobModel : staff ? oe_staffModel : oe_wandModel;
    const qboolean extra = kind >= OE_HWSRC_DAGGER_VIEW && kind <= OE_HWSRC_HANDS_VIEW;
    if (!(extra ? Cvar_VariableIntegerValue("oe_replaceSpritesWithModels") : enabled && enabled->integer) || !CL_HwAvailable() || !hwPending.valid ||
        Q_stricmp(Cvar_VariableString("fs_game"), "oe2") || cmd->drawW <= 0 ||
        cmd->width != hwPending.scene.rect[2] || cmd->height != hwPending.scene.rect[3])
        return qfalse;
    if (Cvar_VariableIntegerValue("r_dx12RTXActive") && (q3Mode != Q3_PLAYOVER || !q3MapName[0]))
        return qfalse;
    if (bob) {
        if (!CL_HwRegisterBob()) return qfalse;
    } else if (extra) {
        if (!CL_OE2RegisterModel((oe2ModelId_t)(HD_DAGGER+kind-OE_HWSRC_DAGGER_VIEW))) return qfalse;
        if (kind==OE_HWSRC_HANDS_VIEW && ((cmd->source>>8)&4) &&
            !CL_OE2RegisterModel((oe2ModelId_t)(HD_ORB_RED+((cmd->source>>8)&3)))) return qfalse;
    } else if (staff && CL_OE2RegisterModel(HD_STAFF)) {
        weaponPending = *cmd;
        return qtrue;
    } else {
        model = re.RegisterModel(staff ? OE_STAFF_MODEL : OE_WAND_MODEL);
        if (!model || !re.LerpTag(&bind, model, 0, 0, 0, "tag_pose")) return qfalse;
    }
    weaponPending = *cmd;
    return qtrue;
}

static void CL_HwSubmitBob(const refEntity_t *ent, int effects) {
    if (!bobModels.dxr && (effects & (OE_VIEW_HURT | OE_VIEW_INVISIBLE))) {
        refEntity_t overlay = *ent;
        const qboolean hurt = (effects & OE_VIEW_HURT) != 0;
        if (!(effects & OE_VIEW_INVISIBLE)) re.AddRefEntityToScene(ent);
        overlay.customShader = re.RegisterShader("models/weapons/oe2_wand/status");
        overlay.shaderRGBA[1] = hurt ? 24 : 222;
        overlay.shaderRGBA[2] = hurt ? 12 : 195;
        overlay.shaderRGBA[3] = (effects & OE_VIEW_INVISIBLE) ? 88 : 72;
        re.AddRefEntityToScene(&overlay);
    } else re.AddRefEntityToScene(ent);
}

static void CL_HwAddBob(refdef_t *rd, const oeHdSprite_t *cmd) {
    const qboolean crawl = (cmd->source >> 24) == OE_HWSRC_BOB_CRAWL;
    const int effects = (cmd->source >> 16) & 255;
    const int now = cls.realtime;
    const float x = hwShown.scene.viewX / 65536.f, y = hwShown.scene.viewY / 65536.f;
    const float distance = 26.f;
    const float halfW = distance * tanf(DEG2RAD(rd->fov_x) * .5f);
    const float halfH = distance * tanf(DEG2RAD(rd->fov_y) * .5f);
    const float scale = 2.f * halfH * cmd->drawH / (32.f * cmd->height);
    const float side = halfW * (1.f - 2.f * (cmd->x + .5f * cmd->drawW) / cmd->width);
    const float up = halfH * (1.f - 2.f * (cmd->y + (crawl ? .79f : .83f) * cmd->drawH) / cmd->height);
    float frac;
    int i;
    refEntity_t root = {0};
    if (!CL_HwRegisterBob()) return;
    if (crawl) {
        const qboolean stepping = (effects & OE_VIEW_STEPPING) != 0;
        const float delta = hypotf(x - weaponMotion.x, y - weaponMotion.y);
        const int dt = now - weaponMotion.lastTime;
        if (weaponMotion.lastTime && dt >= 0 && dt < 300 && delta < 90.f &&
            (stepping || weaponMotion.wasStepping) && delta > .01f) {
            weaponMotion.travel += delta;
            weaponMotion.lastMoveTime = now;
        }
        weaponMotion.x = x;
        weaponMotion.y = y;
        weaponMotion.wasStepping = stepping;
        /* Ease the game's tile steps over the intervening display frames. */
        weaponMotion.phaseDistance += (weaponMotion.travel - weaponMotion.phaseDistance) *
            (1.f - expf(-18.f * Com_Clamp(0.f, .12f, dt * .001f)));
        const float phase = fmodf(weaponMotion.phaseDistance / 40.f, 1.f) * 16.f;
        const int key = (int)phase;
        if (weaponMotion.lastMoveTime && now - weaponMotion.lastMoveTime < 190) {
            weaponMotion.bobFrom = 6 + key;
            weaponMotion.bobTo = 6 + (key + 1) % 16;
            frac = phase - key;
        } else {
            weaponMotion.bobFrom = weaponMotion.lastMoveTime ? 6 + key : 5;
            weaponMotion.bobTo = 5;
            frac = Com_Clamp(0.f, 1.f, (now - weaponMotion.lastMoveTime - 190) / 140.f);
        }
    } else {
        const int pose = (int)Com_Clamp(0, 4, (cmd->source & 255) - 1);
        if (!weaponMotion.lastTime || pose != weaponMotion.bobTo) {
            weaponMotion.bobFrom = weaponMotion.lastTime ? weaponMotion.bobTo : pose;
            weaponMotion.bobTo = pose;
            weaponMotion.bobChangeTime = now;
        }
        frac = Com_Clamp(0.f, 1.f, (now - weaponMotion.bobChangeTime) / 110.f);
    }
    weaponMotion.lastTime = now;
    root.reType = RT_MODEL;
    root.renderfx = RF_FIRST_PERSON | RF_DEPTHHACK | RF_NOSHADOW | RF_MINLIGHT;
    root.nonNormalizedAxes = qtrue;
    memset(root.shaderRGBA, 255, sizeof(root.shaderRGBA));
    VectorMA(rd->vieworg, distance, rd->viewaxis[0], root.origin);
    VectorMA(root.origin, side, rd->viewaxis[1], root.origin);
    VectorMA(root.origin, up, rd->viewaxis[2], root.origin);
    VectorCopy(root.origin, root.oldorigin);
    for (i = 0; i < 3; ++i)
        VectorScale(rd->viewaxis[i], (!crawl && i < 2) ? -scale : scale, root.axis[i]);
    if (crawl) {
        /* Looking down on the familiar's back keeps both forefeet and tail in view. */
        const float a = DEG2RAD(23.f);
        VectorScale(rd->viewaxis[0], scale*cosf(a), root.axis[0]);
        VectorMA(root.axis[0], scale*sinf(a), rd->viewaxis[2], root.axis[0]);
        VectorScale(rd->viewaxis[2], scale*cosf(a), root.axis[2]);
        VectorMA(root.axis[2], -scale*sinf(a), rd->viewaxis[0], root.axis[2]);
    }
    if (effects & OE_VIEW_HURT) rd->rdflags |= RDF_OE_WAND_HURT;
    if (effects & OE_VIEW_INVISIBLE) rd->rdflags |= RDF_OE_WAND_INVISIBLE;
    if (!crawl) {
        root.hModel = bobModels.hands;
        CL_HwSubmitBob(&root, effects);
    }
    if (!bobModels.dxr) {
        root.hModel = bobModels.model;
        root.oldframe = weaponMotion.bobFrom;
        root.frame = weaponMotion.bobTo;
        root.backlerp = 1.f - frac;
        CL_HwSubmitBob(&root, effects);
        return;
    }
    for (i = 0; i < ARRAY_LEN(bobJoints); ++i) {
        orientation_t pose;
        if (!re.LerpTag(&pose, i < BOB_PRIMARY_TAGS ? bobModels.model : bobModels.feet,
                        weaponMotion.bobFrom, weaponMotion.bobTo, frac, bobJoints[i]))
            continue;
        CL_HwTaggedEntity(&root, &pose, bobModels.part[i]);
    }
}

/* Place an authored 64-unit sprite canvas in the same frustum as the original overlay.
 * The models face the eye: X and Y both reverse, preserving triangle winding. */
static void CL_HwViewRoot(const refdef_t *rd, float center, float bottom, float size,
                          float aspect, refEntity_t *root) {
    const float distance=25.f, sy=distance*tanf(DEG2RAD(rd->fov_y)*.5f);
    const float sx=distance*tanf(DEG2RAD(rd->fov_x)*.5f);
    const float scale=2.f*sy*size/64.f;
    VectorMA(rd->vieworg,distance,rd->viewaxis[0],root->origin);
    VectorMA(root->origin,(1.f-2.f*center)*sx,rd->viewaxis[1],root->origin);
    VectorMA(root->origin,(1.f-2.f*bottom)*sy,rd->viewaxis[2],root->origin);
    VectorScale(rd->viewaxis[0],-scale,root->axis[0]);
    VectorScale(rd->viewaxis[1],-scale*aspect,root->axis[1]);
    VectorScale(rd->viewaxis[2],scale,root->axis[2]);
    root->reType=RT_MODEL;root->nonNormalizedAxes=qtrue;
    root->renderfx=RF_FIRST_PERSON|RF_DEPTHHACK|RF_NOSHADOW|RF_MINLIGHT;
    VectorCopy(root->origin,root->oldorigin);Com_Memset(root->shaderRGBA,255,sizeof(root->shaderRGBA));
}

static void CL_HwArticulatedWeapon(refdef_t *rd,const oeHdSprite_t *cmd,oe2ModelId_t id) {
    const int now=cls.realtime,effects=(cmd->source>>16)&255,pose=cmd->source&255;
    const float dt=Com_Clamp(0,.12f,(now-weaponMotion.lastTime)*.001f);
    float center=(cmd->x+.5f*cmd->drawW)/cmd->width, bottom=(float)(cmd->y+cmd->drawH)/cmd->height;
    float size=(float)cmd->drawH/cmd->height, aspect=(float)cmd->drawW/cmd->width/size*
        tanf(DEG2RAD(rd->fov_x)*.5f)/tanf(DEG2RAD(rd->fov_y)*.5f);
    int from,to;float fraction;
    refEntity_t ent={0};
    const float x=hwShown.scene.viewX/65536.f,y=hwShown.scene.viewY/65536.f;
    float distance=hypotf(x-weaponMotion.x,y-weaponMotion.y);
    if (weaponMotion.lastTime && distance<90.f && distance>.01f &&
        ((effects&OE_VIEW_STEPPING) || weaponMotion.wasStepping)) {
        weaponMotion.travel+=distance;weaponMotion.lastMoveTime=now;
    }
    weaponMotion.x=x;weaponMotion.y=y;weaponMotion.wasStepping=(effects&OE_VIEW_STEPPING)!=0;
    weaponMotion.walk+=( (weaponMotion.lastMoveTime && now-weaponMotion.lastMoveTime<150 ? 1.f:0.f)-weaponMotion.walk)*(1.f-expf(-12.f*dt));
    if (id==HD_STAFF) {
        float target=cmd->flip ? 1.f : 0.f;
        if (!weaponMotion.swingReady) {weaponMotion.swingSide=target;weaponMotion.swingReady=qtrue;}
        weaponMotion.swingSide+=Com_Clamp(-dt*3.2f,dt*3.2f,target-weaponMotion.swingSide);
        center+=(1.f-2.f*center)*weaponMotion.swingSide;
        fraction=8.f*weaponMotion.swingSide;from=(int)fraction;to=MIN(from+1,8);fraction-=from;
        weaponMotion.attack=Com_Clamp(0,1,weaponMotion.attack+dt*(pose?8.f:-5.f));
        bottom-=.032f*weaponMotion.attack;
    } else {
        if (!weaponMotion.lastTime || pose!=weaponMotion.bobTo) {
            weaponMotion.bobFrom=weaponMotion.lastTime?weaponMotion.bobTo:pose;
            weaponMotion.bobTo=pose;weaponMotion.bobChangeTime=now;
        }
        from=weaponMotion.bobFrom;to=weaponMotion.bobTo;fraction=Com_Clamp(0,1,(now-weaponMotion.bobChangeTime)/110.f);
    }
    weaponMotion.lastTime=now;
    if (id==HD_BLADE && to==0 && (from==0 || fraction>=1)) {
        static const int flames[]={0,2,3};
        const float pulse=(now%600)/200.f;
        int k=(int)pulse;
        from=flames[k];to=flames[(k+1)%3];fraction=pulse-k;
    }
    bottom+=.008f*weaponMotion.walk*cosf(weaponMotion.travel*.094f);
    center+=.005f*weaponMotion.walk*sinf(weaponMotion.travel*.047f);
    CL_HwViewRoot(rd,center,bottom,size,aspect,&ent);
    if (id==HD_STAFF && weaponMotion.attack>0) {
        vec3_t forward;
        float a=DEG2RAD(18.f*weaponMotion.attack);
        VectorCopy(ent.axis[0],forward);
        VectorScale(forward,cosf(a),ent.axis[0]);VectorMA(ent.axis[0],sinf(a),ent.axis[2],ent.axis[0]);
        VectorScale(ent.axis[2],cosf(a),ent.axis[2]);VectorMA(ent.axis[2],-sinf(a),forward,ent.axis[2]);
    }
    if (effects&OE_VIEW_HURT) rd->rdflags|=RDF_OE_WAND_HURT;
    if (effects&OE_VIEW_INVISIBLE) rd->rdflags|=RDF_OE_WAND_INVISIBLE;
    if ((effects&(OE_VIEW_HURT|OE_VIEW_INVISIBLE)) && !Cvar_VariableIntegerValue("r_dx12RTXActive")) {
        if (!(effects&OE_VIEW_INVISIBLE)) CL_OE2DrawPose(id,&ent,from,to,fraction);
        ent.customShader=re.RegisterShader("models/weapons/oe2_wand/status");
        ent.shaderRGBA[1]=(effects&OE_VIEW_HURT)?24:222;
        ent.shaderRGBA[2]=(effects&OE_VIEW_HURT)?12:195;
        ent.shaderRGBA[3]=(effects&OE_VIEW_INVISIBLE)?88:72;
    }
    CL_OE2DrawPose(id,&ent,from,to,fraction);
    if (id==HD_HANDS && pose==0 && ((cmd->source>>8)&4) && !(effects&OE_VIEW_INVISIBLE)) {
        refEntity_t orb=ent;
        int variant=(cmd->source>>8)&3;
        vec3_t glow;
        static const vec3_t color[]={{1,.13f,.08f},{.21f,1,.13f},{.28f,.61f,1}};
        orb.customShader=0;
        VectorMA(orb.origin,.36f*sinf(now*.005f),orb.axis[2],orb.origin);
        VectorCopy(orb.origin,orb.oldorigin);
        CL_OE2DrawPose((oe2ModelId_t)(HD_ORB_RED+variant),&orb,0,0,0);
        VectorMA(orb.origin,30.f,orb.axis[2],glow);
        re.AddLightToScene(glow,20.f,color[variant][0]*.15f,color[variant][1]*.15f,color[variant][2]*.15f);
    }
}

static void CL_HwAddViewWeapon(refdef_t *rd) {
    const oeHdSprite_t *cmd = &weaponShown;
    const qboolean staff = (cmd->source >> 24) == OE_HWSRC_STAFF_VIEW;
    const float pivotX = staff ? 315.f / 1024.f : .525f;
    const float pivotY = staff ? 850.f / 1024.f : .885f;
    const float x = hwShown.scene.viewX / 65536.f, y = hwShown.scene.viewY / 65536.f;
    const float distance = 16.f;
    const int effects = (cmd->source >> 16) & 255;
    const qboolean hurt = (effects & OE_VIEW_HURT) != 0;
    const qboolean invisible = (effects & OE_VIEW_INVISIBLE) != 0;
    float elapsed, step, walkTarget, phase, key, walkWeight, scale, side, up;
    float sx, sy, axes[3][3];
    int i, j, k, now = cls.realtime;
    qboolean casting;
    orientation_t walk, cast;
    refEntity_t ent = {0};
    if (!cmd->drawW || cmd->width <= 0 || cmd->height <= 0) return;
    if (staff && CL_OE2RegisterModel(HD_STAFF)) {CL_HwArticulatedWeapon(rd,cmd,HD_STAFF);return;}
    if ((cmd->source>>24)>=OE_HWSRC_DAGGER_VIEW && (cmd->source>>24)<=OE_HWSRC_HANDS_VIEW) {
        CL_HwArticulatedWeapon(rd,cmd,(oe2ModelId_t)(HD_DAGGER+(cmd->source>>24)-OE_HWSRC_DAGGER_VIEW));
        return;
    }
    if ((cmd->source >> 24) == OE_HWSRC_BOB_HELD || (cmd->source >> 24) == OE_HWSRC_BOB_CRAWL) {
        CL_HwAddBob(rd, cmd);
        return;
    }
    ent.hModel = re.RegisterModel(staff ? OE_STAFF_MODEL : OE_WAND_MODEL);
    if (!ent.hModel) return;
    step = hypotf(x-weaponMotion.x, y-weaponMotion.y);
    elapsed = (now - weaponMotion.lastTime) * .001f;
    if (!weaponMotion.lastTime || elapsed < 0 || elapsed > .3f || step > 96.f) {
        memset(&weaponMotion, 0, sizeof(weaponMotion));
        step = elapsed = 0;
        weaponMotion.lastMoveTime = now - 1000;
    }
    if (staff) {
        qboolean stepping = (effects & OE_VIEW_STEPPING) != 0;
        if (!stepping && !weaponMotion.wasStepping) step = 0;
        weaponMotion.wasStepping = stepping;
    }
    if (step > .001f) weaponMotion.lastMoveTime = now;
    weaponMotion.x = x; weaponMotion.y = y; weaponMotion.lastTime = now;
    weaponMotion.travel += step;
    weaponMotion.phaseDistance += (weaponMotion.travel-weaponMotion.phaseDistance) * (1.f-expf(-14.f*elapsed));
    walkTarget = now - weaponMotion.lastMoveTime < 115 ? 1.f : 0.f;
    weaponMotion.walk += (walkTarget-weaponMotion.walk) * (1.f-expf(-12.f*elapsed));
    casting = (cmd->source & 255) == 1;
    weaponMotion.attack = Com_Clamp(0.f, 1.f, weaponMotion.attack + elapsed*(casting ? 10.f : -6.f));
    phase = fmodf(weaponMotion.phaseDistance / 112.f, 1.f) * 16.f;
    k = (int)phase;
    if (!re.LerpTag(&walk, ent.hModel, 1+k, 1+(k+1)%16, phase-k, "tag_pose")) return;
    key = casting ? 17.f+8.f*weaponMotion.attack : 33.f-8.f*weaponMotion.attack;
    if (staff) {
        float target, delta, maxStep;
        if (!weaponMotion.swingReady) {
            weaponMotion.swingSide = cmd->flip != 0;
            weaponMotion.swingReady = qtrue;
        }
        /* BREW toggles the side at impact. Carry the grip through that change. */
        if (casting && !weaponMotion.wasSwinging)
            weaponMotion.swingStartLeft = weaponMotion.swingSide >= .5f;
        target = casting ? !weaponMotion.swingStartLeft : cmd->flip != 0;
        maxStep = elapsed * (casting ? 9.f : 6.f);
        delta = target - weaponMotion.swingSide;
        weaponMotion.swingSide += Com_Clamp(-maxStep, maxStep, delta);
        key = target ? 17.f+8.f*weaponMotion.swingSide : 33.f-8.f*weaponMotion.swingSide;
        weaponMotion.wasSwinging = casting;
    }
    k = (int)key;
    if (!re.LerpTag(&cast, ent.hModel, k, k<33 ? k+1 : k, key-k, "tag_pose")) return;
    walkWeight = invisible ? 0.f : (1.f-weaponMotion.attack)*weaponMotion.walk;

    // Follow the scripted weapon canvas. Keep the knuckles above the rendered HUD rim.
    sx = tanf(rd->fov_x*(float)M_PI/360.f)*distance;
    sy = tanf(rd->fov_y*(float)M_PI/360.f)*distance;
    side = sx*(1.f-2.f*(cmd->x + pivotX*cmd->drawW)/cmd->width);
    up = sy*(1.f-2.f*(cmd->y + pivotY*cmd->drawH)/cmd->height);
    scale = 2.f*sy*cmd->drawH/(32.f*cmd->height);
    VectorMA(rd->vieworg, distance, rd->viewaxis[0], ent.origin);
    VectorMA(ent.origin, side, rd->viewaxis[1], ent.origin);
    VectorMA(ent.origin, up, rd->viewaxis[2], ent.origin);
    for (i=0;i<3;i++) {
        VectorMA(ent.origin, scale*(cast.origin[i]+walkWeight*walk.origin[i]), rd->viewaxis[i], ent.origin);
        for (j=0;j<3;j++)
            axes[i][j] = cast.axis[i][j] + walkWeight*(walk.axis[i][j] - (i==j));
    }
    for (i=0;i<3;i++) {
        for (j=0;j<3;j++) VectorMA(ent.axis[i], axes[i][j]*scale, rd->viewaxis[j], ent.axis[i]);
    }
    VectorCopy(ent.origin, ent.oldorigin);
    ent.nonNormalizedAxes = qtrue;
    ent.reType = RT_MODEL;
    ent.renderfx = RF_FIRST_PERSON | RF_DEPTHHACK | RF_NOSHADOW | RF_MINLIGHT;
    memset(ent.shaderRGBA, 255, sizeof(ent.shaderRGBA));
    if (hurt) rd->rdflags |= RDF_OE_WAND_HURT;
    if (invisible) rd->rdflags |= RDF_OE_WAND_INVISIBLE;
    if ((hurt || invisible) && !Cvar_VariableIntegerValue("r_dx12RTXActive")) {
        if (!invisible) re.AddRefEntityToScene(&ent);
        ent.customShader = re.RegisterShader("models/weapons/oe2_wand/status");
        ent.shaderRGBA[0] = 255;
        ent.shaderRGBA[1] = hurt ? 24 : 222;
        ent.shaderRGBA[2] = hurt ? 12 : 195;
        ent.shaderRGBA[3] = invisible ? 88 : 72;
    }
    re.AddRefEntityToScene(&ent);
    {
        const int glow = (cmd->source >> 8) & 255;
        if (!staff && !invisible && (casting || (glow >= 4 && glow <= 7))) {
            static const vec3_t colors[] = {{1,.82f,.47f},{1,.27f,.10f},{.43f,.65f,1},{.12f,.85f,.95f}};
            const float *color = colors[glow >= 4 && glow <= 7 ? glow-4 : 0];
            orientation_t muzzle;
            if (re.LerpTag(&muzzle, ent.hModel, 0, 0, 0, "tag_flash")) {
                vec3_t pos;
                VectorCopy(ent.origin, pos);
                for (i=0;i<3;i++) VectorMA(pos, muzzle.origin[i], ent.axis[i], pos);
                const float power = casting ? .45f : .07f;
                re.AddLightToScene(pos, scale*(casting ? 42.f : 9.f),
                    color[0]*power, color[1]*power, color[2]*power);
            }
        }
    }
}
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
	const char *hound;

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
	} else {
		/* A hot DXR reload releases the previous world's *oetex images.
		 * Keep the CPU texels and lazily repopulate only the visible slots. */
		++textureGen;
	}
	CL_OE2ResetModels();
	// DXR seals its material atlas on the first world draw. Reserve the view weapon
	// while loading the map, including when it is first equipped later in play.
	if (Cvar_VariableIntegerValue("r_dx12RTXActive") && !Q_stricmp(Cvar_VariableString("fs_game"), "oe2")) {
        int id;
        for (id=HD_DAGGER;id<HD_COUNT;id++) CL_OE2RegisterModel((oe2ModelId_t)id);
		re.RegisterModel(OE_WAND_MODEL);
		re.RegisterModel(OE_STAFF_MODEL);
		/* A world reload rebuilds the DXR model table without restarting the renderer. */
		Com_Memset(orcRanks, 0, sizeof(orcRanks));
		bobModels.generation = 0;
		if (oe_bobModel && oe_bobModel->integer) CL_HwRegisterBob();
	}
	CL_HwResetActorMotion();
	/* DS meshes also need their indexed cutout skins in the atlas before the first draw. */
	OE_RegisterSpriteModelOverrides( CL_HwPreloadSpriteModel, Cvar_VariableIntegerValue("r_dx12RTXActive") != 0 );
	hound = OE_SpriteModelOverride((OE_HWSRC_SPRITE << 24) | 98);
	Cvar_Set("oe_hwBestiary", hound && CL_OE2ModelByPath(hound) == HD_CERBERUS &&
	    CL_OE2RegisterModel(HD_CERBERUS) ? "1" : "0");
    ++wallGeneration;
    if (Cvar_VariableIntegerValue("r_dx12RTXActive")) OE_PreloadWallModels(CL_HwPreloadWall);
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
        rd->vieworg[2]=s->viewZ/65536.0f + CL_FreeEyeOffset();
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
	rd->vieworg[2] = q3SpawnOrigin[2] + 26 + scale * ( ( s->viewZ - poAnchorZ ) / 65536.0f + CL_FreeEyeOffset() );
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

static int lanternUpdateTime;

static qboolean CL_OE2Playover(void) {
    return !Q_stricmpn(q3MapName, "maps/oe2_", 9) ||
        (q3AutoPlayover && !Q_stricmp(Cvar_VariableString("fs_game"), "oe2"));
}

static void CL_UpdateLantern(void) {
    int now = Sys_Milliseconds();
    qboolean active = hwShown.valid && !Q_stricmp(Cvar_VariableString("fs_game"),"oe2") &&
        Cvar_VariableIntegerValue("r_oeDarkMode") &&
        (q3Mode!=Q3_PLAYOVER || CL_OE2Playover());
    lanternSubmitted=qfalse;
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

static void CL_HwAddLantern(refdef_t *rd) {
    float size=.7f, center,phase,eased;
    int from,to;
    refEntity_t root={0};
    vec3_t light;
    if (lanternRaise<=0 || !hwShown.valid) return;
    lanternSide=weaponShown.drawW && (weaponShown.source>>24)==OE_HWSRC_STAFF_VIEW ? weaponMotion.swingSide : 0.f;
    center=.5f*size*rd->height/rd->width;
    center+=(1.f-2.f*center)*lanternSide;
    eased=lanternRaise*lanternRaise*(3.f-2.f*lanternRaise);
    CL_HwViewRoot(rd,center,1.f+(1.f-eased)*size,size,1.f,&root);
    VectorMA(rd->vieworg,7.f,rd->viewaxis[0],light);
    VectorMA(light,4.2f*(1.f-2.f*lanternSide),rd->viewaxis[1],light);
    re.AddLightToScene(light,230,lanternRaise*1.8f,lanternRaise*1.12f,lanternRaise*.54f);
    if (!CL_OE2RegisterModel(HD_LANTERN)) return;
    phase=8.f*lanternSide;from=(int)phase;to=MIN(from+1,8);
    CL_OE2DrawPose(HD_LANTERN,&root,from,to,phase-from);
    lanternSubmitted=qtrue;
}

static void CL_ProcLiveLights(refdef_t *rd) {
    const oeHwScene_t *s = &hwShown.scene;
    int i;
    const qboolean stockOe2 = !Q_stricmpn(q3MapName, "maps/oe2_", 9);
    const qboolean oe2 = CL_OE2Playover();
    const qboolean ds = !Q_stricmpn(q3MapName, "maps/oeds_", 10);
    if (!Cvar_VariableIntegerValue("r_dx12RTXActive") || !hwShown.valid ||
        (!oe2 && !ds) || !strstr(q3MapName,".proc")) return;
    if (oe2 && !stockOe2 && !s->numLights) {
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
	CL_HwAddViewWeapon(&rd);
	CL_HwAddLantern(&rd);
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

/* Only the three OE modules enable these controls, and only while walking.
 * Measure the arc in real time, independent of the turn clock and frame rate. */
static struct {
	qboolean active, jumping, crouching;
	int jumpStart, lastUpdate;
	float duck;
} fpPose;
static qboolean fpPoseKey[2];

static float CL_FreeEyeOffset( void ) {
	float t, step, height = 0;
	if ( !fpPose.active || !CL_FreePlayActive() ) return 0;
	step = Com_Clamp( 0, 1, (cls.realtime - fpPose.lastUpdate) / 160.f );
	fpPose.lastUpdate = cls.realtime;
	fpPose.duck = Com_Clamp( 0, 1, fpPose.duck + (fpPose.crouching ? step : -step) );
	if ( fpPose.jumping ) {
		t = Com_Clamp( 0, 1, (cls.realtime - fpPose.jumpStart) / 540.f );
		height = 60.f * t * (1.f - t);
		if ( t >= 1 ) fpPose.jumping = qfalse;
	}
	t = fpPose.duck;
	return height - 14.f * t*t*(3.f - 2.f*t);
}

int CL_FreePose( int enabled, int reset ) {
	if ( !enabled || reset || !fpPose.active || !CL_FreePlayActive() || CL_HwWorldViewActive() ) {
		Com_Memset( &fpPose, 0, sizeof(fpPose) );
		if ( !enabled || !CL_FreePlayActive() || CL_HwWorldViewActive() ) return 0;
		fpPose.active = qtrue;
		fpPose.lastUpdate = cls.realtime;
	}
	return (int)roundf( CL_FreeEyeOffset() );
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
		fpPose.active = qfalse;
		fpYaw = 0;	// the mouse moved for something else
	}
	fpLastAsk = cls.realtime;
	move->speed = oe_moveSpeed->integer > 0 ? oe_moveSpeed->integer : 192;
	if ( fpPose.active && fpPose.crouching ) move->speed = MAX( 1, move->speed / 2 );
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

/* Consume matching key releases even when a menu opened during the press. */
qboolean CL_FreePlayKey( int key, qboolean down ) {
	if ( key == K_SPACE || key == K_CTRL ) {
		const int slot = key == K_CTRL;
		if ( down ? (!fpPose.active || !CL_FreePlayActive() || CL_HwWorldViewActive()) : !fpPoseKey[slot] )
			return qfalse;
		fpPoseKey[slot] = down;
		CL_FreeEyeOffset();
		if ( slot ) fpPose.crouching = down;
		else if ( down && !fpPose.jumping ) {
			fpPose.jumping = qtrue;
			fpPose.jumpStart = cls.realtime;
		}
		return qtrue;
	}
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
	if (hwShown.valid && lanternRaise > 0 && !lanternSubmitted) {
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
    CL_OE2ResetModels();
    CL_HwDiscardSprites();
	rendererGen++;
    ++wallGeneration;
	hwOverlayShader = 0;
	CL_DsRendererStarted();
}

void CL_HwInit( void ) {
	Cvar_Get("oe_hwBillboardOrigins", "1", CVAR_ROM);
    Cvar_Get("oe_hwFireVolumes", "1", CVAR_ROM);
	Cvar_Get("oe_hwActorPoses", "1", CVAR_ROM);
	Cvar_Get("oe_hwBestiary", "0", CVAR_ROM);
	Cvar_Get("oe_hwModelEvents", "1", CVAR_ROM);
	Cmd_AddCommand("oe_gpuWeaponStats",CL_HwGpuStats_f);
	oe_gpuWeapons = Cvar_Get("oe_gpuWeapons","1",CVAR_ARCHIVE);
	oe_wandModel = Cvar_Get("oe_wandModel","1",CVAR_ARCHIVE);
	oe_staffModel = Cvar_Get("oe_staffModel","1",CVAR_ARCHIVE);
	oe_bobModel = Cvar_Get("oe_bobModel","1",CVAR_ARCHIVE);
	Cvar_Get("oe_bobFirstPerson","0",CVAR_ARCHIVE);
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
    Cvar_Get("oe_censored", "0", CVAR_ARCHIVE);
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
