#ifndef CL_OE2MODELS_H
#define CL_OE2MODELS_H

typedef enum {
	HD_NONE, HD_RAT, HD_RAT_MID, HD_RAT_BLUE, HD_DWARF, HD_DWARF_GREEN, HD_ELF_ROYAL,
	HD_ELF_SCOUT, HD_CHEST, HD_MIMIC, HD_CASK, HD_SCONCE, HD_TREE, HD_HOLLOW, HD_TENT,
	HD_RAIDER, HD_WRAITH, HD_TREANT, HD_CERBERUS, HD_TROLL, HD_FIGHTER, HD_SKELETON,
	HD_DAGGER, HD_BLADE, HD_HANDS, HD_STAFF, HD_LANTERN, HD_ORB_RED, HD_ORB_GREEN, HD_ORB_ICE, HD_COUNT
} oe2ModelId_t;

void CL_OE2ResetModels(void);
void CL_OE2ResetMotion(void);
oe2ModelId_t CL_OE2ModelByPath(const char *path);
qhandle_t CL_OE2RegisterModel(oe2ModelId_t id);
void CL_OE2DrawPose(oe2ModelId_t id, refEntity_t *ent, int from, int to, float t);
qboolean CL_OE2WorldModel(oe2ModelId_t id, refEntity_t *ent, int flags, int texel, float scale,
                          const vec3_t viewer, const vec3_t wallNormal, const vec3_t offset);
void CL_HwTaggedEntity(const refEntity_t *ent, const orientation_t *pose, qhandle_t model);
#endif
