#include "russian_glyphs.h"
static int locRussian;
int Loc_Russian(void) { return locRussian; }
/* Private implementation compiled with moddata.c; shared by DLL and QVM. */
typedef struct { char *key, *value; } LocEntry;
static LocEntry *locEntries;
static int locCount;
static void Loc_Clear(void) {
    int i;
    for (i=0;i<locCount;i++) { free(locEntries[i].key); free(locEntries[i].value); }
    free(locEntries); locEntries=NULL; locCount=0; locRussian=0;
}
const char *Loc_Get(const char *key) {
    int i;
    for(i=0;i<locCount;i++) if(!strcmp(key,locEntries[i].key)) return locEntries[i].value;
    return NULL;
}
const char *Loc_Label(const char *key,const char *fallback) {
    const char *s=Loc_Get(key);return s?s:fallback;
}
static void locSpace(const char **p) { while (**p==' ' || **p=='\r' || **p=='\n' || **p=='\t') ++*p; }
static int locHex(int c) {
    if(c>='0' && c<='9') return c-'0';
    if(c>='a' && c<='f') return c-'a'+10;
    if(c>='A' && c<='F') return c-'A'+10;
    return -1;
}
/* Decode the extractor's reversible Latin-1 mapping. Unsupported Unicode
 * fails explicitly instead of turning UTF-8 bytes into incorrect glyphs. */
