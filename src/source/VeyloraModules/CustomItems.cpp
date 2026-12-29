#include "stdafx.h"
#include "VeyloraModules/CustomItems.h"

#include <algorithm>
#include <cmath>

#include "Engine/AI/ZzzAI.h"
#include "Engine/Object/Movement/FrameTime.h"
#include "Engine/Object/ObjectPose.h"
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
    if (o == nullptr || !o->Live || o->Alpha < 0.1f || Models == nullptr)
    {
        return;
    }

    BMD* b = &Models[o->Type];
    if (b == nullptr || b->NumBones <= 0)
    {
        return;
    }

    const bool isShiningTail = (Data::Items::ToItemType(o->Type) == CustomMountShiningTail);
    const int slot = isShiningTail ? 0 : 1;

    struct MountEffectBones
    {
        bool initialized = false;
        int paws[4] = {-1, -1, -1, -1};
        int head = -1;
        int chest = -1;
    };
    static MountEffectBones s_bones[2];
    MountEffectBones& bones = s_bones[slot];
    if (!bones.initialized)
    {
        bones.initialized = true;
        if (isShiningTail)
        {
            bones.paws[0] = b->FindBone("Bip001 L Foot");
            bones.paws[1] = b->FindBone("Bip001 R Foot");
            bones.paws[2] = b->FindBone("Bip001 L Hand");
            bones.paws[3] = b->FindBone("Bip001 R Hand");
            bones.head = b->FindBone("Bip001 Head");
            bones.chest = b->FindBone("Bip001 Spine2");
        }
        else
        {
            bones.paws[0] = b->FindBone("Bip01 L Foot");
            bones.paws[1] = b->FindBone("Bip01 R Foot");
            bones.paws[2] = b->FindBone("Bip01 L Hand");
            bones.paws[3] = b->FindBone("Bip01 R Hand");
            bones.head = b->FindBone("Bip01 Head");
            bones.chest = b->FindBone("Bip01 Spine2");
        }
    }

    PlaceObjectModel(o, b);
    const auto pose = Engine::Object::Pose::World(o, b);
    if (pose == nullptr)
    {
        return;
    }

    const float pulse = 0.72f + 0.18f * std::sin(static_cast<float>(WorldTime * 0.004));
    vec3_t zero = {0.f, 0.f, 0.f};
    vec3_t bonePos;
    vec3_t bodyGlow;
    vec3_t pawGlow;
    vec3_t flameLight;
    vec3_t sparkLight;

    if (isShiningTail)
    {
        Vector(pulse * 0.38f, pulse * 0.80f, pulse * 1.0f, bodyGlow);
        Vector(pulse * 0.35f, pulse * 0.82f, pulse * 1.0f, pawGlow);
        Vector(0.30f, 0.78f, 1.0f, flameLight);
        Vector(0.65f, 0.92f, 1.0f, sparkLight);
    }
    else
    {
        Vector(pulse * 0.25f, pulse * 0.60f, pulse * 1.0f, bodyGlow);
        Vector(pulse * 0.22f, pulse * 0.58f, pulse * 1.0f, pawGlow);
        Vector(0.18f, 0.52f, 1.0f, flameLight);
        Vector(0.45f, 0.78f, 1.0f, sparkLight);
    }

    vec3_t bodyPos;
    if (bones.chest >= 0 && bones.chest < b->NumBones)
    {
        b->TransformPosition(pose[bones.chest], zero, bodyPos);
    }
    else
    {
        VectorCopy(o->Position, bodyPos);
        bodyPos[2] += 35.f * o->Scale;
    }
    CreateSprite(BITMAP_LIGHT, bodyPos, 1.85f * o->Scale, bodyGlow, o);

    for (int pawIdx : bones.paws)
    {
        if (pawIdx < 0 || pawIdx >= b->NumBones)
        {
            continue;
        }
        b->TransformPosition(pose[pawIdx], zero, bonePos);
        CreateSprite(BITMAP_LIGHT, bonePos, 0.90f * o->Scale, pawGlow, o);
        if (rand_fps_check(2))
        {
            CreateParticle(BITMAP_FLAME, bonePos, o->Angle, flameLight, 0, 0.58f * o->Scale);
        }
        if (rand_fps_check(3))
        {
            CreateParticle(BITMAP_SPARK, bonePos, o->Angle, sparkLight, 0, 0.72f * o->Scale);
        }
    }

    if (bones.head >= 0 && bones.head < b->NumBones)
    {
        b->TransformPosition(pose[bones.head], zero, bonePos);
        CreateSprite(BITMAP_LIGHT, bonePos, 1.15f * o->Scale, pawGlow, o);
        if (rand_fps_check(4))
        {
            CreateParticle(BITMAP_SPARK, bonePos, o->Angle, sparkLight, 0, 0.60f * o->Scale);
        }
    }
}
} // namespace VeyloraModules::CustomItems
