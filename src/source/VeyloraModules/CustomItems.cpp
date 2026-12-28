#include "stdafx.h"
#include "VeyloraModules/CustomItems.h"

#include <algorithm>
#include <cmath>

#include "Engine/AI/ZzzAI.h"
#include "Engine/Object/Movement/FrameTime.h"
#include "Engine/Object/ZzzObject.h"
#include "Render/Effects/ZzzEffect.h"
#include "Render/Models/ZzzBMD.h"
#include "Render/Terrain/ZzzLodTerrain.h"
#include "Render/Textures/ZzzTexture.h"

extern double WorldTime;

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

void UpdateSafeZoneMountFollow(OBJECT* o, BMD* b)
{
    if (o == nullptr || o->Owner == nullptr || b == nullptr)
    {
        return;
    }

    o->Alpha = 1.f;
    o->Scale = 0.65f;
    o->Live = o->Owner->Live;

    const float dx = o->Owner->Position[0] - o->Position[0];
    const float dy = o->Owner->Position[1] - o->Position[1];
    const float dist = std::sqrt(dx * dx + dy * dy);

    int desiredAction = 0;
    if (dist > 500.f)
    {
        o->Position[0] = o->Owner->Position[0] - 80.f;
        o->Position[1] = o->Owner->Position[1] - 80.f;
        VectorCopy(o->Owner->Angle, o->Angle);
    }
    else if (dist > 110.f)
    {
        const float targetAngle = CreateAngle(o->Position[0], o->Position[1], o->Owner->Position[0], o->Owner->Position[1]);
        o->Angle[2] = TurnAngle2(o->Angle[2], targetAngle, 20.f);
        const float step = std::min(dist - 90.f, 8.f * FPS_ANIMATION_FACTOR);
        const float invDist = 1.f / dist;
        o->Position[0] += dx * invDist * step;
        o->Position[1] += dy * invDist * step;
        desiredAction = 1;
        o->Velocity = 0.45f;
    }
    else
    {
        o->Velocity = 0.25f;
    }

    o->Position[2] = RequestTerrainHeight(o->Position[0], o->Position[1]);
    if (b->NumBones > 7)
    {
        b->BoneHead = 7;
    }
    if (b->NumActions > 0)
    {
        SetAction(o, std::min(desiredAction, static_cast<int>(b->NumActions) - 1));
    }
}

void RenderCustomMount(const OBJECT* o, bool cloakedOutline)
{
    if (o == nullptr)
    {
        return;
    }

    if (cloakedOutline)
    {
        RenderObject(o, false, 0, true);
        return;
    }

    if (!Calc_RenderObject(o, false, 0, nullptr, nullptr))
    {
        return;
    }

    const bool useGlobalTransform = !o->EnableBoneMatrix || o->BoneTransform == nullptr;
    vec3_t light = {1.f, 1.f, 1.f};
    RenderPartObject(o, o->Type, nullptr, light, o->Alpha, 0, 0, 0, useGlobalTransform, false, false, 0,
                     RENDER_TEXTURE);
}

void SpawnCustomMountEffects(OBJECT* o)
{
    if (o == nullptr || !o->Live || o->Alpha < 0.1f)
    {
        return;
    }

    const float pulse = 0.72f + 0.18f * std::sin(static_cast<float>(WorldTime * 0.004));
    vec3_t light;
    vec3_t pos;
    VectorCopy(o->Position, pos);
    pos[2] += 35.f * o->Scale;

    if (Data::Items::ToItemType(o->Type) == CustomMountShiningTail)
    {
        Vector(pulse * 0.45f, pulse * 0.78f, pulse * 1.0f, light);
        CreateSprite(BITMAP_LIGHT, pos, 2.2f * o->Scale, light, o);
    }
    else
    {
        Vector(pulse * 0.30f, pulse * 0.65f, pulse * 1.0f, light);
        CreateSprite(BITMAP_LIGHT, pos, 2.0f * o->Scale, light, o);
    }
}
} // namespace VeyloraModules::CustomItems
