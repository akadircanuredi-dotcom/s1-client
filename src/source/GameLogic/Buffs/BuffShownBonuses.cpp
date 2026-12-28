#include "stdafx.h"

#include "GameLogic/Buffs/BuffShownBonuses.h"

#include "Engine/Object/ZzzCharacter.h"
#include "GameLogic/Buffs/BuffValues.h"
#include "GameLogic/Buffs/w_Buff.h"

namespace GameLogic::Buffs
{
ShownBuffBonuses GetShownBuffBonuses(const Buff& buffs)
{
    ShownBuffBonuses bonuses;
    bonuses.damage = SumPowerUps(buffs, "greaterDamageBonus");
    // [VEYLORA-CUSTOM: Include Greater Defense buff bonus in C-panel Defense]
    // clang-format off
    bonuses.defense = (SumPowerUps(buffs, "defenseFinal") + SumPowerUps(buffs, "greaterDefenseBonus")) * ShownDefensePerFinalDefense;
    // clang-format on
    return bonuses;
}

ShownDamageLine AddShownDamageBonus(int min, int max, float bracketPercent, const ShownBuffBonuses& bonuses)
{
    ShownDamageLine line;
    line.min = min + bonuses.damage;
    line.max = max + bonuses.damage;
    line.bracket = static_cast<int>(max * bracketPercent);
    return line;
}

ShownBuffBonuses GetHeroShownBuffBonuses()
{
    return Hero != nullptr ? GetShownBuffBonuses(Hero->Object.m_BuffMap) : ShownBuffBonuses{};
}
} // namespace GameLogic::Buffs
