#include "stdafx.h"
#include "VeyloraModules/CommandListWindow.h"

#include "Audio/DSPlaySound.h"
#include "Core/Globals/InterfaceList.h"
#include "UI/Core/WindowSystem.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlDraggable.h"
#include "UI/RmlBridge/RmlPointer.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <cctype>
#include <string>

namespace VeyloraModules
{
namespace
{
enum class GuideLang
{
    En,
    Tr,
    Ru,
    Pl,
    Es,
    Pt,
};

GuideLang DetectGuideLanguage()
{
    std::string lang;
    lang.reserve(g_strSelectedML.size());
    for (wchar_t ch : g_strSelectedML)
    {
        lang.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }

    if (lang.rfind("tr", 0) == 0 || lang.find("tur") != std::string::npos)
        return GuideLang::Tr;
    if (lang.rfind("ru", 0) == 0 || lang.find("rus") != std::string::npos)
        return GuideLang::Ru;
    if (lang.rfind("pl", 0) == 0 || lang.find("pol") != std::string::npos)
        return GuideLang::Pl;
    if (lang.rfind("es", 0) == 0 || lang.find("spa") != std::string::npos)
        return GuideLang::Es;
    if (lang.rfind("pt", 0) == 0 || lang.find("por") != std::string::npos)
        return GuideLang::Pt;
    return GuideLang::En;
}
} // namespace

CCommandListWindow::CCommandListWindow() = default;

CCommandListWindow::~CCommandListWindow()
{
    Release();
}

bool CCommandListWindow::Create(mu::ui::window::CManager* pNewUIMng)
{
    if (pNewUIMng == nullptr)
        return false;

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_VEYLORA_COMMANDS, this);
    Show(false);
    return true;
}

void CCommandListWindow::Release()
{
    if (m_pNewUIMng != nullptr)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = nullptr;
    }
    m_RmlView.Release();
}

void CCommandListWindow::OnRmlBuilt()
{
    if (auto* doc = m_RmlView.Document())
    {
        if (auto* grip = doc->GetElementById("drag_strip"))
        {
            UI::RmlBridge::MakeDraggable(grip, doc);
        }
    }
}

bool CCommandListWindow::UpdateMouseEvent()
{
    return !(IsVisible() && UI::RmlBridge::IsPointerOver(m_RmlView.Document()));
}

bool CCommandListWindow::UpdateKeyEvent()
{
    if (IsVisible() && mu::ui::window::IsPress(VK_ESCAPE))
    {
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_COMMANDS);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }
    return true;
}

bool CCommandListWindow::Update()
{
    if (m_pendingClose)
    {
        m_pendingClose = false;
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_COMMANDS);
        PlayBuffer(SOUND_CLICK01);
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

    UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), true);
    if (m_dirty)
    {
        PopulateLocalized();
        m_dirty = false;
    }
    return true;
}

bool CCommandListWindow::Render()
{
    return true;
}

float CCommandListWindow::GetLayerDepth()
{
    return LayerDepth;
}

float CCommandListWindow::GetKeyEventOrder()
{
    return 10.f;
}

void CCommandListWindow::OpenningProcess()
{
    m_dirty = true;
    m_pendingClose = false;
}

void CCommandListWindow::ClosingProcess()
{
    m_pendingClose = false;
}

void CCommandListWindow::BindRmlModel(Rml::DataModelConstructor& c, CommandListRmlModel& model)
{
    c.Bind("title", &model.title);
    c.Bind("section_commands", &model.sectionCommands);
    c.Bind("section_hotkeys", &model.sectionHotkeys);
    c.Bind("close_label", &model.closeLabel);

    auto entryType = c.RegisterStruct<CommandGuideEntry>();
    entryType.RegisterMember("command", &CommandGuideEntry::command);
    entryType.RegisterMember("description", &CommandGuideEntry::description);
    c.RegisterArray<std::vector<CommandGuideEntry>>();
    c.Bind("commands", &model.commands);
    c.Bind("hotkeys", &model.hotkeys);

    c.BindEventCallback("commands_close",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingClose = true; });
}

