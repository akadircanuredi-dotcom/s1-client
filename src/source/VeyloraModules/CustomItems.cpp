#include "stdafx.h"
#include "VeyloraModules/CustomItems.h"

namespace VeyloraModules::CustomItems
{
bool IsCustomWingItem(int itemType)
{
    if (itemType >= CustomWingLv25First && itemType <= CustomWingLv25Last)
    {
        return true;
    }

    if (itemType >= CustomWingLv4First && itemType <= CustomWingLv4Last)
    {
        return true;
    }

    return itemType == CustomWingPower;
}

bool IsCustomWingModel(int modelType)
{
    return Data::Items::IsItemModelSlot(modelType) && IsCustomWingItem(Data::Items::ToItemType(modelType));
}

bool IsCustomMountItem(int itemType)
{
    return itemType == CustomMountGhostHorse || itemType == CustomMountShiningTail;
}

bool IsCustomMountModel(int modelType)
{
    return Data::Items::IsItemModelSlot(modelType) && IsCustomMountItem(Data::Items::ToItemType(modelType));
}

int DecodeViewportWing(const BYTE* equipment)
{
    if (equipment == nullptr)
    {
        return -1;
    }

    const int code = (equipment[16] >> 1) & 0x0F;
    if (code >= 1 && code <= 6)
    {
        return Data::Items::ToModelSlot(ITEM_WING + 261 + code);
    }

    if (code >= 7 && code <= 14)
    {
        return Data::Items::ToModelSlot(ITEM_WING + 407 + code);
    }

    if (code == 15)
    {
        return Data::Items::ToModelSlot(CustomWingPower);
    }

    return -1;
}

int DecodeViewportMount(const BYTE* equipment)
{
    if (equipment == nullptr)
    {
        return -1;
    }

    const int code = (equipment[15] >> 2) & 0x07;
    if (code == 1)
    {
        return Data::Items::ToModelSlot(CustomMountGhostHorse);
    }

    if (code == 2)
    {
        return Data::Items::ToModelSlot(CustomMountShiningTail);
    }

    return -1;
}
} // namespace VeyloraModules::CustomItems
