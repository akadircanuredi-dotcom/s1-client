#include "stdafx.h"
#include "VeyloraModules/PlayerOverheadOverlay.h"

#include "Camera/CameraProjection.h"
#include "Camera/CameraState.h"
#include "Engine/Object/ZzzCharacter.h"
#include "Network/Server/WSclient.h"
#include "Render/Text/CUIRenderText.h"
#include "Render/Textures/ZzzOpenglUtil.h"
#include "Render/Textures/ZzzTexture.h"

#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace VeyloraModules
{
namespace
{
struct OverheadEntry
{
    std::uint8_t vipTier = 0;
    std::uint8_t titleTier = 0;
    std::uint8_t auraTier = 0;
};

constexpr GLuint kTexVipSilver = 33991;
constexpr GLuint kTexVipGold = 33992;

std::mutex g_overheadMutex;
std::unordered_map<std::uint16_t, OverheadEntry> g_overheadMap;
std::chrono::steady_clock::time_point g_lastRequestTime{};
bool g_texturesLoaded = false;

enum class OvLang
{
    En,
    Tr,
    Ru,
    Pl,
    Es,
    Pt,
};

OvLang DetectOverheadLanguage()
{
    std::string lang;
    lang.reserve(g_strSelectedML.size());
    for (wchar_t ch : g_strSelectedML)
    {
        lang.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (lang.rfind("tr", 0) == 0 || lang.find("tur") != std::string::npos)
        return OvLang::Tr;
    if (lang.rfind("ru", 0) == 0 || lang.find("rus") != std::string::npos)
        return OvLang::Ru;
    if (lang.rfind("pl", 0) == 0 || lang.find("pol") != std::string::npos)
        return OvLang::Pl;
    if (lang.rfind("es", 0) == 0 || lang.find("spa") != std::string::npos)
        return OvLang::Es;
    if (lang.rfind("pt", 0) == 0 || lang.find("por") != std::string::npos)
        return OvLang::Pt;
    return OvLang::En;
}

const wchar_t* TitleText(std::uint8_t tier, OvLang lang)
{
    const std::size_t idx = tier <= 6 ? static_cast<std::size_t>(tier) : 0;
    static constexpr std::array<const wchar_t*, 7> kEn = {
        L"Noob", L"Scout", L"Guard", L"Fighter", L"Professional", L"Warlord", L"Legend"};
    static constexpr std::array<const wchar_t*, 7> kTr = {
        L"Acemi", L"Gözcü", L"Muhafız", L"Savaşçı", L"Profesyonel", L"Savaş Lordu", L"Efsane"};
    static constexpr std::array<const wchar_t*, 7> kRu = {
        L"Новичок", L"Разведчик", L"Страж", L"Боец", L"Профессионал", L"Полководец", L"Легенда"};
    static constexpr std::array<const wchar_t*, 7> kPl = {
        L"Nowicjusz", L"Zwiadowca", L"Strażnik", L"Wojownik", L"Profesjonalista", L"Władca Wojny", L"Legenda"};
    static constexpr std::array<const wchar_t*, 7> kEs = {
        L"Novato", L"Explorador", L"Guardián", L"Luchador", L"Profesional", L"Señor de Guerra", L"Leyenda"};
    static constexpr std::array<const wchar_t*, 7> kPt = {
        L"Novato", L"Batedor", L"Guardião", L"Lutador", L"Profissional", L"Senhor da Guerra", L"Lenda"};

    switch (lang)
    {
    case OvLang::Tr:
        return kTr[idx];
    case OvLang::Ru:
        return kRu[idx];
    case OvLang::Pl:
        return kPl[idx];
    case OvLang::Es:
        return kEs[idx];
    case OvLang::Pt:
        return kPt[idx];
    default:
        return kEn[idx];
    }
}

void ApplyTitleColor(std::uint8_t tier)
{
    switch (tier)
    {
    case 6: // Legend - Radiant Gold
        g_pRenderText->SetTextColor(255, 215, 70, 255);
        break;
    case 5: // Warlord - Crimson Orange
        g_pRenderText->SetTextColor(255, 118, 66, 255);
        break;
    case 4: // Professional - Emerald Cyan (matches reference vibe)
        g_pRenderText->SetTextColor(80, 240, 200, 255);
        break;
    case 3: // Fighter - Sky Blue
        g_pRenderText->SetTextColor(100, 195, 255, 255);
        break;
    case 2: // Guard - Crisp Mint
        g_pRenderText->SetTextColor(125, 232, 132, 255);
        break;
    case 1: // Scout - Pale Aqua
        g_pRenderText->SetTextColor(190, 222, 255, 255);
        break;
    default: // Noob - Soft Silver Gray
        g_pRenderText->SetTextColor(195, 200, 210, 255);
        break;
    }
}

void EnsureTextures()
{
    if (g_texturesLoaded)
    {
        return;
    }

    g_texturesLoaded = true;
    LoadBitmap(L"Interface\\Veylora\\vip_silver.tga", kTexVipSilver, GL_LINEAR, GL_CLAMP_TO_EDGE, false);
    LoadBitmap(L"Interface\\Veylora\\vip_gold.tga", kTexVipGold, GL_LINEAR, GL_CLAMP_TO_EDGE, false);
}
} // namespace

void OnOverheadInfoPacket(const BYTE* data, int size)
{
    // C2 <hiLen> <loLen> 0xFA 0x17 <count> [uint16 id LE, byte vipTier, byte titleTier, byte auraTier]...
    if (data == nullptr || size < 6 || data[0] != 0xC2 || data[3] != 0xFA || data[4] != 0x17)
    {
        return;
    }

    const int count = static_cast<int>(data[5]);
    int offset = 6;
    std::lock_guard<std::mutex> lock(g_overheadMutex);
    for (int i = 0; i < count && offset + 5 <= size; ++i)
    {
        const std::uint16_t id =
            static_cast<std::uint16_t>(data[offset]) | (static_cast<std::uint16_t>(data[offset + 1]) << 8);
        const std::uint8_t vipTier = data[offset + 2];
        const std::uint8_t titleTier = data[offset + 3];
        const std::uint8_t auraTier = data[offset + 4];
        g_overheadMap[id] = OverheadEntry{vipTier, titleTier, auraTier};
        offset += 5;
    }
}

void TickOverheadInfoRequests()
{
    if (SceneFlag != MAIN_SCENE || Hero == nullptr)
    {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (g_lastRequestTime.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - g_lastRequestTime).count() < 3500)
    {
        return;
    }

    g_lastRequestTime = now;
    if (SocketClient != nullptr)
    {
        BYTE pkt[4] = {0xC1, 0x04, 0xFA, 0x16};
        SocketClient->Send(pkt, static_cast<int32_t>(sizeof(pkt)));
    }
}

void RenderOverheadBadgeAndTitle(const CHARACTER* owner, int centerX, int topY)
{
    if (owner == nullptr || owner->Object.Kind != KIND_PLAYER)
    {
        return;
    }

    OverheadEntry entry{};
    {
        std::lock_guard<std::mutex> lock(g_overheadMutex);
        const auto it = g_overheadMap.find(static_cast<std::uint16_t>(owner->Key));
        if (it == g_overheadMap.end())
        {
            return;
        }
        entry = it->second;
    }

    EnsureTextures();

    const OvLang lang = DetectOverheadLanguage();
    const wchar_t* title = TitleText(entry.titleTier, lang);

    // Draw shadowed title centered directly above the overhead name box
    const int titleWidth = 140;
    const int titleHeight = 14;
    const int titleX = centerX - titleWidth / 2;
    const int titleY = topY - titleHeight - 2;

    g_pRenderText->SetFont(g_hFontBold);
    g_pRenderText->SetBgColor(0, 0, 0, 0);
    g_pRenderText->SetTextColor(0, 0, 0, 235);
    g_pRenderText->RenderText(titleX + 1, titleY + 1, title, titleWidth, titleHeight, RT3_SORT_CENTER);
    g_pRenderText->RenderText(titleX - 1, titleY, title, titleWidth, titleHeight, RT3_SORT_CENTER);
    ApplyTitleColor(entry.titleTier);
    g_pRenderText->RenderText(titleX, titleY, title, titleWidth, titleHeight, RT3_SORT_CENTER);
    g_pRenderText->SetFont(g_hFont);

    // Draw Silver / Gold VIP winged shield emblem centered above the title (virtual 640x480 space matches WorldToScreen & RenderText)
    if (entry.vipTier == 1 || entry.vipTier == 2)
    {
        const GLuint texId = entry.vipTier == 2 ? kTexVipGold : kTexVipSilver;
        const float badgeW = 36.f;
        const float badgeH = 18.f;
        const float bx = static_cast<float>(centerX) - badgeW * 0.5f;
        const float by = static_cast<float>(titleY) - badgeH - 1.f;
        EnableAlphaTest();
        glColor4f(1.f, 1.f, 1.f, 1.f);
        RenderBitmap(texId, bx, by, badgeW, badgeH, 0.f, 0.f, 1.f, 1.f, true, true, 0.f);
    }
}

void RenderAllOverheadBadgesAndTitles()
{
    if (SceneFlag != MAIN_SCENE)
    {
        return;
    }

    for (int i = 0; i < MAX_CHARACTERS_CLIENT; ++i)
    {
        const CHARACTER* c = &CharactersClient[i];
        const OBJECT* o = &c->Object;
        if (!o->Live || o->Kind != KIND_PLAYER)
        {
            continue;
        }

        vec3_t pos;
        VectorCopy(o->Position, pos);
        pos[2] += o->BoundingBoxMax[2] + 60.f;

        int sx = 0;
        int sy = 0;
        CameraProjection::WorldToScreen(g_Camera, pos, &sx, &sy);
        if (sx < -80 || sx > 720 || sy < -80 || sy > 560)
        {
            continue;
        }

        RenderOverheadBadgeAndTitle(c, sx, sy - 18);
    }
}

namespace
{
void LerpRgb(const float a[3], const float b[3], float t, float out[3])
{
    const float s = 0.5f - 0.5f * std::cos(t * 3.14159265f);
    out[0] = a[0] + (b[0] - a[0]) * s;
    out[1] = a[1] + (b[1] - a[1]) * s;
    out[2] = a[2] + (b[2] - a[2]) * s;
}
} // namespace

bool GetCharacterAuraColor(std::uint16_t key, float outRgb[3])
{
    if (outRgb == nullptr)
    {
        return false;
    }

    std::uint8_t tier = 0;
    {
        std::lock_guard<std::mutex> lock(g_overheadMutex);
        const auto it = g_overheadMap.find(key);
        if (it == g_overheadMap.end() || it->second.auraTier == 0)
        {
            return false;
        }
        tier = it->second.auraTier;
    }

    static const auto kStart = std::chrono::steady_clock::now();
    const double elapsedSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - kStart).count();
    static constexpr double kStepSec = 4.5; // Smooth ~4.5s transition per color stage

    static constexpr float kBase[3] = {0.0f, 0.0f, 0.0f};
    static constexpr float kGold[3] = {1.0f, 0.84f, 0.22f};
    static constexpr float kViolet[3] = {0.70f, 0.44f, 1.0f};
    static constexpr float kCrimson[3] = {1.0f, 0.14f, 0.10f};

    if (tier == 1)
    {
        const double phase = std::fmod(elapsedSec / kStepSec, 2.0);
        if (phase < 1.0)
            LerpRgb(kBase, kGold, static_cast<float>(phase), outRgb);
        else
            LerpRgb(kGold, kBase, static_cast<float>(phase - 1.0), outRgb);
        return true;
    }

    if (tier == 2)
    {
        const double phase = std::fmod(elapsedSec / kStepSec, 3.0);
        if (phase < 1.0)
            LerpRgb(kBase, kGold, static_cast<float>(phase), outRgb);
        else if (phase < 2.0)
            LerpRgb(kGold, kViolet, static_cast<float>(phase - 1.0), outRgb);
        else
            LerpRgb(kViolet, kBase, static_cast<float>(phase - 2.0), outRgb);
        return true;
    }

    // Tier 3: Standard -> Gold -> Violet -> Crimson -> Standard (matches reference frames)
    const double phase = std::fmod(elapsedSec / kStepSec, 4.0);
    if (phase < 1.0)
        LerpRgb(kBase, kGold, static_cast<float>(phase), outRgb);
    else if (phase < 2.0)
        LerpRgb(kGold, kViolet, static_cast<float>(phase - 1.0), outRgb);
    else if (phase < 3.0)
        LerpRgb(kViolet, kCrimson, static_cast<float>(phase - 2.0), outRgb);
    else
        LerpRgb(kCrimson, kBase, static_cast<float>(phase - 3.0), outRgb);
    return true;
}

bool GetCharacterAuraColorByOwner(const OBJECT* ownerObj, float outRgb[3])
{
    if (ownerObj == nullptr || outRgb == nullptr)
    {
        return false;
    }

    for (int i = 0; i < MAX_CHARACTERS_CLIENT; ++i)
    {
        const CHARACTER* c = &CharactersClient[i];
        if (c->Object.Live && &c->Object == ownerObj)
        {
            return GetCharacterAuraColor(static_cast<std::uint16_t>(c->Key), outRgb);
        }
    }

    return false;
}
} // namespace VeyloraModules
