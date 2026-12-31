#include "stdafx.h"
#include "VeyloraModules/PartySearchWindow.h"

#include "Audio/DSPlaySound.h"
#include "Core/Globals/InterfaceList.h"
#include "Network/Server/WSclient.h"
#include "UI/Core/WindowSystem.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlDraggable.h"
#include "UI/RmlBridge/RmlPointer.h"
#include "VeyloraModules/PartyQuickActions.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace VeyloraModules
{
namespace
{
enum class PsLang
{
    En,
    Tr,
    Ru,
    Pl,
    Es,
    Pt,
};

PsLang DetectPsLanguage()
{
    std::string lang;
    lang.reserve(g_strSelectedML.size());
    for (wchar_t ch : g_strSelectedML)
    {
        lang.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (lang.rfind("tr", 0) == 0 || lang.find("tur") != std::string::npos)
        return PsLang::Tr;
    if (lang.rfind("ru", 0) == 0 || lang.find("rus") != std::string::npos)
        return PsLang::Ru;
    if (lang.rfind("pl", 0) == 0 || lang.find("pol") != std::string::npos)
        return PsLang::Pl;
    if (lang.rfind("es", 0) == 0 || lang.find("spa") != std::string::npos)
        return PsLang::Es;
    if (lang.rfind("pt", 0) == 0 || lang.find("por") != std::string::npos)
        return PsLang::Pt;
    return PsLang::En;
}

std::string MapNameFromNumber(std::uint8_t mapNo)
{
    switch (mapNo)
    {
    case 0: return "Lorencia";
    case 1: return "Dungeon";
    case 2: return "Devias";
    case 3: return "Noria";
    case 4: return "Lost Tower";
    case 5: return "Exile";
    case 6: return "Arena";
    case 7: return "Atlans";
    case 8: return "Tarkan";
    case 9: return "Devil Square";
    case 10: return "Icarus";
    case 11: case 12: case 13: case 14: case 15: case 16: case 17: return "Blood Castle";
    case 18: case 19: case 20: case 21: case 22: case 23: return "Chaos Castle";
    case 24: case 25: case 26: case 27: case 28: case 29: return "Kalima";
    case 30: return "Valley of Loren";
    case 31: return "Land of Trials";
    case 32: return "Devil Square";
    case 33: return "Aida";
    case 34: return "Crywolf";
    case 37: return "Kanturu";
    case 38: return "Kanturu Relics";
    case 39: return "Refinery Tower";
    case 51: return "Elbeland";
    default:
    {
        char buf[24]{};
        std::snprintf(buf, sizeof(buf), "Map %u", static_cast<unsigned>(mapNo));
        return buf;
    }
    }
}

std::wstring ToWide(const std::string& utf8)
{
    std::wstring out;
    out.reserve(utf8.size());
    for (unsigned char c : utf8)
    {
        out.push_back(static_cast<wchar_t>(c));
    }
    return out;
}
} // namespace

CPartySearchWindow::CPartySearchWindow() = default;

CPartySearchWindow::~CPartySearchWindow()
{
    Release();
}

bool CPartySearchWindow::Create(mu::ui::window::CManager* pNewUIMng)
{
    if (pNewUIMng == nullptr)
    {
        return false;
    }

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_VEYLORA_PARTYSEARCH, this);
    Show(false);
    return true;
}

void CPartySearchWindow::Release()
{
    m_RmlView.Release();
    if (m_pNewUIMng != nullptr)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = nullptr;
    }
}

void CPartySearchWindow::OnRmlBuilt()
{
    if (auto* doc = m_RmlView.Document())
    {
        if (auto* grip = doc->GetElementById("drag_strip"))
        {
            UI::RmlBridge::MakeDraggable(grip, doc);
        }
    }
}

bool CPartySearchWindow::UpdateMouseEvent()
{
    return !(IsVisible() && UI::RmlBridge::IsPointerOver(m_RmlView.Document()));
}

bool CPartySearchWindow::UpdateKeyEvent()
{
    if (IsVisible() && mu::ui::window::IsPress(VK_ESCAPE))
    {
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_PARTYSEARCH);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }
    return true;
}

bool CPartySearchWindow::Update()
{
    if (m_pendingClose)
    {
        m_pendingClose = false;
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_PARTYSEARCH);
        return true;
    }

    if (m_pendingRefresh)
    {
        m_pendingRefresh = false;
        RequestListings();
    }

    if (!IsVisible())
    {
        if (m_RmlView.Document() != nullptr)
            UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), false);
        return true;
    }

    const auto now = std::chrono::steady_clock::now();
    if (m_lastRefresh.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::seconds>(now - m_lastRefresh).count() >= 10)
    {
        RequestListings();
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

bool CPartySearchWindow::Render()
{
    return true;
}

float CPartySearchWindow::GetLayerDepth()
{
    return LayerDepth;
}

float CPartySearchWindow::GetKeyEventOrder()
{
    return 10.f;
}

void CPartySearchWindow::OpenningProcess()
{
    m_dirty = true;
    RequestListings();
}

void CPartySearchWindow::ClosingProcess()
{
    if (m_RmlView.Document() != nullptr)
        UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), false);
}

