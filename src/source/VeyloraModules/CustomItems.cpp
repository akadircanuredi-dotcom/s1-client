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
    PlaceObjectModel(o, b);
    const auto pose = Engine::Object::Pose::World(o, b);
    if (pose == nullptr)
    {
        return;
    }

    vec3_t zero = {0.f, 0.f, 0.f};
    vec3_t bonePos;

    if (isShiningTail)
    {
        // Exact 1:1 values decoded from Takumi Data/av-code45.pak (item 12,83 "shiningtails"):
        // RGB (73, 196, 247) = (0.286f, 0.769f, 0.969f)
        vec3_t takumiColor;
        Vector(73.f / 255.f, 196.f / 255.f, 247.f / 255.f, takumiColor);

        // Dynamic particles: BITMAP_FIRE_HIK1_MONO (32394), scale 1.10, angle 100.0
        static constexpr int kDynamicBones[] = {10, 15, 23};
        for (int boneIdx : kDynamicBones)
        {
            if (boneIdx >= 0 && boneIdx < b->NumBones)
            {
                b->TransformPosition(pose[boneIdx], zero, bonePos);
                CreateParticle(BITMAP_FIRE_HIK1_MONO, bonePos, o->Angle, takumiColor, 0, 1.10f * o->Scale);
            }
        }

        // Static paw aura sprites: BITMAP_LIGHT_MARKS (32380), scale 0.40, angle 100.0
        static constexpr int kLightMarksBones[] = {56, 57, 58, 59, 60, 61, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73};
        for (int boneIdx : kLightMarksBones)
        {
            if (boneIdx >= 0 && boneIdx < b->NumBones)
            {
                b->TransformPosition(pose[boneIdx], zero, bonePos);
                CreateSprite(BITMAP_LIGHT_MARKS, bonePos, 0.40f * o->Scale, takumiColor, o, 100.f);
            }
        }

        // Static eye & neck jewel glow sprites: BITMAP_IMPACT (32292), scale 0.50, angle 100.0
        static constexpr int kImpactBones[] = {40, 81};
        for (int boneIdx : kImpactBones)
        {
            if (boneIdx >= 0 && boneIdx < b->NumBones)
            {
                b->TransformPosition(pose[boneIdx], zero, bonePos);
                CreateSprite(BITMAP_IMPACT, bonePos, 0.50f * o->Scale, takumiColor, o, 100.f);
            }
        }
        return;
    }

    // Ghost Horse has no particle rows in Takumi av-code45.pak (only mesh glow layers);
    // keep subtle spectral-blue bone flames & sparkles so both custom mounts match visually.
    struct GhostHorseBones
    {
        bool initialized = false;
        int hooves[4] = {-1, -1, -1, -1};
        int head = -1;
        int chest = -1;
    };
    static GhostHorseBones s_ghBones;
    if (!s_ghBones.initialized)
    {
        s_ghBones.initialized = true;
        s_ghBones.hooves[0] = b->FindBone("Bip01 L Foot");
        s_ghBones.hooves[1] = b->FindBone("Bip01 R Foot");
        s_ghBones.hooves[2] = b->FindBone("Bip01 L Hand");
        s_ghBones.hooves[3] = b->FindBone("Bip01 R Hand");
        s_ghBones.head = b->FindBone("Bip01 Head");
        s_ghBones.chest = b->FindBone("Bip01 Spine2");
    }

    const float pulse = 0.72f + 0.18f * std::sin(static_cast<float>(WorldTime * 0.004));
    vec3_t bodyGlow;
    vec3_t flameLight;
    vec3_t sparkLight;
    Vector(pulse * 0.25f, pulse * 0.60f, pulse * 1.0f, bodyGlow);
    Vector(0.18f, 0.52f, 1.0f, flameLight);
    Vector(0.45f, 0.78f, 1.0f, sparkLight);

    vec3_t bodyPos;
    if (s_ghBones.chest >= 0 && s_ghBones.chest < b->NumBones)
    {
        b->TransformPosition(pose[s_ghBones.chest], zero, bodyPos);
    }
    else
    {
        VectorCopy(o->Position, bodyPos);
        bodyPos[2] += 35.f * o->Scale;
    }
    CreateSprite(BITMAP_LIGHT, bodyPos, 1.65f * o->Scale, bodyGlow, o);

    for (int hoofIdx : s_ghBones.hooves)
    {
        if (hoofIdx < 0 || hoofIdx >= b->NumBones)
        {
            continue;
        }
        b->TransformPosition(pose[hoofIdx], zero, bonePos);
        CreateSprite(BITMAP_LIGHT_MARKS, bonePos, 0.45f * o->Scale, sparkLight, o, 100.f);
        if (rand_fps_check(2))
        {
            CreateParticle(BITMAP_FIRE_HIK1_MONO, bonePos, o->Angle, flameLight, 0, 0.90f * o->Scale);
        }
    }

    if (s_ghBones.head >= 0 && s_ghBones.head < b->NumBones)
    {
        b->TransformPosition(pose[s_ghBones.head], zero, bonePos);
        CreateSprite(BITMAP_IMPACT, bonePos, 0.45f * o->Scale, sparkLight, o, 100.f);
    }
}

