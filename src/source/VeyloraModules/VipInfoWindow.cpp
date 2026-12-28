#include "stdafx.h"
#include "VeyloraModules/VipInfoWindow.h"

#include "Audio/DSPlaySound.h"
#include "Core/Globals/InterfaceList.h"
#include "Network/Server/WSclient.h"
#include "UI/Core/WindowSystem.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlDraggable.h"
#include "UI/RmlBridge/RmlPointer.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace VeyloraModules
{
namespace
{
enum class VipLang
{
    En,
    Tr,
    Ru,
    Pl,
    Es,
    Pt,
};

VipLang DetectVipLanguage()
{
    std::string lang;
    lang.reserve(g_strSelectedML.size());
    for (wchar_t ch : g_strSelectedML)
    {
        lang.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (lang.rfind("tr", 0) == 0 || lang.find("tur") != std::string::npos)
        return VipLang::Tr;
    if (lang.rfind("ru", 0) == 0 || lang.find("rus") != std::string::npos)
        return VipLang::Ru;
    if (lang.rfind("pl", 0) == 0 || lang.find("pol") != std::string::npos)
        return VipLang::Pl;
    if (lang.rfind("es", 0) == 0 || lang.find("spa") != std::string::npos)
        return VipLang::Es;
    if (lang.rfind("pt", 0) == 0 || lang.find("por") != std::string::npos)
        return VipLang::Pt;
    return VipLang::En;
}

std::uint32_t ReadU32LE(const BYTE* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::string FormatRemaining(std::uint32_t seconds, VipLang lang)
{
    const std::uint32_t days = seconds / 86400u;
    const std::uint32_t hours = (seconds % 86400u) / 3600u;
    const std::uint32_t mins = (seconds % 3600u) / 60u;
    const std::uint32_t secs = seconds % 60u;
    char buf[64]{};

    switch (lang)
    {
    case VipLang::Tr:
        std::snprintf(buf, sizeof(buf), "%ug %02us %02udk %02usn", days, hours, mins, secs);
        break;
    case VipLang::Ru:
        std::snprintf(buf, sizeof(buf), "%uд %02uч %02uм %02uс", days, hours, mins, secs);
        break;
    case VipLang::Pl:
        std::snprintf(buf, sizeof(buf), "%ud %02ug %02um %02us", days, hours, mins, secs);
        break;
    case VipLang::Es:
    case VipLang::Pt:
        std::snprintf(buf, sizeof(buf), "%ud %02uh %02um %02us", days, hours, mins, secs);
        break;
    default:
        std::snprintf(buf, sizeof(buf), "%ud %02uh %02um %02us", days, hours, mins, secs);
        break;
    }
    return buf;
}
} // namespace

CVipInfoWindow::CVipInfoWindow() = default;

CVipInfoWindow::~CVipInfoWindow()
{
    Release();
}

bool CVipInfoWindow::Create(mu::ui::window::CManager* pNewUIMng)
{
    if (pNewUIMng == nullptr)
        return false;

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_VEYLORA_VIP, this);
    Show(false);
    return true;
}

void CVipInfoWindow::Release()
{
    if (m_pNewUIMng != nullptr)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = nullptr;
    }
    m_RmlView.Release();
}

void CVipInfoWindow::OnRmlBuilt()
{
    if (auto* doc = m_RmlView.Document())
    {
        if (auto* grip = doc->GetElementById("drag_strip"))
        {
            UI::RmlBridge::MakeDraggable(grip, doc);
        }
    }
}

bool CVipInfoWindow::UpdateMouseEvent()
{
    return !(IsVisible() && UI::RmlBridge::IsPointerOver(m_RmlView.Document()));
}

bool CVipInfoWindow::UpdateKeyEvent()
{
    if (IsVisible() && mu::ui::window::IsPress(VK_ESCAPE))
    {
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_VIP);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }
    return true;
}

bool CVipInfoWindow::Update()
{
    if (m_pendingClose)
    {
        m_pendingClose = false;
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_VIP);
        PlayBuffer(SOUND_CLICK01);
        return true;
    }

    if (m_pendingRefresh)
    {
        m_pendingRefresh = false;
        RequestVipInfo();
        PlayBuffer(SOUND_CLICK01);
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

    UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), true);

    if (m_dirty)
    {
        RebuildModel();
        m_dirty = false;
    }
    else
    {
        UpdateCountdownOnly();
    }

    return true;
}

