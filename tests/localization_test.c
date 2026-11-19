#include <stdarg.h>
#undef NDEBUG
#include <assert.h>
#include "../src/cgame_common/moddata.c"
static char *fixture;
static int enabled=1;
static unsigned char *readAll(const char *path,int *n) { FILE *f=fopen(path,"rb");unsigned char *p;assert(f);fseek(f,0,SEEK_END);*n=(int)ftell(f);rewind(f);p=malloc(*n+1);assert(p);assert(fread(p,1,*n,f)==*n);fclose(f);p[*n]=0;return p; }
void trap_Error(const char *s) { fprintf(stderr,"%s\n",s);exit(2); }
void trap_Cvar_VariableStringBuffer(const char *n,char *b,int z) { snprintf(b,z,"%d",enabled); }
int trap_GameDataSize(int which) { int n;free(readAll(fixture,&n));return n; }
int trap_GameDataRead(int which,int offset,void *b,int n) { int z;void *p=readAll(fixture,&z);assert(z==n);memcpy(b,p,n);free(p);return n; }
void trap_Cvar_Set(const char *name,const char *value) { if(!strcmp(name,"fs_externalLocalization"))enabled=atoi(value); }
void Oe_print(const char *fmt,...) { (void)fmt; }
int main(int argc,char **argv) {
    int n,m;unsigned char *original,*copy;const char *p;
    assert(argc==3);fixture=argv[1];Loc_Load();assert(locCount>100);
    original=readAll(argv[2],&n);copy=malloc(n);memcpy(copy,original,n);m=n;
    Loc_Resource(1002,&copy,&m);assert(n==m && !memcmp(copy,original,n));free(copy);
    p="{\"strings\":{\"strings.0.0\":\"A longer replacement test!\",\"bar.text.5114\":\"Intro\\nTest\",\"mod.00000001\":\"Changed\"}}";
    Loc_Clear();assert(locObject(&p,0,0));assert(!strcmp(ModData_str(&g_mod,1),"Changed"));
    copy=malloc(n);memcpy(copy,original,n);m=n;Loc_Resource(1002,&copy,&m);
    assert(!strcmp((char *)copy+4+locRead32(copy+4),"A longer replacement test!"));free(copy);free(original);
    copy=malloc(1);m=1;Loc_Resource(5114,&copy,&m);assert(m==10 && !memcmp(copy,"Intro\nTest",10));free(copy);
    enabled=0;Loc_Load();assert(!Loc_Get("mod.00000001"));
    p="{\"strings\":{\"a\":\"\\u0410\"}}";assert(locObject(&p,0,0));assert(!strcmp(Loc_Get("a"),"A"));assert(Loc_Russian());Loc_Clear();
    puts("Localization tests passed");return 0;
}
