/* A repeating wall tile uses 64 MD3 units. X points out of the wall,
 * Y increases with texture U and Z increases against texture V. Skin UVs
 * are independent, so the backs of shutters can use a different UV island. */
#ifndef TR_OE_WALLMESH_H
#define TR_OE_WALLMESH_H
#include <math.h>
#include <ctype.h>
#include <string.h>

typedef struct { float u, v, h, st[2], n[3]; } oeWallVertex_t;
typedef struct { float u,v; } oeWallUV_t;
typedef void (*oeWallFaceFn)(void *, const char *, const oeWallVertex_t *);

static int OE_WallModelPath(const char *image, char path[MAX_QPATH]) {
    const char *relative, *dot;
    size_t stem,i;
    if (!image) return 0;
    for (i=0;i<9;i++) if (tolower((unsigned char)image[i])!="textures/"[i]) return 0;
    relative=image+9;
    dot=strrchr(relative,'.');
    stem=dot ? (size_t)(dot-relative) : strlen(relative);
    if (!stem || stem+sizeof("models/walls/.md3")>MAX_QPATH || strstr(relative,"..")) return 0;
    memcpy(path,"models/walls/",13);
    memcpy(path+13,relative,stem);
    memcpy(path+13+stem,".md3",5);
    return 1;
}

static int OE_WallSpan(int off, int count, size_t stride, int end) {
    return off >= (int)sizeof(md3Surface_t) && off<=end && !(off&3) &&
           count>0 && (size_t)count<=(size_t)(end-off)/stride;
}

/* The streaming visitor consumes frame zero only. No pointers into the
 * file are retained, and malformed surfaces cause the caller to roll back. */
static int OE_WallRead(const void *data, int length, oeWallFaceFn visit, void *ctx) {
    const md3Header_t *head=(const md3Header_t *)data;
    int start, s, j, k;
    if (!data || length<(int)sizeof(*head) || head->ident!=MD3_IDENT || head->version!=MD3_VERSION ||
        head->numSurfaces<1 || head->numSurfaces>MD3_MAX_SURFACES || head->ofsEnd>length ||
        head->ofsSurfaces<(int)sizeof(*head) || head->ofsSurfaces>head->ofsEnd || (head->ofsSurfaces&3)) return 0;
    start=head->ofsSurfaces;
    for (s=0;s<head->numSurfaces;++s) {
        const md3Surface_t *surf;
        const byte *base;
        const md3Triangle_t *tris;
        const md3XyzNormal_t *xyz;
        const md3St_t *st;
        const md3Shader_t *skin;
        if (head->ofsEnd-start<(int)sizeof(*surf)) return 0;
        base=(const byte *)data+start;
        surf=(const md3Surface_t *)base;
        if (surf->ident!=MD3_IDENT || surf->ofsEnd>head->ofsEnd-start || (surf->ofsEnd&3) ||
            surf->numFrames<1 || surf->numVerts>MD3_MAX_VERTS || surf->numTriangles>MD3_MAX_TRIANGLES ||
            !OE_WallSpan(surf->ofsTriangles,surf->numTriangles,sizeof(*tris),surf->ofsEnd) ||
            !OE_WallSpan(surf->ofsShaders,surf->numShaders,sizeof(*skin),surf->ofsEnd) ||
            !OE_WallSpan(surf->ofsSt,surf->numVerts,sizeof(*st),surf->ofsEnd) ||
            !OE_WallSpan(surf->ofsXyzNormals,surf->numVerts,sizeof(*xyz),surf->ofsEnd)) return 0;
        skin=(const md3Shader_t *)(base+surf->ofsShaders);
        if (!memchr(skin->name,0,sizeof(skin->name))) return 0;
        tris=(const md3Triangle_t *)(base+surf->ofsTriangles);
        xyz=(const md3XyzNormal_t *)(base+surf->ofsXyzNormals);
        st=(const md3St_t *)(base+surf->ofsSt);
        for (j=0;j<surf->numTriangles;++j) {
            oeWallVertex_t face[3];
            for (k=0;k<3;++k) {
                int i=tris[j].indexes[k], packed;
                float polar,az;
                oeWallVertex_t *p=&face[k];
                if (i<0 || i>=surf->numVerts) return 0;
                p->h=xyz[i].xyz[0]/64.f; p->u=xyz[i].xyz[1]/4096.f; p->v=1.f-xyz[i].xyz[2]/4096.f;
                if (p->u<0 || p->u>1 || p->v<0 || p->v>1) return 0;
                memcpy(p->st,st[i].st,sizeof(p->st));
                if (!(fabsf(p->st[0])<1e6f && fabsf(p->st[1])<1e6f)) return 0;
                packed=(unsigned short)xyz[i].normal;
                polar=(packed&255)*(6.28318531f/255); az=(packed>>8)*(6.28318531f/255);
                p->n[0]=cosf(az)*sinf(polar); p->n[1]=sinf(az)*sinf(polar); p->n[2]=cosf(polar);
            }
            visit(ctx,skin->name,face);
        }
        start+=surf->ofsEnd;
    }
    return 1;
}

static oeWallVertex_t OE_WallMix(const oeWallVertex_t *a, const oeWallVertex_t *b, float t) {
    oeWallVertex_t r;
    int i;
    r.u=a->u+(b->u-a->u)*t; r.v=a->v+(b->v-a->v)*t; r.h=a->h+(b->h-a->h)*t;
    for(i=0;i<2;++i) r.st[i]=a->st[i]+(b->st[i]-a->st[i])*t;
    for(i=0;i<3;++i) r.n[i]=a->n[i]+(b->n[i]-a->n[i])*t;
    return r;
}

/* Clip against a convex footprint, preserving perpendicular walls and
 * interpolating the skin and smooth normals across cut edges. */
static int OE_WallClip(const oeWallVertex_t face[3], const oeWallUV_t *edges,
                       int edgeCount, float winding, oeWallVertex_t result[10]) {
    int e, i, count=3;
    oeWallVertex_t buf[10];
    memcpy(result,face,3*sizeof(*face));
    for (e=0;e<edgeCount && count>=3;e++) {
        oeWallUV_t a=edges[e], b=edges[(e+1)%edgeCount];
        float x=(a.v-b.v)*winding,y=(b.u-a.u)*winding;
        oeWallVertex_t prev=result[count-1];
        float d0=x*(prev.u-a.u)+y*(prev.v-a.v);
        int next=0;
        for(i=0;i<count;i++) {
            const oeWallVertex_t *p=&result[i];
            float d1=x*(p->u-a.u)+y*(p->v-a.v);
            if ((d0<0 && d1>0) || (d0>0 && d1<0)) buf[next++]=OE_WallMix(&prev,p,d0/(d0-d1));
            if (d1>=0) buf[next++]=*p;
            prev=*p; d0=d1;
        }
        count=next;
        memcpy(result,buf,count*sizeof(*result));
    }
    return count;
}
#endif
