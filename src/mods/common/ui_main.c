#include "module.h"
#include "../api/ui_public.h"
MOD_EXPORT intptr_t vmMain(int command,int a,int b,int c,int d,int e,int f,
                          int g,int h,int i,int j,int k,int l) {
    switch(command) {
    case UI_GETAPIVERSION:return UI_API_VERSION;
    case UI_INIT:trap_Print(MOD_NAME ": ui initialized (menus pending)\n");return 0;
    case UI_SHUTDOWN:trap_Print(MOD_NAME ": ui shutdown\n");return 0;
    case UI_IS_FULLSCREEN:return 0;
    case UI_REFRESH:return 0;
    }
    return 0;
}
