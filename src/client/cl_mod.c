/* Host for the new mods' standard id Tech 3 module ABI and network snapshots. */
#include "client.h"
#include "../mods/api/cg_public.h"
#include "../mods/api/ui_public.h"
static vm_t *modUi,*modCgame;
void CL_ModError(void) {
    VM_Forced_Unload_Start();
    if(modCgame){VM_Free(modCgame);modCgame=NULL;}
    if(modUi){VM_Free(modUi);modUi=NULL;}
    VM_Forced_Unload_Done();
}
static intptr_t CL_ModSyscalls(intptr_t *args) {
    switch(args[0]) {
    case 0:Com_Printf("%s",(const char *)VMA(1));return 0;
    case 1:Com_Error(ERR_DROP,"%s",(const char *)VMA(1));return 0;
    case 2:return Sys_Milliseconds();
    case CG_SENDCLIENTCOMMAND:
        CL_NetworkSendClientCommand((const char *)VMA(1));return 0;
    case CG_GETGAMESTATE:
        return CL_NetworkGetGameState((void *)VMA(1),sizeof(gameState_t));
    case CG_GETCURRENTSNAPSHOTNUMBER:
        CL_NetworkGetCurrentSnapshotNumber((int *)VMA(1),(int *)VMA(2));return 0;
    case CG_GETSNAPSHOT:
        return CL_NetworkGetSnapshot((int)args[1],(void *)VMA(2),sizeof(snapshot_t));
    default:Com_Error(ERR_DROP,"Mod bootstrap: syscall %d is not implemented",(int)args[0]);return 0;
    }
}
void CL_ModStop(void) {
    if(modCgame){VM_Call(modCgame,CG_SHUTDOWN);VM_Free(modCgame);modCgame=NULL;}
    if(modUi){VM_Call(modUi,UI_SHUTDOWN);VM_Free(modUi);modUi=NULL;}
}
static void CL_ModCgameTest_f(void) {
    if(!Com_IsNetworkMod())return;
    CL_ModCgameStart(0, 0);
}
void CL_ModCgameStart(int clientNum,int serverCommandSequence) {
    if(!Com_IsNetworkMod() || modCgame)return;
    modCgame=VM_Create(Com_CoopModuleName("cgame"),
        CL_ModSyscalls,Cvar_VariableIntegerValue("vm_cgame"));
    if(!modCgame){Com_Error(ERR_DROP,"Missing cgame module");return;}
    VM_Call(modCgame,CG_INIT,0,serverCommandSequence,clientNum);
    VM_Call(modCgame,CG_DRAW_ACTIVE_FRAME,cls.realtime,0,0);
}
void CL_ModCgameFrame(int serverTime) {
    if(modCgame && cls.state >= CA_PRIMED)
        VM_Call(modCgame,CG_DRAW_ACTIVE_FRAME,serverTime,0,0);
}
void CL_ModStart(void) {
    CL_ModStop();
    Cmd_AddCommand("mod_cgame_test",CL_ModCgameTest_f);
    modUi=VM_Create(Com_CoopModuleName("ui"),
        CL_ModSyscalls,Cvar_VariableIntegerValue("vm_ui"));
    if(!modUi){Com_Error(ERR_DROP,"Missing mod ui module");return;}
    if(VM_Call(modUi,UI_GETAPIVERSION)!=UI_API_VERSION){Com_Error(ERR_DROP,"Mod ui API mismatch");return;}
    VM_Call(modUi,UI_INIT,0);
    Com_Printf("%s: id Tech 3 mod host; network snapshots are available, world presentation is pending.\n"
        "Use sv_map <BSP> for the game server; mod_cgame_test checks the cgame entry point.\n",
        Cvar_VariableString("fs_game"));
    Key_SetCatcher(KEYCATCH_CONSOLE);
}
