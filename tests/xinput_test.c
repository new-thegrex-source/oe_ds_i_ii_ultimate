#include "../src/sdl/sdl_xinput.c"
#undef NDEBUG
#include <assert.h>
static cvar_t enabledVar,numberVar;
static int now, connected=-1, downs[256], activations;
static XINPUT_STATE pad;
static qboolean freeMove;
qboolean CL_FreePlayActive(void) { return freeMove; }
cvar_t *Cvar_Get(const char *name,const char *value,int flags) {
    if(!strcmp(name,"in_xinput")){enabledVar.integer=1;return &enabledVar;}
    numberVar.integer=-1;return &numberVar;
}
void QDECL Com_Printf(const char *fmt,...) { (void)fmt; }
int Sys_Milliseconds(void) { return now; }
void Com_QueueEvent(int time,sysEventType_t type,int key,int down,int len,void *p) {
    assert(type==SE_KEY);assert(key>=0 && key<256);downs[key]=down;
}
static DWORD WINAPI poll(DWORD slot,XINPUT_STATE *state) {
    if((int)slot!=connected)return ERROR_DEVICE_NOT_CONNECTED;
    *state=pad;return ERROR_SUCCESS;
}
static void activate(void) { activations++; }
int main(void) {
    xiTried=qtrue;xiGetState=poll;
    assert(!IN_XInputFrame(qtrue,0.2f,activate));
    connected=2;now=500;pad.Gamepad.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_DPAD_UP;
    assert(IN_XInputFrame(qtrue,0.2f,activate));assert(activations==1);
    assert(downs[K_JOY1] && downs[K_UPARROW]);
    pad.Gamepad.sThumbLY=20000;pad.Gamepad.wButtons=0;
    IN_XInputFrame(qtrue,0.2f,activate);assert(!downs[K_JOY1] && downs[K_UPARROW]);
    pad.Gamepad.sThumbLY=0;pad.Gamepad.bRightTrigger=200;
    IN_XInputFrame(qtrue,0.2f,activate);assert(!downs[K_UPARROW] && downs[K_JOY23]);
    connected=-1;now=1000;IN_XInputFrame(qtrue,0.2f,activate);assert(!downs[K_JOY23]);
    connected=0;now=1500;pad.Gamepad.wButtons=XINPUT_GAMEPAD_B;
    assert(IN_XInputFrame(qtrue,0.2f,activate));assert(downs[K_JOY2] && activations==2);
    IN_XInputFrame(qfalse,0.2f,activate);assert(!downs[K_JOY2] && !downs[K_JOY23]);
    freeMove=qtrue;connected=0;pad.Gamepad.wButtons=0;pad.Gamepad.bRightTrigger=0;
    pad.Gamepad.sThumbLX=32767;pad.Gamepad.sThumbLY=32767;
    pad.Gamepad.sThumbRX=-32768;pad.Gamepad.sThumbRY=32767;
    assert(IN_XInputFrame(qtrue,0.2f,activate));
    {
        float axes[4];IN_GamepadGetAxes(axes);
        assert(axes[0]==1 && axes[1]==1 && axes[2]==-1 && axes[3]==-1);
        assert(!downs[K_RIGHTARROW] && !downs[K_UPARROW]);
    }
    IN_XInputFrame(qfalse,0.2f,activate);
    { float axes[4];IN_GamepadGetAxes(axes);assert(axes[0]==0 && axes[1]==0); }
    IN_XInputShutdown();puts("XInput connect/buttons/directions/triggers/disconnect: PASS");
    return 0;
}
