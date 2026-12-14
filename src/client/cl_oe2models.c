/* BREW sprite events drive both the animated MD3 and the equivalent rigid DXR instances. */
#include "client.h"
#include "../cgame_common/oe_public.h"
#include "cl_oe2models.h"
#include <math.h>

static const struct { const char *name; int parts; } assets[HD_COUNT] = {
	{"",0},{"rat",12},{"rat_mid",12},{"rat_blue",12},{"dwarf",11},{"dwarf_green",11},{"elf_royal",11},
	{"elf_scout",11},{"chest",3},{"mimic",3},{"cask",2},{"sconce",2},{"tree",2},{"hollow",1},
	{"tent",0},{"raider",11},{"wraith",9},{"treant",12},{"cerberus",14},{"troll",13},
	{"fighter",12},{"skeleton",16},{"dagger",2},{"blackblade",2},{"spellhands",12},{"staff",3},{"lantern",4},
	{"orb_red",0},{"orb_green",0},{"orb_ice",0}
};
static struct { qboolean tried; qhandle_t model,part[18]; } cache[HD_COUNT];
typedef struct {
	oe2ModelId_t id;
	int last, lastMove, changed, previous, target;
	float x,y,travel,yaw;
} actorMotion_t;
static actorMotion_t motion[800];

void CL_OE2ResetMotion(void) { Com_Memset(motion,0,sizeof(motion)); }
void CL_OE2ResetModels(void) { Com_Memset(cache,0,sizeof(cache)); CL_OE2ResetMotion(); }

oe2ModelId_t CL_OE2ModelByPath(const char *path) {
	int i;
	if (Q_stricmpn(path,"models/oe2hd/",13)) return HD_NONE;
	for (i=1;i<HD_COUNT;i++) {
		if (!Q_stricmp(path+13,va("%s/model.md3",assets[i].name))) return (oe2ModelId_t)i;
	}
	return HD_NONE;
}

qhandle_t CL_OE2RegisterModel(oe2ModelId_t id) {
	qboolean dxr;
	int i;
	if (id<=HD_NONE || id>=HD_COUNT) return 0;
	if (cache[id].tried) return cache[id].model;
	cache[id].tried=qtrue;
	dxr=Cvar_VariableIntegerValue("r_dx12RTXActive") != 0;
	if (dxr && id==HD_TENT) {
		for (i=0;i<18;i++) {
			cache[id].part[i]=re.RegisterModel(va("models/oe2hd/tent/f%02d.md3",i));
			if (!cache[id].part[i]) return 0;
		}
		return cache[id].model=cache[id].part[0];
	}
	cache[id].model=re.RegisterModel(va("models/oe2hd/%s/%s.md3",assets[id].name,dxr && assets[id].parts?"rig":"model"));
	if (dxr && cache[id].model) {
		for (i=0;i<assets[id].parts;i++) {
			cache[id].part[i]=re.RegisterModel(va("models/oe2hd/%s/p%d.md3",assets[id].name,i));
			if (!cache[id].part[i]) { cache[id].model=0; break; }
		}
	} else if (id==HD_SCONCE && cache[id].model) {
		cache[id].part[1]=re.RegisterModel("models/oe2hd/sconce/p0.md3");
	}
	return cache[id].model;
}

void CL_OE2DrawPose(oe2ModelId_t id, refEntity_t *ent, int from, int to, float t) {
	int i;
	if (id==HD_TENT && cache[id].part[0]) {
		ent->hModel=cache[id].part[t<.5f?from:to];
		re.AddRefEntityToScene(ent);
	} else if (id==HD_SCONCE && to==4 && cache[id].part[1]) {
		ent->hModel=cache[id].part[0]?cache[id].part[0]:cache[id].part[1];
		re.AddRefEntityToScene(ent);
	} else if (cache[id].part[0]) {
		for (i=0;i<assets[id].parts;i++) {
			orientation_t pose;
			if (re.LerpTag(&pose,cache[id].model,from,to,t,va("p%d",i)))
				CL_HwTaggedEntity(ent,&pose,cache[id].part[i]);
		}
	} else {
		ent->hModel=cache[id].model;
		ent->oldframe=from; ent->frame=to; ent->backlerp=1.f-t;
		re.AddRefEntityToScene(ent);
	}
}

static int targetFrame(oe2ModelId_t id,int texel,int frame) {
	static const int rat[] = {0,10,11,12,13,14,15,17,0};
	static const int mimic[] = {0,1,3,4,5,7,8};
	if (id>=HD_RAIDER && id<=HD_SKELETON) {
		/* Several attacks and the pain/death events reuse the same sprite page. */
		if (frame>=2 && frame<=6) return 8+frame;
		if (frame==7 || frame==8) return 15;
		if (id==HD_CERBERUS && frame==9) return 35;
		if (frame==10) return 14; /* skeleton rising */
		return 0;
	}
	if (id>=HD_RAT && id<=HD_RAT_BLUE) return texel>=57 && texel<=65 ? rat[texel-57] : 0;
	if (id>=HD_DWARF && id<=HD_ELF_SCOUT) {
		if (texel==139 || texel==144) return 12;
		if (texel==138 || frame==2) return 11;
		return texel==137 || texel==143 || frame==1 ? 10 : 0;
	}
	if (id==HD_MIMIC) return texel>=67 && texel<=73 ? mimic[texel-67] : 0;
	if (id==HD_CHEST) return texel>=69 ? 3 : 0;
	if (id==HD_TENT) return texel==194 ? 16 : 0;
	if (id==HD_SCONCE) return texel==200 ? 4 : 0;
	if (id==HD_CASK) return frame==4 ? 1 : 0;
	return 0;
}

