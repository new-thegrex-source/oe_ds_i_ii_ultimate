/* Platform adapter for the two upstream C++ applets. */
#include <SDL.h>
#include <cstdint>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "SDLGL.h"
#include "App.h"
#include "CAppContainer.h"
#include "Canvas.h"
#include "Game.h"
#include "Render.h"
#include "Input.h"
#include "Sound.h"
#include "TGLVert.h"
#include "ZipFile.h"

extern "C" {
#include "oe_vm.h"
#include "oe_rpg_walk.h"
}

namespace {
constexpr int width = Applet::IOS_WIDTH;
constexpr int height = Applet::IOS_HEIGHT;
constexpr int frameMs = 15;
constexpr int capacity = 64 * 1024 * 1024;
bool useTinyGL = true;
oeHwScene_t rpgScene;
std::vector<oeHwQuad_t> rpgQuads;
short rpgFlatTiles[2048];
bool rpgSceneReady;
bool rpgUploadedTextures[OE_HW_MAX_TEXTURES];
int rpgMouseYaw64;
oeRpgWalk_t walk;
int walkFacing;
int turnDeadline;
bool timedStep;

int WalkStep(void *context, int x, int y)
{
    auto *cv = static_cast<Canvas *>(context);
    const int oldX = cv->destX, oldY = cv->destY;
    cv->attemptMove(x, y);
    if (cv->state != Canvas::ST_PLAYING)
        return -1;
    if (oldX == cv->destX && oldY == cv->destY)
        return 0;
    if (cv->destX != x || cv->destY != y)
        return -1;
    cv->viewX = x;
    cv->viewY = y;
    cv->finishMovement();
    return cv->state == Canvas::ST_PLAYING && cv->destX == x && cv->destY == y ? 1 : -1;
}
int rpgMousePitch;
std::unique_ptr<SDLGL> video;
std::unique_ptr<ZipFile> archive;
SDL_GLContext gameContext;
std::vector<uint8_t> readback;
std::vector<unsigned short> screen;
int previousTick;
bool ready;

class ScopedContext {
    SDL_Window *window = SDL_GL_GetCurrentWindow();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
public:
    ScopedContext() = default;
    ScopedContext(const ScopedContext &) = delete;
    ~ScopedContext() { SDL_GL_MakeCurrent(window, context); }
};

int KeyAction(int key)
{
    switch (key) {
    case 0xE021: return AVK_0 | AVK_MENU_NUMBER;
    case 0xE022: return AVK_1 | AVK_MENU_NUMBER;
    case 0xE023: return AVK_2 | AVK_MENU_NUMBER;
    case 0xE024: return AVK_3 | AVK_MENU_NUMBER;
    case 0xE025: return AVK_4 | AVK_MENU_NUMBER;
    case 0xE026: return AVK_5 | AVK_MENU_NUMBER;
    case 0xE027: return AVK_6 | AVK_MENU_NUMBER;
    case 0xE028: return AVK_7 | AVK_MENU_NUMBER;
    case 0xE029: return AVK_8 | AVK_MENU_NUMBER;
    case 0xE02A: return AVK_9 | AVK_MENU_NUMBER;
    case 0xE02B: return AVK_PREVWEAPON;
    case 0xE02C: return AVK_NEXTWEAPON;
    case 0xE030: return AVK_MENUOPEN | AVK_MENU_OPEN;
    case 0xE031: return AVK_UP | AVK_MENU_UP;
    case 0xE032: return AVK_DOWN | AVK_MENU_DOWN;
    case 0xE033: return AVK_LEFT | AVK_MENU_PAGE_UP;
    case 0xE034: return AVK_RIGHT | AVK_MENU_PAGE_DOWN;
    case 0xE035: return AVK_SELECT | AVK_MENU_SELECT;
    case 0xE036: return AVK_MENUOPEN | AVK_MENU_OPEN;
    case 0xE037: return AVK_AUTOMAP;
    default: return AVK_UNDEFINED;
    }
}
}

