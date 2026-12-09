/* Client lifecycle bridge for the restored id Tech 3 server. */
#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"
#include "oe_local.h"

cvar_t *cl_shownet;

qboolean Com_IsCoopGame(void) {
    const char *dir=Cvar_VariableString("fs_game");
    return !Q_stricmp(dir, "oe") || !Q_stricmp(dir, "oe2") || !Q_stricmp(dir, "oeds");
}

qboolean Com_IsNetworkMod(void) {
    return !Q_stricmp(Cvar_VariableString("fs_game"),"oemp") ||
        (Com_IsCoopGame() && Cvar_VariableIntegerValue("oe_coop"));
}

const char *Com_CoopModuleName(const char *module) {
    return Com_IsCoopGame() ? va("%s_coop_%s", module, Cvar_VariableString("fs_game")) : module;
}

void CL_MapLoading(void) {
    Com_Printf("Loading server map (network client presentation is not implemented yet).\n");
}

void CL_ShutdownAll(void) {
    CL_ModStop();
    CL_UIStop();
    OE_StopGame();
    CL_HwReset();
}

void CL_Disconnect(qboolean showMainMenu) {
	CL_NetworkDisconnect("client disconnect");
    CL_ShutdownAll();
    (void)showMainMenu;
}