void CCommandListWindow::PopulateLocalized()
{
    auto& model = m_RmlView.GetModel();
    const GuideLang lang = DetectGuideLanguage();

    switch (lang)
    {
    case GuideLang::Tr:
        model.title = "Veylora Komut Rehberi";
        model.sectionCommands = "Sohbet Komutları";
        model.sectionHotkeys = "Kısayol Tuşları";
        model.closeLabel = "Kapat";
        model.commands = {
            {"/post <mesaj>", "Sunucu geneli sohbet mesajı gönder"},
            {"/waiting", "Web mağazadan / ödülden bekleyen eşyaları al"},
            {"/offtrade", "Kişisel mağazayı çevrimdışı açık bırak"},
            {"/partysearch", "Açık parti ilanlarını listele"},
            {"/setparty <şifre>", "Şifreli otomatik parti ilanı oluştur"},
            {"/joinparty <isim>", "Açık bir partiye katıl"},
            {"/evo", "Sınıf evrimi bilgi / görev kontrolü"},
            {"/expinfo", "EXP oranlarını ve aktif bonusları göster"},
            {"/request on|off", "Ticaret / parti isteklerini aç veya kapat"},
            {"/ware <numara>", "Kasa numarasını değiştir (VIP)"},
            {"/reset", "Mevcut karakteri resetle (şartlar uygunsa)"},
        };
        model.hotkeys = {
            {"F7", "3D Karakter Sıralama (Ranking)"},
            {"F8", "Canavar HP Barı aç / kapat"},
            {"F9 / F11", "3D Kamera aç / kapat ve sıfırla"},
            {"U", "Oyun Menüsü (Sıralama, Komutlar, Yardım)"},
            {"J / Shift+J", "Jewel Bank / Sohbet Komutları"},
            {"T", "Görevler (Quests)"},
            {"X", "Oyun İçi Mağaza"},
            {"Home", "MU Helper başlat / durdur"},
        };
        break;
    case GuideLang::Ru:
        model.title = "Список команд Veylora";
        model.sectionCommands = "Команды чата";
        model.sectionHotkeys = "Горячие клавиши";
        model.closeLabel = "Закрыть";
        model.commands = {
            {"/post <текст>", "Отправить сообщение на весь сервер"},
            {"/waiting", "Забрать предметы из веб-магазина"},
            {"/offtrade", "Оставить личную лавку оффлайн"},
            {"/partysearch", "Список открытых групп"},
            {"/setparty <пароль>", "Создать авто-группу с паролем"},
            {"/joinparty <имя>", "Вступить в открытую группу"},
            {"/evo", "Информация о смене профессии"},
            {"/expinfo", "Показать рейты EXP и бонусы"},
            {"/request on|off", "Вкл/выкл запросы обмена и группы"},
            {"/ware <номер>", "Сменить вкладку сундука (VIP)"},
            {"/reset", "Сделать ресет персонажа"},
        };
        model.hotkeys = {
            {"F7", "Рейтинг игроков (3D)"},
            {"F8", "Полоска HP монстров вкл/выкл"},
            {"F9 / F11", "3D камера вкл/выкл и сброс"},
            {"U", "Меню игры (Рейтинг, Команды)"},
            {"J / Shift+J", "Банк камней / Команды чата"},
            {"T", "Задания (Quests)"},
            {"X", "Игровой магазин"},
            {"Home", "Запуск / остановка MU Helper"},
        };
        break;
    case GuideLang::Pl:
        model.title = "Lista komend Veylora";
        model.sectionCommands = "Komendy czatu";
        model.sectionHotkeys = "Skróty klawiszowe";
        model.closeLabel = "Zamknij";
        model.commands = {
            {"/post <wiadomość>", "Wiadomość globalna na serwerze"},
            {"/waiting", "Odbierz przedmioty z webshopu"},
            {"/offtrade", "Zostaw prywatny sklep offline"},
            {"/partysearch", "Pokaż otwarte drużyny"},
            {"/setparty <hasło>", "Utwórz auto-party z hasłem"},
            {"/joinparty <nick>", "Dołącz do otwartego party"},
            {"/evo", "Informacje o ewolucji klasy"},
            {"/expinfo", "Pokaż mnożniki EXP i bonusy"},
            {"/request on|off", "Włącz/wyłącz zaproszenia i handel"},
            {"/ware <numer>", "Zmień stronę depozytu (VIP)"},
            {"/reset", "Wykonaj reset postaci"},
        };
        model.hotkeys = {
            {"F7", "Ranking graczy (3D)"},
            {"F8", "Pasek HP potworów wł/wył"},
            {"F9 / F11", "Kamera 3D wł/wył i reset"},
            {"U", "Menu gry (Ranking, Komendy)"},
            {"J / Shift+J", "Bank klejnotów / Komendy czatu"},
            {"T", "Zadania (Quests)"},
            {"X", "Sklep w grze"},
            {"Home", "Start / stop MU Helper"},
        };
        break;
    case GuideLang::Es:
        model.title = "Guía de comandos Veylora";
        model.sectionCommands = "Comandos de chat";
        model.sectionHotkeys = "Atajos de teclado";
        model.closeLabel = "Cerrar";
        model.commands = {
            {"/post <mensaje>", "Enviar mensaje global"},
            {"/waiting", "Reclamar objetos de la tienda web"},
            {"/offtrade", "Dejar tienda personal offline"},
            {"/partysearch", "Ver grupos abiertos"},
            {"/setparty <clave>", "Crear auto-grupo con contraseña"},
            {"/joinparty <nombre>", "Unirse a un grupo abierto"},
            {"/evo", "Información de evolución de clase"},
            {"/expinfo", "Mostrar tasa de EXP y bonos"},
            {"/request on|off", "Activar/desactivar solicitudes"},
            {"/ware <número>", "Cambiar baúl (VIP)"},
            {"/reset", "Hacer reset al personaje"},
        };
        model.hotkeys = {
            {"F7", "Clasificación (3D)"},
            {"F8", "Barra de HP de monstruos"},
            {"F9 / F11", "Cámara 3D on/off y reinicio"},
            {"U", "Menú del juego (Ranking, Comandos)"},
            {"J / Shift+J", "Banco de joyas / Comandos de chat"},
            {"T", "Misiones (Quests)"},
            {"X", "Tienda del juego"},
            {"Home", "Iniciar / detener MU Helper"},
        };
        break;
    case GuideLang::Pt:
        model.title = "Guia de comandos Veylora";
        model.sectionCommands = "Comandos de chat";
        model.sectionHotkeys = "Atalhos de teclado";
        model.closeLabel = "Fechar";
        model.commands = {
            {"/post <mensagem>", "Enviar mensagem global"},
            {"/waiting", "Resgatar itens da loja web"},
            {"/offtrade", "Deixar loja pessoal offline"},
            {"/partysearch", "Listar grupos abertos"},
            {"/setparty <senha>", "Criar auto-grupo com senha"},
            {"/joinparty <nome>", "Entrar em um grupo aberto"},
            {"/evo", "Informações de evolução de classe"},
            {"/expinfo", "Mostrar taxa de EXP e bônus"},
            {"/request on|off", "Ativar/desativar pedidos"},
            {"/ware <número>", "Trocar baú (VIP)"},
            {"/reset", "Resetar personagem"},
        };
        model.hotkeys = {
            {"F7", "Ranking de jogadores (3D)"},
            {"F8", "Barra de HP dos monstros"},
            {"F9 / F11", "Câmera 3D liga/desliga e reset"},
            {"U", "Menu do jogo (Ranking, Comandos)"},
            {"J / Shift+J", "Banco de joias / Comandos de chat"},
            {"T", "Missões (Quests)"},
            {"X", "Loja do jogo"},
            {"Home", "Iniciar / parar MU Helper"},
        };
        break;
    default:
        model.title = "Veylora Command Guide";
        model.sectionCommands = "Chat Commands";
        model.sectionHotkeys = "Hotkeys";
        model.closeLabel = "Close";
        model.commands = {
            {"/post <message>", "Send a global server message"},
            {"/waiting", "Claim pending web shop / reward items"},
            {"/offtrade", "Keep your personal store open offline"},
            {"/partysearch", "List open party advertisements"},
            {"/setparty <password>", "Create a password auto-party listing"},
            {"/joinparty <name>", "Join an open party listing"},
            {"/evo", "Class evolution info / quest check"},
            {"/expinfo", "Show EXP rates and active bonuses"},
            {"/request on|off", "Enable or disable trade/party requests"},
            {"/ware <number>", "Switch vault storage tab (VIP)"},
            {"/reset", "Perform a character reset"},
        };
        model.hotkeys = {
            {"F7", "3D Player Ranking"},
            {"F8", "Toggle Monster HP Bar"},
            {"F9 / F11", "Toggle / Reset 3D Camera"},
            {"U", "Game Menu (Ranking, Commands, Help)"},
            {"J / Shift+J", "Jewel Bank / Chat Commands"},
            {"T", "Quests"},
            {"X", "In-Game Shop"},
            {"Home", "Start / stop MU Helper"},
        };
        break;
    }

    for (const char* key : {"title", "section_commands", "section_hotkeys", "close_label", "commands", "hotkeys"})
    {
        m_RmlView.MarkDirty(key);
    }
}
} // namespace VeyloraModules