extern "C" void OeRpgCaptureBegin(int x, int y, int z, int angle, int vx, int vy, int w, int h)
{
    if (useTinyGL || vx < 0 || vy < 0 || w <= 0 || h <= 0 ||
        vx + w > width || vy + h > height)
        return;
    std::memset(&rpgScene, 0, sizeof(rpgScene));
    /* BREW vertices use 128 units per map tile; the renderer's world uses 64. */
    rpgScene.viewX = x * 32768;
    rpgScene.viewY = y * 32768;
    rpgScene.viewZ = z * 32768;
    rpgScene.angle = angle & 1023;
    rpgScene.rect[0] = vx;
    rpgScene.rect[1] = vy;
    rpgScene.rect[2] = w;
    rpgScene.rect[3] = h;
    rpgScene.screenPitch = width;
    rpgScene.fade = 255;
    rpgQuads.clear();
    rpgSceneReady = true;
}

extern "C" int OeRpgStepCostsTurn(void)
{
    return !timedStep;
}

extern "C" int OeRpgWalkView(int *x, int *y, int *angle)
{
    auto *cv = CAppContainer::getInstance()->app->canvas;
    if (!walk.valid || cv->state != Canvas::ST_PLAYING || cv->isZoomedIn ||
        *x != walk.tileX * 16 + 8 || *y != walk.tileY * 16 + 8 ||
        cv->destX != walk.tileX || cv->destY != walk.tileY)
        return 0;
    *x = static_cast<int>(walk.x * 16) + 8;
    *y = static_cast<int>(walk.y * 16) + 8;
    *angle = rpgMouseYaw64 >> 6;
    return 1;
}

extern "C" int OeRpgLookPitch(void)
{
    return useTinyGL ? rpgMousePitch : 0;
}

extern "C" void OeRpgCaptureTexture(int texture, int width, int height, int dataSize, int paletteSize,
                                     const uint8_t *pixels, const uint16_t *palette,
                                     int transparent)
{
    if (useTinyGL || texture <= 0 || texture >= OE_HW_MAX_TEXTURES ||
        rpgUploadedTextures[texture] || width <= 0 || height <= 0 ||
        width > 512 || height > 512 || dataSize < width * height || !pixels || !palette || paletteSize <= 0)
        return;
    oeHwTexture_t desc{};
    desc.id = texture;
    desc.format = OE_HWTEX_ROWS8;
    desc.width = width;
    desc.height = height;
    desc.flags = OE_HWTEX_REPEAT;
    std::vector<uint8_t> mask(static_cast<size_t>(width) * height);
    for (size_t i = 0; i < mask.size(); ++i)
        mask[i] = pixels[i] != transparent;
    uint16_t paletteCopy[256] = {};
    std::memcpy(paletteCopy, palette,
                static_cast<size_t>(paletteSize < 256 ? paletteSize : 256) * sizeof(paletteCopy[0]));
    trap_HwTexture(&desc, pixels, mask.data(), paletteCopy);
    rpgUploadedTextures[texture] = true;
}

extern "C" void OeRpgCapturePolygon(int texture, const TGLVert *verts, int count)
{
    if (useTinyGL || texture <= 0 || !verts || count < 3 || count > 20)
        return;
    for (int i = 1; i + 1 < count && rpgQuads.size() < OE_HW_MAX_QUADS; ++i) {
        oeHwQuad_t quad{};
        quad.tex = texture;
        quad.blend = OE_HWB_OPAQUE;
        quad.alpha = 255;
        /* The world-to-Q3 conversion flips Y, so reverse the triangle winding. */
        const TGLVert *corners[4] = { &verts[0], &verts[i + 1], &verts[i], &verts[i] };
        for (int j = 0; j < 4; ++j) {
            quad.xyz[j][0] = corners[j]->x * 32768;
            quad.xyz[j][1] = corners[j]->y * 32768;
            quad.xyz[j][2] = corners[j]->z * 32768;
            quad.st[j][0] = corners[j]->s * 64;
            quad.st[j][1] = corners[j]->t * 64;
        }
        rpgQuads.push_back(quad);
    }
}

