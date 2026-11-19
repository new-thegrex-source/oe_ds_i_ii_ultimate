/* Original DS assets recovered from ARM9 USA HUD and gallery routines. */
#include "ui_local.h"
#include "oe_vm.h"
#include "ds_ui.h"
#include "ds_local.h"
static Image heart,fill,icons,wand,photo,loadingImage,spellRing,wandPrompt;
static int loaded,galleryIndex,wandPromptId;
/* ARM9 USA 0206b868: 15 records {image key, width, MenuStrings index}. */
static const unsigned galleryKeys[15]={0x3b0047,0x42004e,0x43004f,0x440050,0x450051,
    0x460052,0x470053,0x480054,0x490055,0x3c0048,0x3d0049,0x3e004a,0x3f004b,0x40004c,0x41004d};
static const int galleryTitles[15]={264,265,266,267,268,269,270,271,272,273,274,275,276,11,277};
static unsigned GalleryBits(void){
    char value[32];unsigned saved,bits;
    trap_Cvar_VariableStringBuffer("oeds_galleryUnlocked",value,sizeof(value));saved=(unsigned)atoi(value)&0x7fff;
    bits=(saved|g_app->player->dsCollectibles)&0x7fff;g_app->player->dsCollectibles=bits;
    if(bits!=saved){App_snprintf(value,sizeof(value),"%u",bits);trap_Cvar_Set("oeds_galleryUnlocked",value);}
    return bits;
}
int DsGallery_unlocked(int index){return index>=0&&index<15&&(GalleryBits()&(1u<<index));}
void DsGallery_found(int index){if(index>=0&&index<15){g_app->player->dsCollectibles|=1u<<index;GalleryBits();}}

