/* BREW doors can draw just a fraction of a tile. Cache the exact visible
 * section as an ordinary renderer model, so a moving leaf has its own BLAS. */
#include "client.h"
#include "../qcommon/qfiles.h"
#include "../renderer/tr_oe_wallmesh.h"

#define WALL_SECTION_VERTS 990
typedef struct {
    char shader[MAX_QPATH];
    int count;
    oeWallVertex_t vertices[WALL_SECTION_VERTS];
} wallPiece_t;
typedef struct {
    oeWallUV_t rect[4];
    wallPiece_t *pieces[MD3_MAX_SURFACES];
    int count, failed;
} wallSection_t;

static void CL_WallCutFace(void *context,const char *shader,const oeWallVertex_t *face) {
    wallSection_t *cut=context;
    oeWallVertex_t p[10];
    int i, n=OE_WallClip(face,cut->rect,4,1,p);
    for (i=1;i+1<n && !cut->failed;++i) {
        wallPiece_t *piece=cut->count ? cut->pieces[cut->count-1] : NULL;
        if (!piece || piece->count==WALL_SECTION_VERTS || strcmp(shader,piece->shader)) {
            if (cut->count==MD3_MAX_SURFACES || !(piece=calloc(1,sizeof(*piece)))) {
                cut->failed=1; return;
            }
            cut->pieces[cut->count++]=piece;
            Q_strncpyz(piece->shader,shader,sizeof(piece->shader));
        }
        piece->vertices[piece->count++]=p[0];
        piece->vertices[piece->count++]=p[i];
        piece->vertices[piece->count++]=p[i+1];
    }
}

static int CL_WallSectionBytes(int verts) {
    return sizeof(md3Surface_t)+sizeof(md3Shader_t)+verts*(sizeof(int)+sizeof(md3St_t)+sizeof(md3XyzNormal_t));
}

static int CL_WallEncode(const char *name,const wallSection_t *cut,void **buffer) {
    md3Header_t *head;
    md3Frame_t *frame;
    int i,j,offset=sizeof(*head)+sizeof(*frame),length=offset;
    for (i=0;i<cut->count;i++) length+=CL_WallSectionBytes(cut->pieces[i]->count);
    if (!buffer) return length;
    *buffer=head=FS_AllocReadBuffer(length);
    memset(head,0,length);
    head->ident=MD3_IDENT; head->version=MD3_VERSION; head->numFrames=1;head->numSurfaces=cut->count;
    head->ofsFrames=sizeof(*head);head->ofsSurfaces=head->ofsTags=offset;head->ofsEnd=length;
    Q_strncpyz(head->name,name,sizeof(head->name));
    frame=(md3Frame_t *)(head+1);
    ClearBounds(frame->bounds[0],frame->bounds[1]);
    for (i=0;i<cut->count;i++) {
        const wallPiece_t *piece=cut->pieces[i];
        byte *base=(byte *)head+offset;
        md3Surface_t *s=(md3Surface_t *)base;
        md3XyzNormal_t *v;
        md3St_t *st;
        int *indexes;
        s->ident=MD3_IDENT; s->numFrames=s->numShaders=1;
        s->numVerts=piece->count;s->numTriangles=piece->count/3;
        Com_sprintf(s->name,sizeof(s->name),"section_%d",i);
        s->ofsShaders=sizeof(*s);s->ofsTriangles=s->ofsShaders+sizeof(md3Shader_t);
        s->ofsSt=s->ofsTriangles+sizeof(int)*piece->count;
        s->ofsXyzNormals=s->ofsSt+sizeof(*st)*piece->count;
        s->ofsEnd=CL_WallSectionBytes(piece->count);
        Q_strncpyz(((md3Shader_t *)(base+s->ofsShaders))->name,piece->shader,MAX_QPATH);
        indexes=(int *)(base+s->ofsTriangles); st=(md3St_t *)(base+s->ofsSt);v=(md3XyzNormal_t *)(base+s->ofsXyzNormals);
        for (j=0;j<piece->count;j++) {
            const oeWallVertex_t *p=&piece->vertices[j];
            vec3_t pos={p->h,p->u*64.f,(1.f-p->v)*64.f},norm;
            int az,polar,k;
            VectorCopy(p->n,norm);VectorNormalize(norm);
            az=(int)lroundf(atan2f(norm[1],norm[0])*(255.f/(2.f*M_PI)));
            polar=(int)lroundf(acosf(fmaxf(-1.f,fminf(1.f,norm[2])))*(255.f/(2.f*M_PI)));
            v[j].normal=(short)(((az&255)<<8)|(polar&255));
            for(k=0;k<3;k++) v[j].xyz[k]=(short)lroundf(pos[k]*64.f);
            AddPointToBounds(pos,frame->bounds[0],frame->bounds[1]);
            memcpy(st[j].st,p->st,sizeof(p->st));indexes[j]=j;
        }
        offset+=s->ofsEnd;
    }
    VectorAdd(frame->bounds[0],frame->bounds[1],frame->localOrigin);
    VectorScale(frame->localOrigin,.5f,frame->localOrigin);
    frame->radius=RadiusFromBounds(frame->bounds[0],frame->bounds[1]);
    return length;
}

int CL_WallReadRenderFile(const char *name,void **buffer) {
    const char *suffix;
    char source[MAX_QPATH];
    unsigned int u0,v0,u1,v1;
    int i,length,result=-1;
    void *base=NULL;
    wallSection_t cut={0};
    if (!name || Q_stricmpn(name,"models/walls/",13) || !(suffix=strchr(name,'~')))
        return FS_ReadFile(name,buffer);
    if (buffer) *buffer=NULL;
    if (strlen(suffix)!=13 || Q_stricmp(suffix+9,".md3") ||
        suffix-name+5>MAX_QPATH || strspn(suffix+1,"0123456789abcdefABCDEF")!=8 ||
        sscanf(suffix+1,"%2x%2x%2x%2x",&u0,&v0,&u1,&v1)!=4 || u0>=u1 || v0>=v1 || u1>64 || v1>64)
        return -1;
    memcpy(source,name,suffix-name);strcpy(source+(suffix-name),".md3");
    length=FS_ReadFile(source,&base);
    if (!base) return -1;
    cut.rect[0].u=cut.rect[3].u=u0/64.f;cut.rect[1].u=cut.rect[2].u=u1/64.f;
    cut.rect[0].v=cut.rect[1].v=v0/64.f;cut.rect[2].v=cut.rect[3].v=v1/64.f;
    i=OE_WallRead(base,length,CL_WallCutFace,&cut);
    FS_FreeFile(base);
    if (i && cut.count && !cut.failed) result=CL_WallEncode(name,&cut,buffer);
    for (i=0;i<cut.count;i++) free(cut.pieces[i]);
    return result;
}
