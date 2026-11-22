/* Shared combat rules for Doom II RPG and Wolfenstein RPG. GPL-3.0-or-later. */
#ifndef OE_RPG_COMBAT_H
#define OE_RPG_COMBAT_H

#ifdef __cplusplus
extern "C" {
#endif

enum {
    RPG_STAT_HEALTH,
    RPG_STAT_MAX_HEALTH,
    RPG_STAT_ARMOR,
    RPG_STAT_DEFENSE,
    RPG_STAT_STRENGTH,
    RPG_STAT_ACCURACY,
    RPG_STAT_AGILITY,
    RPG_STAT_IQ,
    RPG_STAT_COUNT
};

int RpgCombat_SetStat(int *stats, int index, int value);
int RpgCombat_AddStat(int *stats, int index, int delta);
int RpgCombat_Percent(int value);
int RpgCombat_IQPercent(const int *stats);
int RpgCombat_XP(const int *stats);
int RpgCombat_HitChance(int accuracy, int dodge, int rangePenalty);
int RpgCombat_ArmorLoss(int damage, int armor, int doom2);
int RpgCombat_Defend(int damage, int defense);

#ifdef __cplusplus
}
#endif

#endif
