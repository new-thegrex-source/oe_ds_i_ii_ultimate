#ifndef OEDS_UI_H
#define OEDS_UI_H
struct Hud;
struct MenuSystem;
struct Canvas;
struct Image;
int DsHud_style(void);
void DsHud_draw(struct Hud *hud);
void DsUi_shutdown(void);
int DsUi_loadShapeImage(int imageId, struct Image *image);
void DsUi_freeImage(struct Image *image);
void DsUi_drawLoading(struct Canvas *canvas, int mapId);
void DsUi_drawSpellRing(struct Canvas *canvas);
void DsGallery_open(int index);
int DsGallery_unlocked(int index);
void DsGallery_found(int index);
const char *DsGallery_title(int index);
void DsGallery_draw(struct MenuSystem *ms);
#define DS_HUD_MENU 180
#define DS_GALLERY_MENU 181
#define DS_GALLERY_VIEW 182
#define DS_VIDEO_TITLE_MENU 80
#define DS_VIDEO_GAME_MENU 183
#endif
