#include "module.h"
#include "../api/cg_public.h"
static gameState_t modGameState;
static snapshot_t modSnapshot;
static int modLastSnapshot = -1;
MOD_EXPORT intptr_t vmMain(int command,int a,int b,int c,int d,int e,int f,
                          int g,int h,int i,int j,int k,int l) {
    switch(command) {
    case CG_INIT:
        modLastSnapshot=-1;
        trap_GetGameState(&modGameState);
        trap_Print(MOD_NAME ": cgame initialized; network gamestate received\n");
        return 0;
    case CG_SHUTDOWN:trap_Print(MOD_NAME ": cgame shutdown\n");return 0;
    case CG_DRAW_ACTIVE_FRAME:
        {
            int messageNum=-1, serverTime=0;
            trap_GetCurrentSnapshotNumber(&messageNum,&serverTime);
            if(messageNum>=0 && messageNum!=modLastSnapshot &&
               trap_GetSnapshot(messageNum,&modSnapshot)) {
                modLastSnapshot=messageNum;
                if(messageNum==0)
                    trap_Print(MOD_NAME ": first server snapshot reached cgame\n");
            }
        return 0;
        }
    }
    return 0;
}