bool CVipInfoWindow::Render()
{
    return true;
}

float CVipInfoWindow::GetLayerDepth()
{
    return LayerDepth;
}

float CVipInfoWindow::GetKeyEventOrder()
{
    return 10.f;
}

void CVipInfoWindow::OpenningProcess()
{
    m_pendingClose = false;
    m_pendingRefresh = false;
    RequestVipInfo();
}

void CVipInfoWindow::ClosingProcess()
{
    m_pendingClose = false;
}

void CVipInfoWindow::RequestVipInfo()
{
    m_loading = true;
    m_dirty = true;
    if (SocketClient != nullptr)
    {
        BYTE pkt[4] = {0xC1, 0x04, 0xFA, 0x12};
        SocketClient->Send(pkt, static_cast<int32_t>(sizeof(pkt)));
    }
}

void CVipInfoWindow::HandleVipInfoPacket(const BYTE* data, int size)
{
    // Header: C1 10 FA 13 <tier> <expPct> <chaosPct> <warePages> <bankPages> <reserved> <remSecLE(4)> <pad(2)>
    if (data == nullptr || size < 16 || data[0] != 0xC1 || data[2] != 0xFA || data[3] != 0x13)
        return;

    m_tier = (data[4] == 1 || data[4] == 2) ? data[4] : 0;
    m_baseRemainingSeconds = (m_tier == 0) ? 0u : ReadU32LE(data + 10);
    m_lastDisplayedSeconds = m_baseRemainingSeconds;
    m_receivedAt = std::chrono::steady_clock::now();
    m_hasData = true;
    m_loading = false;
    m_dirty = true;
}

std::uint32_t CVipInfoWindow::CurrentRemainingSeconds() const
{
    if (!m_hasData || m_tier == 0 || m_baseRemainingSeconds == 0)
        return 0;

    const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - m_receivedAt).count();
    if (elapsed <= 0)
        return m_baseRemainingSeconds;
    if (static_cast<std::uint64_t>(elapsed) >= m_baseRemainingSeconds)
        return 0;
    return m_baseRemainingSeconds - static_cast<std::uint32_t>(elapsed);
}

void CVipInfoWindow::BindRmlModel(Rml::DataModelConstructor& c, VipInfoRmlModel& model)
{
    c.Bind("title", &model.title);
    c.Bind("tier_name", &model.tierName);
    c.Bind("status_text", &model.statusText);
    c.Bind("time_label", &model.timeLabel);
    c.Bind("time_value", &model.timeValue);
    c.Bind("col_feature", &model.colFeature);
    c.Bind("row_exp", &model.rowExp);
    c.Bind("row_chaos", &model.rowChaos);
    c.Bind("row_ware", &model.rowWare);
    c.Bind("row_bank", &model.rowBank);
    c.Bind("footer_note", &model.footerNote);
    c.Bind("close_label", &model.closeLabel);
    c.Bind("is_free", &model.isFree);
    c.Bind("is_silver", &model.isSilver);
    c.Bind("is_gold", &model.isGold);
    c.Bind("loading", &model.loading);

    c.BindEventCallback("vip_refresh",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingRefresh = true; });
    c.BindEventCallback("vip_close",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingClose = true; });
}

void CVipInfoWindow::UpdateCountdownOnly()
{
    if (!m_hasData || m_tier == 0 || m_loading)
        return;

    const std::uint32_t nowSec = CurrentRemainingSeconds();
    if (nowSec == m_lastDisplayedSeconds)
        return;

    m_lastDisplayedSeconds = nowSec;
    auto& model = m_RmlView.GetModel();
    const VipLang lang = DetectVipLanguage();
    model.timeValue = nowSec > 0 ? FormatRemaining(nowSec, lang) : "-";
    m_RmlView.MarkDirty("time_value");
    if (nowSec == 0)
    {
        m_tier = 0;
        m_dirty = true;
    }
}