qboolean CL_OE2WorldModel(oe2ModelId_t id, refEntity_t *ent, int flags, int texel, float scale,
                          const vec3_t viewer, const vec3_t wallNormal, const vec3_t offset) {
	int slot=(flags>>OE_HW_ACTOR_SLOT_SHIFT)&1023, rank=(flags>>OE_HW_ACTOR_RANK_SHIFT)&3;
	int frame=(flags>>OE_HW_ACTOR_POSE_SHIFT)&15, facing=(flags>>OE_HW_ACTOR_FACING_SHIFT)&7;
	int now=cls.realtime,from,to,elapsed;
	float mix=0.f, x=ent->origin[0],y=ent->origin[1];
	float yaw=(float)M_PI;
	actorMotion_t local={0},*m=(flags&OE_HW_ACTOR) && slot<ARRAY_LEN(motion) ? &motion[slot] : &local;
	qboolean beast=id>=HD_RAIDER && id<=HD_SKELETON;
	qboolean actor=beast || (id>=HD_RAT && id<=HD_ELF_SCOUT);
	if (id==HD_RAT) id=rank==2 || (!(flags&OE_HW_ACTOR) && texel==66) ? HD_RAT_BLUE : rank==1 ? HD_RAT_MID : HD_RAT;
	if (id==HD_DWARF && (texel==140 || rank==1)) id=HD_DWARF_GREEN;
	if (id==HD_CHEST && ((flags&OE_HW_ACTOR_MIMIC) || texel==68 || texel>=70)) id=HD_MIMIC;
	if (!CL_OE2RegisterModel(id)) return qfalse;
	to=targetFrame(id,texel,frame);
	if (actor || id==HD_CHEST || id==HD_MIMIC) yaw=atan2f(viewer[1]-y,viewer[0]-x);
	if ((id==HD_CHEST || id==HD_MIMIC) && !(flags&OE_HW_BILLBOARD_ORIGIN)) {
		float side=(viewer[0]-x)*wallNormal[0]+(viewer[1]-y)*wallNormal[1];
		float sign=side<0 ? -1.f : 1.f;
		yaw=atan2f(sign*wallNormal[1],sign*wallNormal[0]);
	}
	if ((texel==65 && id>=HD_RAT && id<=HD_RAT_BLUE) || (texel==119 && id==HD_FIGHTER)) {
		static const float directions[]={0,90,-90,0,180};
		yaw=facing>=1 && facing<=4 ? DEG2RAD(directions[facing]) : yaw+(float)M_PI;
	}
	if (id==HD_SCONCE) yaw=atan2f(wallNormal[1],wallNormal[0]);
	if (m->id!=id || now<m->last || (now-m->last>650 && !(beast && m->target==15 && to==15))) {
		Com_Memset(m,0,sizeof(*m));m->id=id;
		m->previous=m->target=to;m->changed=now-1200;m->yaw=yaw;
		if (beast && frame==7) m->changed=now;
	} else {
		float step=hypotf(x-m->x,y-m->y);
		if (step>.05f && step<=65.f) {m->travel+=step;m->lastMove=now;}
		if (to!=m->target) {m->previous=m->target;m->target=to;m->changed=now;}
	}
	m->last=now;m->x=x;m->y=y;elapsed=now-m->changed;
	from=m->previous;mix=Com_Clamp(0,1,elapsed/125.f);
	if (beast && to==15) {
		/* Both the dying sprite and corpse share this timeline. The last
		 * sample remains on the ground until the game removes the corpse. */
		int base=(id==HD_SKELETON || id==HD_CERBERUS) && !Cvar_VariableIntegerValue("oe_censored") ? 25 : 15;
		float key=Com_Clamp(0,9,elapsed/85.f);
		int i=(int)key;
		from=base+i; to=i<9 ? from+1 : from; mix=key-i;
		yaw=m->yaw;
	} else if (actor && (to==0 || to==35) && (from==to || mix>=1)) {
		if (m->lastMove && now-m->lastMove<170) {
			float phase=fmodf(m->travel/50.f,1.f)*8;int i=(int)phase;
			from=2+i;to=2+(i+1)%8;mix=phase-i;
		} else { from=to;to=from+1;mix=.5f-.5f*cosf(now*.0028f+slot); }
	} else if (id<=HD_RAT_BLUE && to==17) {
		if (elapsed<170) {to=16;mix=Com_Clamp(0,1,elapsed/170.f);}
		else {from=16;mix=Com_Clamp(0,1,(elapsed-170)/230.f);}
		yaw=m->yaw;
	} else if (id==HD_TENT && to==16) {
		if (elapsed<640) {
			float key=elapsed*16.f/640.f;from=(int)key;to=from+1;mix=key-from;
		} else {from=16;to=17;mix=.5f-.5f*cosf((elapsed-640)*.0034f);}
	} else if ((id==HD_SCONCE && to==0) || id==HD_TREE) {
		float phase=now*(id==HD_TREE?.0013f:.009f)+slot*.37f;
		int count=id==HD_TREE?3:4;int key=(int)phase;
		from=key%count;to=(key+1)%count;mix=phase-key;
	}
	m->yaw=yaw;
	VectorSet(ent->axis[0],scale*cosf(yaw),scale*sinf(yaw),0);
	VectorSet(ent->axis[1],-ent->axis[0][1],ent->axis[0][0],0);
	VectorSet(ent->axis[2],0,0,scale);
	if (id==HD_SCONCE) VectorMA(ent->origin,scale*.95f,wallNormal,ent->origin);
	if (offset) VectorAdd(ent->origin,offset,ent->origin);
	VectorCopy(ent->origin,ent->oldorigin);Com_Memset(ent->shaderRGBA,255,sizeof(ent->shaderRGBA));
	CL_OE2DrawPose(id,ent,from,to,mix);
	return qtrue;
}
