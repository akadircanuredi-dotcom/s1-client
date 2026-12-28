#include "stdafx.h"
#include "GameLogic/Automation/HelperPickupFilter.h"

#include "Engine/Object/ZzzInventory.h"
#include "GameLogic/Items/ItemCategories.h"
#include "MUHelper/MuHelperData.h"

namespace GameLogic::Automation
{
bool ShouldPickUpHelperItem(const MUHelper::ConfigData& config, ITEM* item)
{
    // Preserve legacy and offline behavior for saves containing both mode bits.
    if (config.bPickAllItems)
    {
        return true;
    }
    if (!config.bPickSelectItems)
    {
        return false;
    }

    // [VEYLORA-CUSTOM START: Veylora modification]
    const bool isEventTicketMaterial = item->Type == ITEM_DEVILS_EYE || item->Type == ITEM_DEVILS_KEY ||
                                       item->Type == (ITEM_HELPER + 16) || item->Type == (ITEM_HELPER + 17) ||
                                       item->Type == ITEM_BOX_OF_LUCK;
    if ((config.bPickZen && IsMoneyItem(item)) ||
        (config.bPickJewel && !isEventTicketMaterial && GameLogic::Items::IsJewelItem(item)) ||
        (config.bPickAncient && IsAncientItem(item)) || (config.bPickExcellent && IsExcellentItem(item)) ||
        (config.iPickSocketMinimum > 0 && item->SocketCount >= config.iPickSocketMinimum))
    // [VEYLORA-CUSTOM END]
    {
        return true;
    }

    if (config.bPickExtraItems)
    {
        const std::wstring displayName = GetItemDisplayName(item);
        for (const auto& keyword : config.aExtraItems)
        {
            // [VEYLORA-CUSTOM START: Veylora modification]
            if (keyword.empty())
            {
                continue;
            }
            // [VEYLORA-CUSTOM END]
            if (displayName.find(keyword) != std::wstring::npos)
            {
                return true;
            }
        }
    }

    return false;
}
} // namespace GameLogic::Automation
