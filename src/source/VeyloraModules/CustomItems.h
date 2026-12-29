#pragma once

#include "Core/Globals/_enum.h"
#include "Data/GameData/ItemData/ItemModelSlots.h"

class BMD;
class OBJECT;

namespace VeyloraModules::CustomItems
{
inline constexpr int CustomWingLv25First = ITEM_WING + 262;
inline constexpr int CustomWingLv25Last = ITEM_WING + 267;
inline constexpr int CustomWingLv4First = ITEM_WING + 414;
inline constexpr int CustomWingLv4Last = ITEM_WING + 421;
inline constexpr int CustomWingPower = ITEM_WING + 422;

inline constexpr int CustomMountGhostHorse = ITEM_HELPER + 200;
inline constexpr int CustomMountShiningTail = ITEM_HELPER + 201;

bool IsCustomWingItem(int itemType);
bool IsCustomWingModel(int modelType);
bool IsCustomMountItem(int itemType);
bool IsCustomMountModel(int modelType);

// Decodes custom wing viewport code from Equipment[16] bits 1..4 (values 1..15).
// Returns the MODEL_ITEM + itemType slot, or -1 if no custom wing is encoded.
int DecodeViewportWing(const BYTE* equipment);

// Decodes custom mount viewport code from Equipment[15] bits 2..4 (values 1..2).
// Returns the MODEL_ITEM + itemType slot, or -1 if no custom mount is encoded.
int DecodeViewportMount(const BYTE* equipment);

// SafeZone companion follow logic for custom mounts (walks beside owner on the ground).
void UpdateSafeZoneMountFollow(OBJECT* o, BMD* b);

// Renders custom mounts through RenderPartObject so Data/Effects/RenderStyles.json glow layers run.
void RenderCustomMount(const OBJECT* o, bool cloakedOutline);

// Spawns soft ice-blue ambient glow sprites and bone-attached paw flames/sparkles for custom mounts.
void SpawnCustomMountEffects(OBJECT* o);

// Spawns themed bone-attached glow, flame, and sparkle effects for all 15 custom wings (12-262..267, 12-414..422).
void SpawnCustomWingEffects(int modelType, BMD* b, float (*bones)[3][4], OBJECT* ownerObj, OBJECT* wingObj);
} // namespace VeyloraModules::CustomItems