void SpawnCustomWingEffects(int modelType, BMD* b, float (*bones)[3][4], OBJECT* ownerObj, OBJECT* wingObj)
{
    if (b == nullptr || bones == nullptr || ownerObj == nullptr || wingObj == nullptr || b->NumBones <= 1)
    {
        return;
    }

    const int itemType = Data::Items::ToItemType(modelType);
    const float pulse = 0.72f + 0.18f * std::sin(static_cast<float>(WorldTime * 0.004));
    vec3_t flameLight;
    vec3_t sparkLight;
    vec3_t glowLight;

    switch (itemType)
    {
    case ITEM_WING + 414: // Wings of Elysium (cyan-blue)
        Vector(0.22f, 0.78f, 1.0f, flameLight);
        Vector(0.65f, 0.92f, 1.0f, sparkLight);
        Vector(0.20f * pulse, 0.72f * pulse, 1.0f * pulse, glowLight);
        break;
    case ITEM_WING + 415: // Wings of Flame God (fiery crimson-orange)
        Vector(1.0f, 0.34f, 0.08f, flameLight);
        Vector(1.0f, 0.80f, 0.25f, sparkLight);
        Vector(1.0f * pulse, 0.32f * pulse, 0.08f * pulse, glowLight);
        break;
    case ITEM_WING + 416: // Wing of Celestial Body (emerald-gold)
        Vector(0.20f, 0.95f, 0.45f, flameLight);
        Vector(0.95f, 0.90f, 0.35f, sparkLight);
        Vector(0.22f * pulse, 0.85f * pulse, 0.40f * pulse, glowLight);
        break;
    case ITEM_WING + 417: // Wings of Annihilation (violet-magenta)
        Vector(0.82f, 0.22f, 1.0f, flameLight);
        Vector(1.0f, 0.55f, 0.95f, sparkLight);
        Vector(0.76f * pulse, 0.20f * pulse, 0.95f * pulse, glowLight);
        break;
    case ITEM_WING + 418: // Cloak of Dominator (royal crimson-gold)
        Vector(0.95f, 0.18f, 0.15f, flameLight);
        Vector(1.0f, 0.78f, 0.28f, sparkLight);
        Vector(0.90f * pulse, 0.22f * pulse, 0.16f * pulse, glowLight);
        break;
    case ITEM_WING + 419: // Wings of Other World (mystic violet-cyan)
        Vector(0.45f, 0.35f, 1.0f, flameLight);
        Vector(0.55f, 0.95f, 1.0f, sparkLight);
        Vector(0.40f * pulse, 0.38f * pulse, 1.0f * pulse, glowLight);
        break;
    case ITEM_WING + 420: // Cloak of Judgment (fiery amber-gold)
        Vector(1.0f, 0.62f, 0.12f, flameLight);
        Vector(1.0f, 0.92f, 0.45f, sparkLight);
        Vector(1.0f * pulse, 0.58f * pulse, 0.14f * pulse, glowLight);
        break;
    case ITEM_WING + 421: // Cloak of Isolation (frost steel-blue)
        Vector(0.32f, 0.62f, 0.98f, flameLight);
        Vector(0.72f, 0.88f, 1.0f, sparkLight);
        Vector(0.30f * pulse, 0.58f * pulse, 0.95f * pulse, glowLight);
        break;
    case ITEM_WING + 422: // Wings of Power (radiant white-violet/gold)
        Vector(0.88f, 0.76f, 1.0f, flameLight);
        Vector(1.0f, 0.92f, 0.65f, sparkLight);
        Vector(0.90f * pulse, 0.82f * pulse, 1.0f * pulse, glowLight);
        break;
    case ITEM_WING + 262: // Cloak of Death (ghostly purple-crimson)
        Vector(0.68f, 0.15f, 0.48f, flameLight);
        Vector(0.95f, 0.38f, 0.62f, sparkLight);
        Vector(0.62f * pulse, 0.14f * pulse, 0.44f * pulse, glowLight);
        break;
    case ITEM_WING + 263: // Wings of Chaos (blazing orange-red)
        Vector(1.0f, 0.30f, 0.06f, flameLight);
        Vector(1.0f, 0.72f, 0.18f, sparkLight);
        Vector(0.95f * pulse, 0.28f * pulse, 0.08f * pulse, glowLight);
        break;
    case ITEM_WING + 264: // Wings of Magic (arcane blue-violet)
        Vector(0.35f, 0.42f, 1.0f, flameLight);
        Vector(0.72f, 0.75f, 1.0f, sparkLight);
        Vector(0.32f * pulse, 0.40f * pulse, 0.98f * pulse, glowLight);
        break;
    case ITEM_WING + 265: // Wings of Life (radiant emerald-gold)
        Vector(0.28f, 0.95f, 0.38f, flameLight);
        Vector(0.95f, 0.92f, 0.38f, sparkLight);
        Vector(0.26f * pulse, 0.88f * pulse, 0.36f * pulse, glowLight);
        break;
    case ITEM_WING + 266: // Wings of Conqueror (imperial gold)
        Vector(1.0f, 0.75f, 0.18f, flameLight);
        Vector(1.0f, 0.95f, 0.55f, sparkLight);
        Vector(0.98f * pulse, 0.72f * pulse, 0.18f * pulse, glowLight);
        break;
    case ITEM_WING + 267: // Wings of Angel and Devil (warm gold + crimson)
        Vector(1.0f, 0.45f, 0.16f, flameLight);
        Vector(1.0f, 0.88f, 0.42f, sparkLight);
        Vector(0.96f * pulse, 0.42f * pulse, 0.18f * pulse, glowLight);
        break;
    default:
        return;
    }

    const int availBones = b->NumBones - 1;
    const int maxSamples = std::min(6, availBones);
    vec3_t zero = {0.f, 0.f, 0.f};
    vec3_t pos;

    for (int i = 0; i < maxSamples; ++i)
    {
        const int boneIdx = 1 + (i * availBones) / maxSamples;
        b->TransformPosition(bones[boneIdx], zero, pos, true);
        CreateSprite(BITMAP_LIGHT, pos, 0.75f * wingObj->Scale, glowLight, wingObj);
        if (rand_fps_check(3))
        {
            CreateParticle(BITMAP_FLAME, pos, ownerObj->Angle, flameLight, 0, 0.45f * wingObj->Scale);
        }
        if (rand_fps_check(4))
        {
            CreateParticle(BITMAP_SPARK, pos, ownerObj->Angle, sparkLight, 0, 0.65f * wingObj->Scale);
        }
    }
}
} // namespace VeyloraModules::CustomItems
