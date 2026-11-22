/* CombatEntity rules adapted from Erick194's DoomIIRPG-RE and
 * WolfensteinRPG-RE under GPL-3.0-or-later. */
#include "rpg_combat.h"
#include <limits.h>

int RpgCombat_SetStat(int *stats, int index, int value)
{
    int limit;

    if (value < 0)
        value = 0;
    if (index != RPG_STAT_MAX_HEALTH) {
        limit = index == RPG_STAT_HEALTH ? stats[RPG_STAT_MAX_HEALTH] : 255;
        if (value > limit)
            value = limit;
    }
    stats[index] = value;
    return value;
}

int RpgCombat_AddStat(int *stats, int index, int delta)
{
    int value = stats[index];

    if (delta > 0 && value > INT_MAX - delta)
        value = INT_MAX;
    else if (delta < 0 && value < INT_MIN - delta)
        value = INT_MIN;
    else
        value += delta;
    return RpgCombat_SetStat(stats, index, value);
}

int RpgCombat_Percent(int value)
{
    return (value / 100) * 256 + (value % 100) * 256 / 100;
}

int RpgCombat_IQPercent(const int *stats)
{
    int iq = stats[RPG_STAT_IQ];

    if (iq <= 100)
        return 0;
    return iq >= 200 ? 100 : iq - 100;
}

int RpgCombat_XP(const int *stats)
{
    return ((stats[RPG_STAT_DEFENSE] + stats[RPG_STAT_STRENGTH]) * 5
        + stats[RPG_STAT_ACCURACY] * 6 + stats[RPG_STAT_MAX_HEALTH] * 5 + 49) / 50;
}

int RpgCombat_HitChance(int accuracy, int dodge, int rangePenalty)
{
    int chance = RpgCombat_Percent(accuracy - dodge) - 16 * rangePenalty;

    return chance < 1 ? 1 : chance;
}

int RpgCombat_ArmorLoss(int damage, int armor, int doom2)
{
    int loss = doom2 ? (((171 * damage) >> 8) + 1) / 2 : (87 * damage) >> 8;

    return loss < armor ? loss : armor;
}

int RpgCombat_Defend(int damage, int defense)
{
    return damage - ((RpgCombat_Percent(defense) * damage) >> 8);
}
