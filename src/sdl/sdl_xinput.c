/* Native Windows XInput path. SDL remains the fallback for other controllers. */
#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"
#include "../client/keycodes.h"
#include "sdl_xinput.h"
#include "sdl_gamepad.h"
#define ARRAY_LEN(a) (sizeof(a)/sizeof((a)[0]))
#ifdef _WIN32
#include <windows.h>
#include <Xinput.h>

static HMODULE xiLibrary;
static DWORD (WINAPI *xiGetState)(DWORD, XINPUT_STATE *);
static int xiSlot = -1, xiNextScan;
static qboolean xiTried;
static unsigned xiHeld;
static cvar_t *xiEnabled, *xiNumber;
/* Buttons have the same JOY numbers as SDL_GameController. */
static const WORD xiButtons[] = { XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B,
    XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y, XINPUT_GAMEPAD_LEFT_SHOULDER,
    XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START,
    XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB };
static const int xiKeys[] = { K_JOY1,K_JOY2,K_JOY3,K_JOY4,K_JOY5,
    K_JOY6,K_JOY7,K_JOY8,K_JOY9,K_JOY10,
    K_LEFTARROW,K_RIGHTARROW,K_UPARROW,K_DOWNARROW,K_JOY21,K_JOY23 };

static void IN_XInputKeys(unsigned held) {
    unsigned changed = held ^ xiHeld;
    int i;
    for (i=0;i<ARRAY_LEN(xiKeys);i++) if(changed & (1u<<i))
        Com_QueueEvent(0,SE_KEY,xiKeys[i],(held & (1u<<i)) != 0,0,NULL);
    xiHeld=held;
}

static void IN_XInputState(const XINPUT_GAMEPAD *pad, float deadzone) {
    unsigned held=0;
    int i, dead;
    qboolean freeMove=CL_FreePlayActive();
    if(deadzone<0.05f)deadzone=0.05f;
    if(deadzone>0.95f)deadzone=0.95f;
    dead=(int)(deadzone*32767);
    IN_GamepadSetAxes(IN_GamepadAxis(pad->sThumbLX/32767.0f,deadzone),
        IN_GamepadAxis(pad->sThumbLY/32767.0f,deadzone),
        IN_GamepadAxis(pad->sThumbRX/32767.0f,deadzone),
        IN_GamepadAxis(-pad->sThumbRY/32767.0f,deadzone));
    for(i=0;i<ARRAY_LEN(xiButtons);i++) if(pad->wButtons & xiButtons[i]) held|=1u<<i;
    /* D-pad and stick share direction state, so releasing one cannot cancel the other. */
    if((!freeMove && pad->sThumbLX < -dead) || (pad->wButtons & XINPUT_GAMEPAD_DPAD_LEFT))held|=1u<<10;
    if((!freeMove && pad->sThumbLX > dead) || (pad->wButtons & XINPUT_GAMEPAD_DPAD_RIGHT))held|=1u<<11;
    if((!freeMove && pad->sThumbLY > dead) || (pad->wButtons & XINPUT_GAMEPAD_DPAD_UP))held|=1u<<12;
    if((!freeMove && pad->sThumbLY < -dead) || (pad->wButtons & XINPUT_GAMEPAD_DPAD_DOWN))held|=1u<<13;
    if(pad->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)held|=1u<<14;
    if(pad->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD)held|=1u<<15;
    IN_XInputKeys(held);
}

qboolean IN_XInputFrame(qboolean enabled, float deadzone, void (*activate)(void)) {
    XINPUT_STATE state;
    int i, now, selected;
    if(!xiEnabled) {
        xiEnabled=Cvar_Get("in_xinput","1",CVAR_ARCHIVE);
        xiNumber=Cvar_Get("in_xinputNo","-1",CVAR_ARCHIVE);
    }
    if(!enabled || !xiEnabled->integer) {
        IN_GamepadSetAxes(0,0,0,0);
        IN_XInputKeys(0);xiSlot=-1;xiNextScan=0;return qfalse;
    }
    if(!xiTried) {
        static const char *names[]={"xinput1_4.dll","xinput1_3.dll","xinput9_1_0.dll"};
        xiTried=qtrue;
        for(i=0;i<ARRAY_LEN(names);i++) {
            xiLibrary=LoadLibraryA(names[i]);
            if(xiLibrary) {
                xiGetState=(DWORD (WINAPI *)(DWORD,XINPUT_STATE *))GetProcAddress(xiLibrary,"XInputGetState");
                if(xiGetState)break;
                FreeLibrary(xiLibrary);xiLibrary=NULL;
            }
        }
    }
    if(!xiGetState)return qfalse;
    now=Sys_Milliseconds();
    selected=xiNumber->integer;
    if(xiSlot>=0 && (selected<0 || selected==xiSlot) && xiGetState(xiSlot,&state)==ERROR_SUCCESS) {
        IN_XInputState(&state.Gamepad,deadzone);return qtrue;
    }
    if(xiSlot>=0) {
        Com_Printf("XInput controller %d disconnected\n",xiSlot);
        IN_GamepadSetAxes(0,0,0,0);
        IN_XInputKeys(0);xiSlot=-1;xiNextScan=0;
    }
    if(now<xiNextScan)return qfalse;
    xiNextScan=now+500;
    for(i=0;i<XUSER_MAX_COUNT;i++) {
        if(selected>=0 && selected!=i)continue;
        if(xiGetState(i,&state)!=ERROR_SUCCESS)continue;
        xiSlot=i;Com_Printf("XInput controller %d connected (native Windows input)\n",i);
        if(activate)activate();
        IN_XInputState(&state.Gamepad,deadzone);return qtrue;
    }
    return qfalse;
}

void IN_XInputShutdown(void) {
    IN_GamepadSetAxes(0,0,0,0);
    IN_XInputKeys(0);xiSlot=-1;xiNextScan=0;
    if(xiLibrary)FreeLibrary(xiLibrary);
    xiLibrary=NULL;xiGetState=NULL;xiTried=qfalse;
}
#else
qboolean IN_XInputFrame(qboolean enabled,float deadzone,void (*activate)(void)) { (void)enabled;(void)deadzone;(void)activate;return qfalse; }
void IN_XInputShutdown(void) {}
#endif