void CVipInfoWindow::RebuildModel()
{
    auto& model = m_RmlView.GetModel();
    const VipLang lang = DetectVipLanguage();
    const std::uint32_t rem = CurrentRemainingSeconds();
    m_lastDisplayedSeconds = rem;

    model.isFree = (m_tier == 0);
    model.isSilver = (m_tier == 1);
    model.isGold = (m_tier == 2);
    model.loading = m_loading;
    model.tierName = m_tier == 2 ? "GOLD VIP" : (m_tier == 1 ? "SILVER VIP" : "FREE");

    switch (lang)
    {
    case VipLang::Tr:
        model.title = "VIP Bilgi";
        model.statusText = m_tier > 0 ? "Aktif Üyelik" : "VIP Aktif Değil";
        model.timeLabel = "Kalan Süre";
        model.colFeature = "Özellik";
        model.rowExp = "EXP Bonusu";
        model.rowChaos = "Chaos Machine";
        model.rowWare = "Çoklu Kasa (/ware)";
        model.rowBank = "Jewel Bank (J)";
        model.footerNote = "VIP almak veya yenilemek için: s1.veyloramu.com";
        model.closeLabel = "Kapat";
        break;
    case VipLang::Ru:
        model.title = "VIP Статус";
        model.statusText = m_tier > 0 ? "Активная подписка" : "VIP не активен";
        model.timeLabel = "Осталось";
        model.colFeature = "Бонус";
        model.rowExp = "Бонус EXP";
        model.rowChaos = "Chaos Machine";
        model.rowWare = "Сундук (/ware)";
        model.rowBank = "Jewel Bank (J)";
        model.footerNote = "Покупка и продление VIP: s1.veyloramu.com";
        model.closeLabel = "Закрыть";
        break;
    case VipLang::Pl:
        model.title = "Status VIP";
        model.statusText = m_tier > 0 ? "Aktywne członkostwo" : "Brak aktywnego VIP";
        model.timeLabel = "Pozostało";
        model.colFeature = "Funkcja";
        model.rowExp = "Bonus EXP";
        model.rowChaos = "Chaos Machine";
        model.rowWare = "Depozyt (/ware)";
        model.rowBank = "Jewel Bank (J)";
        model.footerNote = "Kup lub przedłuż VIP: s1.veyloramu.com";
        model.closeLabel = "Zamknij";
        break;
    case VipLang::Es:
        model.title = "Información VIP";
        model.statusText = m_tier > 0 ? "Membresía activa" : "VIP no activo";
        model.timeLabel = "Tiempo restante";
        model.colFeature = "Beneficio";
        model.rowExp = "Bono de EXP";
        model.rowChaos = "Chaos Machine";
        model.rowWare = "Baúl (/ware)";
        model.rowBank = "Jewel Bank (J)";
        model.footerNote = "Adquirir o renovar VIP: s1.veyloramu.com";
        model.closeLabel = "Cerrar";
        break;
    case VipLang::Pt:
        model.title = "Informações VIP";
        model.statusText = m_tier > 0 ? "Assinatura ativa" : "VIP não ativo";
        model.timeLabel = "Tempo restante";
        model.colFeature = "Benefício";
        model.rowExp = "Bônus de EXP";
        model.rowChaos = "Chaos Machine";
        model.rowWare = "Baú (/ware)";
        model.rowBank = "Jewel Bank (J)";
        model.footerNote = "Adquirir ou renovar VIP: s1.veyloramu.com";
        model.closeLabel = "Fechar";
        break;
    default:
        model.title = "VIP Info";
        model.statusText = m_tier > 0 ? "Active Membership" : "No Active VIP";
        model.timeLabel = "Remaining Time";
        model.colFeature = "Feature";
        model.rowExp = "EXP Bonus";
        model.rowChaos = "Chaos Machine";
        model.rowWare = "Vault (/ware)";
        model.rowBank = "Jewel Bank (J)";
        model.footerNote = "Get or renew VIP at: s1.veyloramu.com";
        model.closeLabel = "Close";
        break;
    }

    if (m_loading && !m_hasData)
        model.timeValue = "...";
    else if (m_tier > 0 && rem > 0)
        model.timeValue = FormatRemaining(rem, lang);
    else
        model.timeValue = "-";

    for (const char* key : {"title", "tier_name", "status_text", "time_label", "time_value", "col_feature",
                            "row_exp", "row_chaos", "row_ware", "row_bank", "footer_note", "close_label",
                            "is_free", "is_silver", "is_gold", "loading"})
    {
        m_RmlView.MarkDirty(key);
    }
}

void OnVipInfoPacket(const BYTE* data, int size)
{
    if (auto* win = g_pVeyloraVipInfoWindow)
    {
        win->HandleVipInfoPacket(data, size);
    }
}
} // namespace VeyloraModules