extern "C" int OeRpgCaptureTinyGLActive(void)
{
    return useTinyGL ? 1 : 0;
}

extern "C" void OeRpgCaptureSubmit(const unsigned short *pixels)
{
    if (useTinyGL || !rpgSceneReady || !pixels)
        return;
    rpgScene.numQuads = static_cast<int>(rpgQuads.size());
    trap_HwScene(&rpgScene, rpgQuads.data(), rpgFlatTiles,
                 pixels + rpgScene.rect[1] * width + rpgScene.rect[0]);
}

const char *dir = "saves";
SDLResVidModes sdlResVideoModes[18] = {
    {480, 320}, {640, 480}, {720, 400}, {720, 480}, {720, 576}, {800, 600},
    {832, 624}, {960, 640}, {1024, 768}, {1152, 864}, {1152, 872}, {1280, 720},
    {1280, 800}, {1280, 1024}, {1440, 900}, {1600, 1000}, {1680, 1050}, {1920, 1080}
};

// The client has already selected and opened a user-supplied IPA.
ZipFile::ZipFile() : file(nullptr), entry_count(0), entry(nullptr), page_count(0), page(nullptr) {}
ZipFile::~ZipFile() = default;
void ZipFile::closeZipFile() {}

uint8_t *ZipFile::readZipFileEntry(const char *name, int *size)
{
    const char *path = std::strstr(name, "/Packages/");
    path = path ? path + sizeof("/Packages/") - 1 : name;
    *size = trap_DoomAssetSize(path);
    if (*size <= 0 || *size > capacity)
        throw std::runtime_error(std::string("Missing IPA resource: ") + path);
    auto *data = static_cast<uint8_t *>(std::malloc(*size));
    if (!data)
        throw std::bad_alloc();
    if (trap_DoomAssetRead(path, 0, data, *size) != *size) {
        std::free(data);
        throw std::runtime_error(std::string("Could not read IPA resource: ") + path);
    }
    return data;
}

SDLGL::SDLGL() : initialized(false), glcontext(nullptr), window(nullptr), resolutionIndex(0),
    oldResolutionIndex(0), winVidWidth(width), winVidHeight(height), vidWidth(width), vidHeight(height),
    windowMode(0), oldWindowMode(0), vSync(false), oldVSync(false) {}

SDLGL::~SDLGL()
{
    if (glcontext)
        SDL_GL_DeleteContext(glcontext);
    if (window)
        SDL_DestroyWindow(window);
}

bool SDLGL::Initialize()
{
    // Compatibility surface for the upstream GLES code. The player sees the
    // client's window, and the client's context is restored before presenting.
    int savedProfile = 0, savedMajor = 0, savedMinor = 0, savedShare = 0, savedFlags = 0;
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &savedProfile);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &savedMajor);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &savedMinor);
    SDL_GL_GetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, &savedShare);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_FLAGS, &savedFlags);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    window = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                              width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (window)
        glcontext = SDL_GL_CreateContext(window);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, savedProfile);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, savedMajor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, savedMinor);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, savedShare);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, savedFlags);
    if (!glcontext)
        return false;
    SDL_GL_SetSwapInterval(0);
    initialized = true;
    return true;
}