void CPartySearchWindow::RequestListings()
{
    m_lastRefresh = std::chrono::steady_clock::now();
    if (SocketClient != nullptr)
    {
        BYTE pkt[4] = {0xC1, 0x04, 0xFA, 0x14};
        SocketClient->Send(pkt, static_cast<int32_t>(sizeof(pkt)));
    }
}

void CPartySearchWindow::HandlePartySearchPacket(const BYTE* data, int size)
{
    // C2 <hiLen> <loLen> 0xFA 0x15 <count> [name(11), members(1), max(1), lvl(2), map(1), pass(1), offlevel(1)]
    if (data == nullptr || size < 6 || data[0] != 0xC2 || data[3] != 0xFA || data[4] != 0x15)
    {
        return;
    }

    const int count = static_cast<int>(data[5]);
    m_listings.clear();
    int offset = 6;
    for (int i = 0; i < count && offset + 18 <= size; ++i)
    {
        RawListing row;
        row.master.assign(reinterpret_cast<const char*>(data + offset), strnlen(reinterpret_cast<const char*>(data + offset), 11));
        row.memberCount = data[offset + 11];
        row.maxMembers = data[offset + 12];
        row.masterLevel = static_cast<std::uint16_t>(data[offset + 13]) | (static_cast<std::uint16_t>(data[offset + 14]) << 8);
        row.mapNumber = data[offset + 15];
        row.hasPassword = data[offset + 16] != 0;
        row.isOfflevel = data[offset + 17] != 0;
        m_listings.push_back(std::move(row));
        offset += 18;
    }

    m_dirty = true;
}

void CPartySearchWindow::BindRmlModel(Rml::DataModelConstructor& c, PartySearchRmlModel& model)
{
    if (auto s = c.RegisterStruct<PartySearchEntryRml>())
    {
        s.RegisterMember("master", &PartySearchEntryRml::master);
        s.RegisterMember("members", &PartySearchEntryRml::members);
        s.RegisterMember("map_name", &PartySearchEntryRml::mapName);
        s.RegisterMember("level_text", &PartySearchEntryRml::levelText);
        s.RegisterMember("status_text", &PartySearchEntryRml::statusText);
        s.RegisterMember("join_label", &PartySearchEntryRml::joinLabel);
        s.RegisterMember("compatible", &PartySearchEntryRml::compatible);
        s.RegisterMember("has_password", &PartySearchEntryRml::hasPassword);
        s.RegisterMember("is_offlevel", &PartySearchEntryRml::isOfflevel);
    }
    c.RegisterArray<std::vector<PartySearchEntryRml>>();

    c.Bind("title", &model.title);
    c.Bind("col_leader", &model.colLeader);
    c.Bind("col_members", &model.colMembers);
    c.Bind("col_map", &model.colMap);
    c.Bind("col_level", &model.colLevel);
    c.Bind("col_status", &model.colStatus);
    c.Bind("empty_text", &model.emptyText);
    c.Bind("password_placeholder", &model.passwordPlaceholder);
    c.Bind("btn_list", &model.btnList);
    c.Bind("btn_unlist", &model.btnUnlist);
    c.Bind("btn_refresh", &model.btnRefresh);
    c.Bind("btn_close", &model.btnClose);
    c.Bind("btn_transfer", &model.btnTransfer);
    c.Bind("password_input", &model.passwordInput);
    c.Bind("footer_hint", &model.footerHint);
    c.Bind("lbl_re_mode", &model.lblReMode);
    c.Bind("btn_re_auto", &model.btnReAuto);
    c.Bind("btn_re_on", &model.btnReOn);
    c.Bind("btn_re_off", &model.btnReOff);
    c.Bind("re_mode", &model.reMode);
    c.Bind("empty", &model.empty);
    c.Bind("entries", &model.entries);

    c.BindEventCallback("ps_close", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        m_pendingClose = true;
    });
    c.BindEventCallback("ps_refresh", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        m_pendingRefresh = true;
    });
    c.BindEventCallback("ps_list", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        const auto& pass = m_RmlView.GetModel().passwordInput;
        if (pass.empty())
            SendPartyQuickCommand(L"/setparty");
        else
            SendPartyQuickCommand((L"/setparty " + ToWide(pass)).c_str());
        m_pendingRefresh = true;
    });
    c.BindEventCallback("ps_unlist", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        SendPartyQuickCommand(L"/setparty off");
        m_pendingRefresh = true;
    });
    c.BindEventCallback("ps_transfer", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
        const auto& name = m_RmlView.GetModel().passwordInput;
        if (!name.empty())
            SendPartyQuickCommand((L"/partyleader " + ToWide(name)).c_str());
    });
    c.BindEventCallback("ps_join", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (args.empty())
            return;
        const std::string master = args[0].Get<std::string>();
        const auto& pass = m_RmlView.GetModel().passwordInput;
        if (pass.empty())
            SendPartyQuickCommand((L"/joinparty " + ToWide(master)).c_str());
        else
            SendPartyQuickCommand((L"/joinparty " + ToWide(master) + L" " + ToWide(pass)).c_str());
    });
    c.BindEventCallback("ps_re_mode", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args) {
        if (args.empty())
            return;
        const std::string mode = args[0].Get<std::string>();
        if (mode != "auto" && mode != "on" && mode != "off")
            return;
        m_reMode = mode;
        SendPartyQuickCommand((L"/re " + ToWide(mode)).c_str());
        m_dirty = true;
    });
}

