#include "stdafx.h"
#include "VeyloraModules/ResetSkillWindow.h"

#include "Audio/DSPlaySound.h"
#include "Core/Globals/InterfaceList.h"
#include "Network/Server/WSclient.h"
#include "UI/Core/WindowSystem.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlDraggable.h"
#include "UI/RmlBridge/RmlPointer.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <string>

namespace VeyloraModules
{
namespace
{
enum class RsLang
{
    En,
    Tr,
    Ru,
    Pl,
    Es,
    Pt,
};

RsLang DetectRsLanguage()
{
    std::string lang;
    lang.reserve(g_strSelectedML.size());
    for (wchar_t ch : g_strSelectedML)
    {
        lang.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (lang.rfind("tr", 0) == 0 || lang.find("tur") != std::string::npos)
        return RsLang::Tr;
    if (lang.rfind("ru", 0) == 0 || lang.find("rus") != std::string::npos)
        return RsLang::Ru;
    if (lang.rfind("pl", 0) == 0 || lang.find("pol") != std::string::npos)
        return RsLang::Pl;
    if (lang.rfind("es", 0) == 0 || lang.find("spa") != std::string::npos)
        return RsLang::Es;
    if (lang.rfind("pt", 0) == 0 || lang.find("por") != std::string::npos)
        return RsLang::Pt;
    return RsLang::En;
}

const char* SkillName(int idx, RsLang lang)
{
    static constexpr std::array<const char*, 8> kEn = {
        "Damage Increase",
        "Excellent Damage Rate",
        "Double Damage Rate",
        "Attack Success Rate",
        "Ignore Defense Rate",
        "Max Life Increase",
        "Reflect Rate",
        "Defense Success Rate",
    };
    static constexpr std::array<const char*, 8> kTr = {
        "Hasar Artışı",
        "Excellent Hasar Şansı",
        "Çift Hasar Şansı",
        "Saldırı İsabet Oranı",
        "Defans Yoksayma",
        "Maks. Can (HP) Artışı",
        "Yansıtma (Reflect) Oranı",
        "Savunma Başarı Oranı",
    };
    static constexpr std::array<const char*, 8> kRu = {
        "Увеличение урона",
        "Шанс Exc. урона",
        "Шанс двойного урона",
        "Успех атаки",
        "Игнорирование защиты",
        "Увеличение Max HP",
        "Шанс отражения (Reflect)",
        "Успех защиты",
    };
    static constexpr std::array<const char*, 8> kPl = {
        "Wzrost obrażeń",
        "Szansa Exc. DMG",
        "Szansa 2x DMG",
        "Celność ataku",
        "Ignorowanie obrony",
        "Wzrost Max HP",
        "Szansa odbicia",
        "Unik / Obrona",
    };
    static constexpr std::array<const char*, 8> kEs = {
        "Aumento de daño",
        "Tasa daño Exc.",
        "Tasa daño doble",
        "Precisión de ataque",
        "Ignorar defensa",
        "Aumento Max HP",
        "Tasa reflejo",
        "Tasa éxito defensa",
    };
    static constexpr std::array<const char*, 8> kPt = {
        "Aumento de dano",
        "Taxa dano Exc.",
        "Taxa dano duplo",
        "Precisão de ataque",
        "Ignorar defesa",
        "Aumento Max HP",
        "Taxa reflexo",
        "Taxa sucesso defesa",
    };

    if (idx < 0 || idx >= 8)
        return "";
    switch (lang)
    {
    case RsLang::Tr:
        return kTr[static_cast<std::size_t>(idx)];
    case RsLang::Ru:
        return kRu[static_cast<std::size_t>(idx)];
    case RsLang::Pl:
        return kPl[static_cast<std::size_t>(idx)];
    case RsLang::Es:
        return kEs[static_cast<std::size_t>(idx)];
    case RsLang::Pt:
        return kPt[static_cast<std::size_t>(idx)];
    default:
        return kEn[static_cast<std::size_t>(idx)];
    }
}

float PerLevelPct(int idx)
{
    static constexpr std::array<float, 8> kPct = {1.5f, 1.0f, 1.0f, 2.0f, 0.5f, 1.5f, 0.5f, 2.0f};
    return (idx >= 0 && idx < 8) ? kPct[static_cast<std::size_t>(idx)] : 0.f;
}
} // namespace

CResetSkillWindow::CResetSkillWindow() = default;

CResetSkillWindow::~CResetSkillWindow()
{
    Release();
}

bool CResetSkillWindow::Create(mu::ui::window::CManager* pNewUIMng)
{
    if (pNewUIMng == nullptr)
        return false;

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_VEYLORA_RESETSKILLS, this);
    Show(false);
    return true;
}

void CResetSkillWindow::Release()
{
    m_RmlView.Release();
    if (m_pNewUIMng != nullptr)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = nullptr;
    }
}

