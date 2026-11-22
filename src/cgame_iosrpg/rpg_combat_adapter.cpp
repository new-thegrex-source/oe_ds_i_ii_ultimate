/* Native module adapter for the shared C rules. */
#include "CombatEntity.h"
#include "Enums.h"
#include "rpg_combat.h"

static_assert(Enums::STAT_HEALTH == RPG_STAT_HEALTH);
static_assert(Enums::STAT_MAX_HEALTH == RPG_STAT_MAX_HEALTH);
static_assert(Enums::STAT_ARMOR == RPG_STAT_ARMOR);
static_assert(Enums::STAT_DEFENSE == RPG_STAT_DEFENSE);
static_assert(Enums::STAT_STRENGTH == RPG_STAT_STRENGTH);
static_assert(Enums::STAT_ACCURACY == RPG_STAT_ACCURACY);
static_assert(Enums::STAT_AGILITY == RPG_STAT_AGILITY);
static_assert(sizeof(CombatEntity::stats) / sizeof(int) == RPG_STAT_COUNT);

int CombatEntity::getStat(int index)
{
    return stats[index];
}

int CombatEntity::getStatPercent(int index)
{
    return RpgCombat_Percent(stats[index]);
}

#ifdef OE_RPG_DOOM2
int CombatEntity::getIQPercent()
{
    return RpgCombat_IQPercent(stats);
}
#endif

int CombatEntity::addStat(int index, int delta)
{
    return RpgCombat_AddStat(stats, index, delta);
}

int CombatEntity::setStat(int index, int value)
{
    return RpgCombat_SetStat(stats, index, value);
}

int CombatEntity::calcXP()
{
    return RpgCombat_XP(stats);
}