void CPartySearchWindow::RebuildModel()
{
    auto& m = m_RmlView.GetModel();
    const PsLang lang = DetectPsLanguage();

    switch (lang)
    {
    case PsLang::Tr:
        m.title = "PARTI TABLOSU (F6)";
        m.colLeader = "Lider";
        m.colMembers = "Uye";
        m.colMap = "Harita";
        m.colLevel = "Lv";
        m.colStatus = "Durum";
        m.emptyText = "Su anda acik parti ilani yok.";
        m.passwordPlaceholder = "Sifre veya Lider Nicki";
        m.btnList = "Ilan Ac";
        m.btnUnlist = "Kapat";
        m.btnRefresh = "Yenile";
        m.btnClose = "Kapat";
        m.btnTransfer = "Lider Ver";
        m.footerHint = "Maks. seviye farki: ±100 Lv  |  /offlevel partilere de katilabilirsin.";
        m.lblReMode = "Istek Modu:";
        m.btnReAuto = "Otomatik Kabul";
        m.btnReOn = "Sor / Onayla";
        m.btnReOff = "Reddet";
        break;
    case PsLang::Ru:
        m.title = "ПОИСК ГРУППЫ (F6)";
        m.colLeader = "Лидер";
        m.colMembers = "Состав";
        m.colMap = "Карта";
        m.colLevel = "Ур.";
        m.colStatus = "Статус";
        m.emptyText = "Сейчас нет открытых групп.";
        m.passwordPlaceholder = "Пароль или ник лидера";
        m.btnList = "Создать";
        m.btnUnlist = "Убрать";
        m.btnRefresh = "Обновить";
        m.btnClose = "Закрыть";
        m.btnTransfer = "Лидер";
        m.footerHint = "Макс. разница уровней: ±100 ур.  |  Работает с /offlevel.";
        m.lblReMode = "Запросы:";
        m.btnReAuto = "Автоприём";
        m.btnReOn = "Спрашивать";
        m.btnReOff = "Отклонять";
        break;
    case PsLang::Pl:
        m.title = "SZUKANIE PARTY (F6)";
        m.colLeader = "Lider";
        m.colMembers = "Skład";
        m.colMap = "Mapa";
        m.colLevel = "Poz.";
        m.colStatus = "Status";
        m.emptyText = "Brak otwartych grup.";
        m.passwordPlaceholder = "Hasło (opc.)";
        m.btnList = "Dodaj";
        m.btnUnlist = "Usuń";
        m.btnRefresh = "Odśwież";
        m.btnClose = "Zamknij";
        m.btnTransfer = "Lider";
        m.footerHint = "Maks. różnica poziomów: ±100  |  Działa z /offlevel.";
        m.lblReMode = "Zaproszenia:";
        m.btnReAuto = "Auto akcept";
        m.btnReOn = "Pytaj";
        m.btnReOff = "Odrzucaj";
        break;
    case PsLang::Es:
        m.title = "BUSCAR GRUPO (F6)";
        m.colLeader = "Líder";
        m.colMembers = "Miemb.";
        m.colMap = "Mapa";
        m.colLevel = "Nv";
        m.colStatus = "Estado";
        m.emptyText = "No hay grupos abiertos.";
        m.passwordPlaceholder = "Clave (opc.)";
        m.btnList = "Publicar";
        m.btnUnlist = "Quitar";
        m.btnRefresh = "Refrescar";
        m.btnClose = "Cerrar";
        m.btnTransfer = "Líder";
        m.footerHint = "Dif. máx. nivel: ±100  |  Compatible con /offlevel.";
        m.lblReMode = "Solicitudes:";
        m.btnReAuto = "Auto aceptar";
        m.btnReOn = "Preguntar";
        m.btnReOff = "Rechazar";
        break;
    case PsLang::Pt:
        m.title = "BUSCAR PARTY (F6)";
        m.colLeader = "Líder";
        m.colMembers = "Membr.";
        m.colMap = "Mapa";
        m.colLevel = "Nv";
        m.colStatus = "Status";
        m.emptyText = "Nenhuma party aberta.";
        m.passwordPlaceholder = "Senha (opc.)";
        m.btnList = "Publicar";
        m.btnUnlist = "Remover";
        m.btnRefresh = "Atualizar";
        m.btnClose = "Fechar";
        m.btnTransfer = "Líder";
        m.footerHint = "Dif. máx. nível: ±100  |  Funciona com /offlevel.";
        m.lblReMode = "Pedidos:";
        m.btnReAuto = "Auto aceitar";
        m.btnReOn = "Perguntar";
        m.btnReOff = "Recusar";
        break;
    default:
        m.title = "PARTY SEARCH (F6)";
        m.colLeader = "Leader";
        m.colMembers = "Size";
        m.colMap = "Map";
        m.colLevel = "Lv";
        m.colStatus = "Status";
        m.emptyText = "No open parties right now.";
        m.passwordPlaceholder = "Password / Leader name";
        m.btnList = "List Party";
        m.btnUnlist = "Unlist";
        m.btnRefresh = "Refresh";
        m.btnClose = "Close";
        m.btnTransfer = "Transfer";
        m.footerHint = "Max level diff: ±100 Lv  |  Works with /offlevel masters.";
        m.lblReMode = "Requests:";
        m.btnReAuto = "Auto Accept";
        m.btnReOn = "Ask / Confirm";
        m.btnReOff = "Reject";
        break;
    }

    const char* joinTxt = (lang == PsLang::Tr)   ? "Katıl"
                          : (lang == PsLang::Ru) ? "Войти"
                          : (lang == PsLang::Pl) ? "Dołącz"
                          : (lang == PsLang::Es) ? "Unirse"
                          : (lang == PsLang::Pt) ? "Entrar"
                                                 : "Join";

    const char* openTxt = (lang == PsLang::Tr)   ? "Açık"
                          : (lang == PsLang::Ru) ? "Открыта"
                          : (lang == PsLang::Pl) ? "Otwarta"
                          : (lang == PsLang::Es) ? "Abierto"
                          : (lang == PsLang::Pt) ? "Aberta"
                                                 : "Open";

    const char* passTxt = (lang == PsLang::Tr)   ? "Şifreli"
                          : (lang == PsLang::Ru) ? "Пароль"
                          : (lang == PsLang::Pl) ? "Hasło"
                          : (lang == PsLang::Es) ? "Clave"
                          : (lang == PsLang::Pt) ? "Senha"
                                                 : "Pass";

    const int heroLevel = CharacterAttribute != nullptr ? static_cast<int>(CharacterAttribute->Level) : 1;

    m.entries.clear();
    m.entries.reserve(m_listings.size());
    for (const auto& r : m_listings)
    {
        PartySearchEntryRml e;
        e.master = r.master;
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%u/%u", static_cast<unsigned>(r.memberCount), static_cast<unsigned>(r.maxMembers));
        e.members = buf;
        e.mapName = MapNameFromNumber(r.mapNumber);
        std::snprintf(buf, sizeof(buf), "Lv.%u", static_cast<unsigned>(r.masterLevel));
        e.levelText = buf;
        e.compatible = std::abs(heroLevel - static_cast<int>(r.masterLevel)) <= 100;
        e.hasPassword = r.hasPassword;
        e.isOfflevel = r.isOfflevel;
        e.statusText = r.isOfflevel ? (r.hasPassword ? std::string(passTxt) + " · OFF" : "OFF")
                                    : (r.hasPassword ? passTxt : openTxt);
        e.joinLabel = joinTxt;
        m.entries.push_back(std::move(e));
    }

    m.reMode = m_reMode;
    m.empty = m.entries.empty();
    for (const char* key : {"title", "col_leader", "col_members", "col_map", "col_level", "col_status",
                            "empty_text", "password_placeholder", "btn_list", "btn_unlist", "btn_refresh",
                            "btn_close", "btn_transfer", "footer_hint", "lbl_re_mode", "btn_re_auto", "btn_re_on", "btn_re_off",
                            "re_mode", "empty", "entries"})
    {
        m_RmlView.MarkDirty(key);
    }
}

void OnPartySearchPacket(const BYTE* data, int size)
{
    if (auto* wnd = g_pNewUISystem != nullptr ? g_pVeyloraPartySearchWindow : nullptr)
    {
        wnd->HandlePartySearchPacket(data, size);
    }
}
} // namespace VeyloraModules