void SDLGL::Error(const char *fmt, ...)
{
    char message[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    throw std::runtime_error(message);
}

void SDLGL::transformCoord2f(float *, float *) {}
void SDLGL::centerMouse(int, int) {}
void SDLGL::updateWinVid(int, int) {}
void SDLGL::updateVideo() {}
void SDLGL::restore() {}

namespace {
void Stop()
{
    ready = false;
    auto *container = CAppContainer::getInstance();
    if (video && gameContext) {
        ScopedContext engineContext;
        SDL_GL_MakeCurrent(video->window, gameContext);
        if (container->app) {
            delete container->app->sound;
            delete container->app;
            container->app = nullptr;
        }
    }
    container->sdlGL = nullptr;
    container->zipFile = nullptr;
    gameContext = nullptr;
    video.reset();
    archive.reset();
    readback.clear();
    screen.clear();
}

int Start()
{
    ScopedContext engineContext;
    std::memset(rpgUploadedTextures, 0, sizeof(rpgUploadedTextures));
    std::memset(rpgFlatTiles, 0, sizeof(rpgFlatTiles));
    rpgSceneReady = false;
    walk.valid = turnDeadline = 0;
    rpgMouseYaw64 = 0;
    rpgMousePitch = 0;
    video = std::make_unique<SDLGL>();
    if (!video->Initialize())
        throw std::runtime_error(SDL_GetError());
    gameContext = SDL_GL_GetCurrentContext();
    archive = std::make_unique<ZipFile>();
    auto *container = CAppContainer::getInstance();
    container->sdlGL = video.get();
    container->zipFile = archive.get();
    container->app = new Applet();
    if (!container->app->startup())
        throw std::runtime_error("Applet startup failed");
    container->app->game->hasSeenIntro = true;
    readback.resize(width * height * 3);
    screen.resize(width * height);
    previousTick = trap_Milliseconds();
    ready = true;
    return 0;
}

int Frame()
{
    if (!ready)
        return 1;
    auto *container = CAppContainer::getInstance();
    auto *app = container->app;
    {
        ScopedContext engineContext;
        if (SDL_GL_MakeCurrent(video->window, gameContext) != 0)
            throw std::runtime_error(SDL_GetError());
        glViewport(0, 0, width, height);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_ALPHA_TEST);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, width, height, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        const int now = trap_Milliseconds();
        const int elapsed = now - previousTick;
        previousTick = now;
        auto *cv = app ? app->canvas : nullptr;
        if (cv && cv->state == Canvas::ST_PLAYING) {
            oeFreeMove_t move{};
            const int mode = trap_FreeMove(&move);
            if (mode > OE_MOVE_TURNS && !cv->isZoomedIn && !cv->renderOnly &&
                !cv->knockbackDist && cv->viewX == cv->destX &&
                cv->viewY == cv->destY && cv->viewAngle == cv->destAngle) {
                if (!walk.valid || cv->destAngle != walkFacing ||
                    walk.tileX != cv->destX || walk.tileY != cv->destY)
                    rpgMouseYaw64 = (cv->destAngle & 1023) << 6;
                rpgMouseYaw64 = (rpgMouseYaw64 + move.yaw) & 0xffff;
                rpgMousePitch = move.pitch;
                const int angle = rpgMouseYaw64 >> 6;
                walkFacing = (angle + 128) & 768;
                if (cv->destAngle != walkFacing) {
                    cv->viewAngle = cv->destAngle = walkFacing;
                    cv->finishRotation(false);
                }
                const bool busy = cv->numEvents || app->game->monstersTurn ||
                    app->game->activeSprites || app->game->animatingEffects;
                if (busy)
                    move.forward = move.side = 0;
                timedStep = mode == OE_MOVE_TIMER;
                if (cv->state == Canvas::ST_PLAYING)
                    OE_RpgWalk(&walk, &move, cv->destX, cv->destY,
                        app->render->sinTable[angle], app->render->sinTable[(angle + 256) & 1023],
                        elapsed > 0 ? elapsed : 0, WalkStep, cv);
                timedStep = false;
                if (mode != OE_MOVE_TIMER || busy || !walk.valid) {
                    turnDeadline = 0;
                } else if (!turnDeadline) {
                    turnDeadline = now + move.turnMs;
                } else if (now >= turnDeadline && !app->game->monstersTurn) {
                    app->game->touchTile(cv->destX, cv->destY, false);
                    app->game->advanceTurn();
                    turnDeadline = now + move.turnMs;
                }
            } else {
                walk.valid = 0;
                rpgMousePitch = turnDeadline = 0;
            }
        } else {
            walk.valid = 0;
            rpgMousePitch = turnDeadline = 0;
        }
        rpgSceneReady = false;
        container->DoLoop(elapsed < 0 ? frameMs : elapsed > 125 ? 125 : elapsed);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, readback.data());
    }
    for (int y = 0; y < height; ++y) {
        const auto *src = readback.data() + (height - 1 - y) * width * 3;
        auto *dst = screen.data() + y * width;
        for (int x = 0; x < width; ++x, src += 3)
            dst[x] = static_cast<unsigned short>((src[0] >> 3) << 11 | (src[1] >> 2) << 5 | (src[2] >> 3));
    }
    OeRpgCaptureSubmit(screen.data());
    trap_ScreenUpdate(screen.data(), width, height, width);
    return container->app->closeApplet;
}