void CResetSkillWindow::OnRmlBuilt()
{
    if (auto* doc = m_RmlView.Document())
    {
        if (auto* grip = doc->GetElementById("drag_strip"))
        {
            UI::RmlBridge::MakeDraggable(grip, doc);
        }
    }
}

bool CResetSkillWindow::UpdateMouseEvent()
{
    return !(IsVisible() && UI::RmlBridge::IsPointerOver(m_RmlView.Document()));
}

bool CResetSkillWindow::UpdateKeyEvent()
{
    if (IsVisible() && mu::ui::window::IsPress(VK_ESCAPE))
    {
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_RESETSKILLS);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }
    return true;
}

bool CResetSkillWindow::Update()
{
    if (m_pendingClose)
    {
        m_pendingClose = false;
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_RESETSKILLS);
        return true;
    }

    if (!IsVisible())
    {
        if (m_RmlView.Document() != nullptr)
            UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), false);
        return true;
    }

    m_RmlView.Ensure();
    if (m_RmlView.Document() == nullptr)
        return true;
    if (m_dirty)
    {
        RebuildModel();
        m_dirty = false;
    }
    UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), true);
    return true;
}

bool CResetSkillWindow::Render()
{
    return true;
}

float CResetSkillWindow::GetLayerDepth()
{
    return LayerDepth;
}

float CResetSkillWindow::GetKeyEventOrder()
{
    return 10.f;
}

void CResetSkillWindow::OpenningProcess()
{
    m_dirty = true;
    RequestState();
}

void CResetSkillWindow::ClosingProcess()
{
    if (m_RmlView.Document() != nullptr)
        UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), false);
}

void CResetSkillWindow::RequestState()
{
    if (SocketClient != nullptr)
    {
        BYTE pkt[4] = {0xC1, 0x04, 0xFA, 0x18};
        SocketClient->Send(pkt, static_cast<int32_t>(sizeof(pkt)));
    }
}

void CResetSkillWindow::HandleResetSkillPacket(const BYTE* data, int size)
{
    // C1 12 0xFA 0x19 <status> <availLo> <availHi> <auraTier> <s0..s7> <totalResetsLo> <totalResetsHi>
    if (data == nullptr || size < 18 || data[0] != 0xC1 || data[2] != 0xFA || data[3] != 0x19)
        return;

    m_lastStatus = data[4];
    m_available = static_cast<std::uint16_t>(data[5]) | (static_cast<std::uint16_t>(data[6]) << 8);
    m_auraTier = data[7];
    for (int i = 0; i < 8; ++i)
    {
        m_levels[static_cast<std::size_t>(i)] = data[8 + i];
    }
    m_totalResets = static_cast<std::uint16_t>(data[16]) | (static_cast<std::uint16_t>(data[17]) << 8);
    m_dirty = true;
}

void CResetSkillWindow::BindRmlModel(Rml::DataModelConstructor& c, ResetSkillRmlModel& model)
{
    if (auto s = c.RegisterStruct<ResetSkillEntryRml>())
    {
        s.RegisterMember("index", &ResetSkillEntryRml::index);
        s.RegisterMember("name", &ResetSkillEntryRml::name);
        s.RegisterMember("bonus_text", &ResetSkillEntryRml::bonusText);
        s.RegisterMember("level_text", &ResetSkillEntryRml::levelText);
        s.RegisterMember("can_upgrade", &ResetSkillEntryRml::canUpgrade);
        s.RegisterMember("btn_label", &ResetSkillEntryRml::btnLabel);
    }
    c.RegisterArray<std::vector<ResetSkillEntryRml>>();

    c.Bind("title", &model.title);
    c.Bind("summary_text", &model.summaryText);
    c.Bind("aura_text", &model.auraText);
    c.Bind("rule_text", &model.ruleText);
    c.Bind("status_text", &model.statusText);
    c.Bind("skills", &model.skills);

    c.BindEventCallback("rs_close", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        m_pendingClose = true;
    });
    c.BindEventCallback("rs_upgrade", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (args.empty() || SocketClient == nullptr)
            return;
        const int idx = args[0].Get<int>();
        if (idx < 0 || idx >= 8)
            return;
        BYTE pkt[5] = {0xC1, 0x05, 0xFA, 0x1A, static_cast<BYTE>(idx)};
        SocketClient->Send(pkt, static_cast<int32_t>(sizeof(pkt)));
        PlayBuffer(SOUND_CLICK01);
    });
}

