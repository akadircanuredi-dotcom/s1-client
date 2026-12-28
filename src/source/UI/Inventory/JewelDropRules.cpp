// The drop rules the inventory's drop preview and its release share (#1158).

#include "stdafx.h"

#include "UI/Inventory/JewelDropRules.h"

#include "GameLogic/Items/ItemCategories.h"
#include "Network/Server/SocketSystem.h"
#include "UI/Core/UIManager.h"
#include "UI/Inventory/UIJewelHarmony.h"

namespace
{
// The lucky item potions, dropped like a jewel: +160 needs durability left on a lucky item, +161 no refinement.
constexpr int LuckyItemDurabilityPotion = ITEM_POTION + 160;
constexpr int LuckyItemRefinePotion = ITEM_POTION + 161;
// [VEYLORA-CUSTOM START: Veylora modification]
// Veylora Custom Jewels (Group 14, Numbers 220..231)
constexpr int CustomJewelLuck = ITEM_POTION + 220;
constexpr int CustomJewelOption = ITEM_POTION + 221;
constexpr int CustomJewelReoption = ITEM_POTION + 222;
constexpr int CustomJewelAncient = ITEM_POTION + 223;
constexpr int CustomJewelExe = ITEM_POTION + 224;
constexpr int CustomJewelSocket = ITEM_POTION + 225;
constexpr int CustomJewelWings = ITEM_POTION + 227;
constexpr int CustomJewelRPOption = ITEM_POTION + 228;
constexpr int CustomJewelRPWExe = ITEM_POTION + 229;
constexpr int CustomJewelLevel = ITEM_POTION + 230;
constexpr int CustomJewelRPWLevel = ITEM_POTION + 231;

// [VEYLORA-CUSTOM END]
// Bless and Soul raise an item's level only below these.
constexpr int BlessMaxTargetLevel = 6;
constexpr int SoulMaxTargetLevel = 9;
constexpr int FenrirFullDurability = 255;

// [VEYLORA-CUSTOM START: Veylora modification]
bool IsCustomUpgradeJewel(const ITEM* pJewel)
{
    return (pJewel->Type >= CustomJewelLuck && pJewel->Type <= CustomJewelSocket) ||
           (pJewel->Type >= CustomJewelWings && pJewel->Type <= CustomJewelRPWLevel);
}

bool IsRingOrPendant(int type)
{
    return type == ITEM_HELPER + 8 || type == ITEM_HELPER + 9 || type == ITEM_HELPER + 12 || type == ITEM_HELPER + 13 ||
           (type >= ITEM_HELPER + 21 && type <= ITEM_HELPER + 28);
}

// [VEYLORA-CUSTOM END]
bool IsJewelType(const ITEM* pJewel)
{
    return pJewel->Type == ITEM_JEWEL_OF_BLESS || pJewel->Type == ITEM_JEWEL_OF_SOUL ||
           pJewel->Type == ITEM_JEWEL_OF_LIFE || pJewel->Type == ITEM_JEWEL_OF_HARMONY ||
           GameLogic::Items::IsRefineStone(pJewel) || pJewel->Type == LuckyItemDurabilityPotion ||
           // [VEYLORA-CUSTOM START: Veylora modification]
           pJewel->Type == LuckyItemRefinePotion || IsCustomUpgradeJewel(pJewel);
           // [VEYLORA-CUSTOM END]
}

bool HarmonyAppliesTo(const ITEM* pItem)
{
    if (g_SocketItemMgr.IsSocketItem(pItem) || pItem->Jewel_Of_Harmony_Option != 0)
    {
        return false;
    }
    return g_pUIJewelHarmonyinfo->GetItemType(static_cast<int>(pItem->Type)) != SI_None;
}

bool RefineStoneAppliesTo(const ITEM* pItem)
{
    return !g_SocketItemMgr.IsSocketItem(pItem) && pItem->Jewel_Of_Harmony_Option != 0;
}

// The lucky item potions act on lucky items alone.
bool IsLuckyItemPotion(const ITEM* pJewel)
{
    return pJewel->Type == LuckyItemDurabilityPotion || pJewel->Type == LuckyItemRefinePotion;
}

// On a lucky item only the two lucky item potions act.
bool LuckyItemPotionAppliesTo(const ITEM* pJewel, const ITEM* pItem)
{
    if (pJewel->Type == LuckyItemRefinePotion)
    {
        return pItem->Jewel_Of_Harmony_Option == 0;
    }
    if (pJewel->Type == LuckyItemDurabilityPotion)
    {
        return pItem->Durability > 0;
    }
    return false;
}

bool IsJewelTarget(const ITEM* pItem)
{
    if (pItem->Type > ITEM_WINGS_OF_DARKNESS && !GameLogic::Items::IsWingItem(pItem))
    {
        return false;
    }
    return !GameLogic::Items::IsAmmunitionType(pItem->Type);
}

} // namespace