static char *locString(const char **p) {
    char *out,*d; unsigned c; int i,h;
    const char *end;
    locSpace(p); if(*(*p)++!='"') return NULL;
    end=*p;
    while (*end && *end!='"') {
        if (*end=='\\' && end[1]) ++end;
        ++end;
    }
    if (!*end) return NULL;
    out=malloc((size_t)(end-*p)+1); if(!out) return NULL; d=out;
    while(**p && **p!='"') {
        c=(unsigned char)*(*p)++;
        if(c=='\\') {
            c=(unsigned char)*(*p)++;
            if(c=='u') { c=0; for(i=0;i<4;i++) { h=locHex(**p); if(h<0) goto bad; ++*p; c=c*16+h; } }
            else if(c=='n') c='\n'; else if(c=='r') c='\r'; else if(c=='t') c='\t';
            else if(c=='b') c='\b'; else if(c=='f') c='\f';
            else if(c!='"' && c!='\\' && c!='/') goto bad;
        } else if(c>=0xc2 && c<=0xdf) {
            unsigned next=(unsigned char)**p;
            if(next<0x80 || next>0xbf) goto bad;
            ++*p; c=((c&31)<<6)|(next&63);
        } else if(c<32 || c>=128) goto bad;
        if(c>255) {
            int found=0;
            for(i=0;i<66;i++) if(c==ruCodepoints[i]) { c=ruGlyphBytes[i];found=1;locRussian=1;break; }
            if(!found) goto bad;
        }
        if(!c) goto bad;
        *d++=(char)c;
    }
    if(**p!='"') goto bad;
    ++*p; *d=0; return out;
bad: free(out); return NULL;
}
static int locObject(const char **p,int collect,int depth) {
    char *key,*value; LocEntry *next;
    if(depth>4) return 0;
    locSpace(p); if(**p!='{') return 0; ++*p; locSpace(p);
    if(**p=='}') { ++*p; return 1; }
    for(;;) {
        key=locString(p); if(!key) return 0;
        locSpace(p); if(**p!=':') { free(key); return 0; } ++*p; locSpace(p);
        if(**p=='{') {
            int ok=locObject(p,!strcmp(key,"strings") || !strcmp(key,"modCandidates"),depth+1);
            free(key); if(!ok) return 0;
        } else {
            value=locString(p); if(!value) { free(key); return 0; }
            if(collect && !Loc_Get(key)) {
                next=realloc(locEntries,(locCount+1)*sizeof(*next));
                if(!next) { free(key);free(value);return 0; }
                locEntries=next;locEntries[locCount].key=key;locEntries[locCount++].value=value;
            } else { free(key);free(value); }
        }
        locSpace(p); if(**p=='}') { ++*p; return 1; }
        if(**p!=',') return 0; ++*p;
    }
}
static void Loc_Fallback(const char *reason) {
    Loc_Clear();Oe_print("External localization: %s; using original BAR/MOD text.\n",reason);
    trap_Cvar_Set("fs_externalLocalization","0");
    trap_Cvar_Set("cl_language","bar");
}
static void Loc_Load(void) {
    int n; char *buf; const char *p; char enabled[16];
    Loc_Clear(); trap_Cvar_VariableStringBuffer("fs_externalLocalization",enabled,sizeof(enabled));
    if(!atoi(enabled)) return;
    n=trap_GameDataSize(OE_DATA_LOCALIZATION);
    if(n<=0 || n>4*1024*1024) { Loc_Fallback("selected .lang file missing or too large"); return; }
    buf=malloc(n+1);
    if(!buf) { trap_Error("Localization: out of memory"); return; }
    if(trap_GameDataRead(OE_DATA_LOCALIZATION,0,buf,n)!=n) { free(buf);Loc_Fallback("read failed");return; }
    if(memchr(buf,0,n)) { free(buf);Loc_Fallback("NUL byte in .lang");return; }
    buf[n]=0;p=buf;
    if(!locObject(&p,0,0)) { free(buf);Loc_Clear();Loc_Fallback("invalid JSON or unsupported character");return; }
    locSpace(&p);
    if(*p) { free(buf);Loc_Clear();Loc_Fallback("trailing data in .lang");return; }
    free(buf);Oe_print("External localization: %d entries loaded\n",locCount);
}
static unsigned locRead32(const uint8_t *p) { return p[0]|(p[1]<<8)|(p[2]<<16)|((unsigned)p[3]<<24); }
static void locWrite32(uint8_t *p,unsigned n) { p[0]=n;p[1]=n>>8;p[2]=n>>16;p[3]=n>>24; }
void Loc_Resource(int id,uint8_t **data,int *size) {
    char key[64];const char *s;uint8_t *out;int n;
    snprintf(key,sizeof(key),"bar.text.%d",id);s=Loc_Get(key);
    if(s) { n=(int)strlen(s);out=malloc(n+1);if(!out) return;memcpy(out,s,n+1);free(*data);*data=out;*size=n;return; }
    if(id==1002 && locCount && *size>=8) {
        unsigned count=locRead32(*data),g,pos,total;int pass;
        if(count<2 || count>(unsigned)(*size-4)/4) return;
        out=NULL;
        for(pass=0;pass<2;pass++) {
            total=4+count*4;
            for(g=0;g+1<count;g++) {
                unsigned start=4+locRead32(*data+4+g*4),end=4+locRead32(*data+8+g*4),idx=0;
                if(start>end || end>(unsigned)*size) { free(out);return; }
                if(out) locWrite32(out+4+g*4,total-4);
                pos=start;
                while(pos<end) {
                    unsigned stop=pos,len;
                    while(stop<end && (*data)[stop]) stop++;
                    snprintf(key,sizeof(key),"strings.%u.%u",g,idx++);s=Loc_Get(key);
                    len=s?(unsigned)strlen(s):stop-pos;
                    if(total+len+1>4*1024*1024) { free(out);trap_Error("Localization table too large");return; }
                    if(out) memcpy(out+total,s?(const void *)s:*data+pos,len);
                    total+=len;if(stop<end) { if(out) out[total]=0;total++; }
                    pos=stop+1;
                }
                /* The game's offsets within a group are signed shorts. */
                if(out && total-4-locRead32(out+4+g*4)>32767) { free(out);trap_Error("Localization group exceeds 32767 bytes");return; }
            }
            if(!pass) { out=malloc(total);if(!out)return;locWrite32(out,count); }
        }
        locWrite32(out+4+(count-1)*4,total-4);free(*data);*data=out;*size=(int)total;
    }
}