void CResetSkillWindow::RebuildModel()
{
    auto& m = m_RmlView.GetModel();
    const RsLang lang = DetectRsLanguage();

    char buf[160]{};
    const int minLvl = *std::min_element(m_levels.begin(), m_levels.end());

    switch (lang)
    {
    case RsLang::Tr:
        m.title = "RESET YETENEK AGACI (F5)";
        std::snprintf(buf, sizeof(buf), "Mevcut Puan: %u   |   Toplam Reset: %u", m_available, m_totalResets);
        m.summaryText = buf;
        m.ruleText = "Maks. seviye: 12  |  Yetenekler arasi fark en fazla 3 seviye olabilir.";
        m.btnClose = "Kapat";
        break;
    case RsLang::Ru:
        m.title = "ДЕРЕВО РЕСЕТ-СКИЛЛОВ (F5)";
        std::snprintf(buf, sizeof(buf), "Свободно очков: %u   |   Всего ресетов: %u", m_available, m_totalResets);
        m.summaryText = buf;
        m.ruleText = "Макс. ур.: 12  |  Разница между скиллами не более 3 ур.";
        m.btnClose = "Закрыть";
        break;
    default:
        m.title = "RESET SKILL TREE (F5)";
        std::snprintf(buf, sizeof(buf), "Available Points: %u   |   Total Resets: %u", m_available, m_totalResets);
        m.summaryText = buf;
        m.ruleText = "Max level: 12  |  Max difference between skills: 3 levels.";
        m.btnClose = "Close";
        break;
    }

    const char* auraNamesEn[4] = {"Aura: None (8 pts to unlock)", "Aura: Tier 1 (Gold)", "Aura: Tier 2 (Gold-Violet)", "Aura: Tier 3 (Gold-Violet-Crimson)"};
    const char* auraNamesTr[4] = {"Aura: Yok (8 puan gerekli)", "Aura: Kademe 1 (Altin)", "Aura: Kademe 2 (Altin-Mor)", "Aura: Kademe 3 (Altin-Mor-Kizil)"};
    const char* auraNamesRu[4] = {"Аура: Нет (нужно 8 очк.)", "Аура: 1 ур. (Золотая)", "Аура: 2 ур. (Золото-Фиолет)", "Аура: 3 ур. (Золото-Фиолет-Алая)"};
    const int at = m_auraTier <= 3 ? static_cast<int>(m_auraTier) : 0;
    m.auraText = (lang == RsLang::Tr) ? auraNamesTr[at] : (lang == RsLang::Ru) ? auraNamesRu[at] : auraNamesEn[at];

    m.statusText.clear();
    if (m_lastStatus == 2)
        m.statusText = (lang == RsLang::Ru) ? "Недостаточно очков!" : (lang == RsLang::Tr) ? "Yetersiz puan!" : "Not enough Reset Points!";
    else if (m_lastStatus == 3)
        m.statusText = (lang == RsLang::Ru) ? "Макс. уровень!" : (lang == RsLang::Tr) ? "Maks. seviye!" : "Skill is already at max level!";
    else if (m_lastStatus == 4)
        m.statusText = (lang == RsLang::Ru) ? "Разница между скиллами макс. 3 ур.!" : (lang == RsLang::Tr) ? "Yetenekler arasi fark en fazla 3 olabilir!" : "Max level gap between skills is 3!";

    m.skills.clear();
    m.skills.reserve(8);
    for (int i = 0; i < 8; ++i)
    {
        ResetSkillEntryRml e;
        e.index = i;
        e.name = SkillName(i, lang);
        const int lv = m_levels[static_cast<std::size_t>(i)];
        std::snprintf(buf, sizeof(buf), "+%.1f%%", PerLevelPct(i) * static_cast<float>(lv));
        e.bonusText = buf;
        std::snprintf(buf, sizeof(buf), "%d / 12", lv);
        e.levelText = buf;
        e.canUpgrade = m_available > 0 && lv < 12 && (lv + 1 - minLvl) <= 3;
        e.btnLabel = "+1";
        m.skills.push_back(std::move(e));
    }

    for (const char* key : {"title", "summary_text", "aura_text", "rule_text", "status_text", "skills"})
    {
        m_RmlView.MarkDirty(key);
    }
}

void OnResetSkillPacket(const BYTE* data, int size)
{
    if (auto* wnd = g_pNewUISystem != nullptr ? g_pVeyloraResetSkillWindow : nullptr)
    {
        wnd->HandleResetSkillPacket(data, size);
    }
}
} // namespace VeyloraModules