bool UI::Inventory::IsFenrirHornRepair(const ITEM* pJewel, const ITEM* pItem)
{
    return pJewel->Type == ITEM_JEWEL_OF_BLESS && pItem->Type == ITEM_HORN_OF_FENRIR &&
           pItem->Durability != FenrirFullDurability;
}

bool UI::Inventory::JewelAppliesTo(const ITEM* pJewel, const ITEM* pItem)
{
    if (!IsJewelType(pJewel))
    {
        return false;
    }
    if (UI::Inventory::IsFenrirHornRepair(pJewel, pItem))
    {
        return true;
    }
    if (GameLogic::Items::IsLuckyItemType(pItem->Type))
    {
        return LuckyItemPotionAppliesTo(pJewel, pItem);
    }
    if (IsLuckyItemPotion(pJewel))
    {
        return false;
    }
    // [VEYLORA-CUSTOM START: Veylora modification]
    if (pJewel->Type == CustomJewelWings)
    {
        return GameLogic::Items::IsWingItem(pItem);
    }
    if (pJewel->Type == CustomJewelRPOption)
    {
        return (IsRingOrPendant(pItem->Type) || GameLogic::Items::IsWingItem(pItem)) && pItem->OptionLevel < 7;
    }
    if (pJewel->Type == CustomJewelRPWExe)
    {
        return IsRingOrPendant(pItem->Type);
    }
    if (pJewel->Type == CustomJewelRPWLevel)
    {
        return (IsRingOrPendant(pItem->Type) || GameLogic::Items::IsWingItem(pItem)) && pItem->Level < 15;
    }
    if (pJewel->Type == CustomJewelAncient)
    {
        return (IsJewelTarget(pItem) || IsRingOrPendant(pItem->Type)) && pItem->AncientDiscriminator == 0 &&
               pItem->ExcellentFlags == 0;
    }
    // [VEYLORA-CUSTOM END]
    if (!IsJewelTarget(pItem))
    {
        return false;
    }
    if ((pJewel->Type == ITEM_JEWEL_OF_BLESS && pItem->Level >= BlessMaxTargetLevel) ||
        (pJewel->Type == ITEM_JEWEL_OF_SOUL && pItem->Level >= SoulMaxTargetLevel))
    {
        return false;
    }
    if (pJewel->Type == ITEM_JEWEL_OF_HARMONY)
    {
        return HarmonyAppliesTo(pItem);
    }
    if (GameLogic::Items::IsRefineStone(pJewel))
    {
        return RefineStoneAppliesTo(pItem);
    }
    // [VEYLORA-CUSTOM START: Veylora modification]
    if (pJewel->Type == CustomJewelLuck)
    {
        return !pItem->HasLuck;
    }
    if (pJewel->Type == CustomJewelOption)
    {
        return !GameLogic::Items::IsWingItem(pItem) && pItem->OptionLevel < 7;
    }
    if (pJewel->Type == CustomJewelReoption)
    {
        return GameLogic::Items::IsWingItem(pItem) && pItem->OptionLevel > 0;
    }
    if (pJewel->Type == CustomJewelExe)
    {
        return !g_SocketItemMgr.IsSocketItem(pItem) && !GameLogic::Items::IsWingItem(pItem);
    }
    if (pJewel->Type == CustomJewelSocket)
    {
        return g_SocketItemMgr.IsSocketItem(pItem) && pItem->SocketCount < 5;
    }
    if (pJewel->Type == CustomJewelLevel)
    {
        return !GameLogic::Items::IsWingItem(pItem) && pItem->Level < 15;
    }
    // [VEYLORA-CUSTOM END]
    return true;
}

const char* UI::Inventory::DropPreviewClass(const DropCell& cell)
{
    if (cell.boxOffGrid)
    {
        return "drop-invalid";
    }
    if (cell.occupied)
    {
        return cell.dropActsOnIt ? "drop-valid" : "drop-invalid";
    }
    return cell.gridRefuses ? "drop-blocked" : "drop-free";
}