int Event(int event, int key)
{
    if (!ready)
        return 0;
    auto *app = CAppContainer::getInstance()->app;
    if (event == 2 || event == 3) {
        if (event == 2) app->sound->openAL_Suspend();
        else app->sound->openAL_Resume();
        return 1;
    }
    if (event != 0x100)
        return 0;
    const int action = KeyAction(key);
    if (action == AVK_UNDEFINED)
        return 0;
    ScopedContext engineContext;
    if (SDL_GL_MakeCurrent(video->window, gameContext) != 0)
        throw std::runtime_error(SDL_GetError());
#ifdef OE_RPG_DOOM2
    app->canvas->addEvents(action);
#else
    app->canvas->keyPressed(action);
#endif
    return 1;
}
}

extern "C" __declspec(dllexport) intptr_t vmMain(int command, int arg0, int arg1, int, int,
                                                 int, int, int, int, int, int, int, int)
{
    try {
        if (command == OE_GAME_VIDEO_RESTART) {
            useTinyGL = arg0 != 0;
            std::memset(rpgUploadedTextures, 0, sizeof(rpgUploadedTextures));
            rpgSceneReady = false;
            return 0;
        }
        if (command == OE_GAME_INFO && arg0 == OE_INFO_RPG_COMPAT_SCREEN) {
            char value[16] = "1";
            trap_Cvar_VariableStringBuffer("d2wolf_useTinyGL", value, sizeof(value));
            useTinyGL = std::atoi(value) != 0;
            return useTinyGL ? 1 : 0;
        }
        switch (command) {
        case OE_GAME_INIT: return arg0 == OE_GAME_API_VERSION ? Start() : -1;
        case OE_GAME_SHUTDOWN: Stop(); return 0;
        case OE_GAME_TICK: return Frame();
        case OE_GAME_EVENT: return Event(arg0, arg1);
        case OE_GAME_CONSOLE_COMMAND: return 0;
        case OE_GAME_INFO:
            switch (arg0) {
            case OE_INFO_SCREEN_WIDTH: return width;
            case OE_INFO_SCREEN_HEIGHT: return height;
            case OE_INFO_TICK_MS:
            case OE_INFO_FAST_TICK_MS: return frameMs;
            case OE_INFO_PAUSE_SOUND_ON_SUSPEND: return 1;
            case OE_INFO_RPG_COMPAT_SCREEN: return useTinyGL ? 1 : 0;
            }
        }
    } catch (const std::exception &error) {
        const std::string message = std::string(OE_RPG_GAME_DIR) + ": " + error.what() + "\n";
        trap_Print(message.c_str());
        if (command == OE_GAME_INIT) {
            Stop();
            return -1;
        }
        return command == OE_GAME_TICK ? 1 : 0;
    }
    return -1;
}