const char *DsGallery_title(int index){return index>=0&&index<15?DsStrings_get("MenuStrings",galleryTitles[index]):"";}
static int Load(Image *image,unsigned key,int shape) {
    int info[3]={0,0,0};IBitmap *bitmap;
    if(!shape && key==0x25e)info[2]=0xcc0000;
    if(!trap_DsUiImage(key,shape,NULL,0,info))return 0;
    if(info[0]<1||info[1]<1||info[0]>512||info[1]>2048)return 0;
    bitmap=IBITMAP_Create(info[0],info[1]);if(!bitmap)return 0;
    if(!trap_DsUiImage(key,shape,bitmap->px,info[0]*info[1],info)){
        IBITMAP_Release(bitmap);return 0;
    }
    IBITMAP_SetTransparencyColor(bitmap,0xf81f);
    memset(image,0,sizeof(*image));image->bitmap=bitmap;
    image->width=info[0];image->height=info[1];image->depth=16;image->transparent=1;return 1;
}
static void Free(Image *image){if(image->bitmap)IBITMAP_Release(image->bitmap);memset(image,0,sizeof(*image));}
int DsUi_loadShapeImage(int imageId,Image *image){
	unsigned shape, palette, key;
	switch (imageId) {
	case 70: shape=70;palette=58;break;
	case 192: shape=168;palette=155;break; case 193: shape=169;palette=156;break;
	case 194: shape=170;palette=157;break; case 195: shape=171;palette=158;break;
	case 196: shape=172;palette=159;break; case 197: shape=173;palette=160;break;
	case 198: shape=174;palette=161;break; case 199: shape=175;palette=162;break;
	case 200: shape=176;palette=163;break; case 201: shape=177;palette=164;break;
	case 202: shape=178;palette=165;break; case 203: shape=179;palette=166;break;
	case 315: shape=291;palette=275;break; case 332: shape=308;palette=287;break;
	case 333: shape=309;palette=288;break;
	default: return 0;
	}
	key=(palette<<16)|shape;
    return Load(image,key,1);
}
void DsUi_freeImage(Image *image){if(image)Free(image);}
int DsHud_style(void){char value[16];trap_Cvar_VariableStringBuffer("oeds_hudStyle",value,sizeof(value));return atoi(value)!=0;}
void DsUi_shutdown(void){Free(&heart);Free(&fill);Free(&icons);Free(&wand);Free(&photo);Free(&loadingImage);Free(&spellRing);Free(&wandPrompt);loaded=0;wandPromptId=0;}
void DsUi_drawLoading(Canvas *cv,int mapId){
    int imageId=mapId>=6000&&mapId<=6011?192+(mapId-6000):70;
    if(!loadingImage.bitmap)DsUi_loadShapeImage(imageId,&loadingImage);
    if(loadingImage.bitmap)Canvas_drawImage(cv,&loadingImage,cv->viewCenterX,cv->viewCenterY,0x30,0);
}
void DsUi_drawSpellRing(Canvas *cv){
    if(!spellRing.bitmap)DsUi_loadShapeImage(315,&spellRing);
    if(spellRing.bitmap)Canvas_drawImage(cv,&spellRing,cv->viewCenterX,cv->viewCenterY,0x30,0);
}
void DsHud_draw(Hud *hud){
    Canvas *cv=hud->canvas;Player *pl=hud->player;
    int right=cv->originX+cv->viewW,bottom=cv->originY+cv->viewH;
    int hp=CombatEntity_getHealth(&pl->ce),maxHp=CombatEntity_getMaxHealth(&pl->ce),height;
    char text[32];
    if(!loaded){Load(&heart,0x25f,0);Load(&fill,0x25e,0);Load(&icons,0x25a,0);Load(&wand,0x25d,0);loaded=1;}
    if(!heart.bitmap||!fill.bitmap||!icons.bitmap){Hud_drawStatusBar(hud);return;}
    height=maxHp>0?hp*32/maxHp:0;if(height<0)height=0;if(height>32)height=32;
    /* DS top screen: HP at bottom right, armour immediately to its left. */
    if(height)Canvas_drawRegion(cv,&fill,0,32-height,32,height,0,right-34,bottom-8-height,0,0,NULL);
    Canvas_drawImage(cv,&heart,right-34,bottom-40,0,0);
    App_snprintf(text,sizeof(text),"%d",hp);
    Canvas_drawStringRange(cv,text,right-18,bottom-27,0x30,0,-1,0);
    Canvas_drawRegion(cv,&icons,0,0,14,20,0,right-65,bottom-36,0,0,NULL);
    App_snprintf(text,sizeof(text),"%d",(unsigned short)pl->ce.armor);
    Canvas_drawStringRange(cv,text,right-58,bottom-20,0x30,0,-1,0);
    if(pl->weapons){
        int ammo=hud->app->combat->weapons[pl->ce.weapon].ammoType;
        if(ammo>0&&ammo<5){App_snprintf(text,sizeof(text),"%d",pl->ammo[ammo]);
            Canvas_drawStringRange(cv,text,right-18,bottom-5,0x30,0,-1,0);}
    }
    if((pl->weapons&1)&&wand.bitmap)Canvas_drawImage(cv,&wand,cv->originX,bottom-40,0,0);
    /* The DS shows its localized USE prompt while the wand has energy. IMAG332 is German;
     * IMAG333 is the English prompt used by the other shipped language builds. */
    if((pl->weapons&1)&&pl->ammo[1]){
        char language[16];int promptId;
        trap_Cvar_VariableStringBuffer("cl_language",language,sizeof(language));
        promptId=(language[0]=='d'&&language[1]=='e')?332:333;
        if(promptId!=wandPromptId){Free(&wandPrompt);DsUi_loadShapeImage(promptId,&wandPrompt);wandPromptId=promptId;}
        if(wandPrompt.bitmap)Canvas_drawImage(cv,&wandPrompt,cv->originX+40,bottom-25,0x20,0);
    }
    Hud_drawSpeechBubble(hud);
}
void DsGallery_open(int index){
    if(!DsGallery_unlocked(index))return;galleryIndex=index;Free(&photo);Load(&photo,galleryKeys[index],1);
}
void DsGallery_draw(MenuSystem *ms){
    Canvas *cv=ms->canvas;char label[48];
    IDISPLAY_ClearScreen(MAKE_RGB(0,0,0));
    if(photo.bitmap)Canvas_drawImage(cv,&photo,cv->viewCenterX,(cv->originY+cv->viewH)/2,0x30,0);
    else Canvas_drawStringRange(cv,"DS image unavailable",cv->viewCenterX,cv->viewH/2,0x30,0,-1,0);
    App_snprintf(label,sizeof(label),"%s (%d/15)",DsGallery_title(galleryIndex),galleryIndex+1);
    Canvas_drawStringRange(cv,label,cv->viewCenterX,cv->viewH-16,0x10,0,-1,0);
}
