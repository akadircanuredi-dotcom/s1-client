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
            {"/offlevel", "MU Helper ile çevrimdışı kasılmayı başlat"},
            {"/offtrade", "Kişisel mağazayı çevrimdışı açık bırak"},
            {"/quest", "Quest Master (64 aşama) ilerleme / ödül al"},
            {"/partysearch", "Açık parti ilanlarını listele"},
            {"/setparty [şifre|off]", "Otomatik parti ilanı aç (ops. şifre) / kapat"},
            {"/joinparty <isim> [şifre]", "Açık bir partiye katıl"},
            {"/partyleader <isim>", "Parti liderliğini başka üyeye devret"},
            {"/re auto|on|off", "Parti isteği: oto kabul / sor / reddet"},
            {"/jbank /jdeposit /jwithdraw", "Jewel Bank görüntüle / yatır / çek"},
            {"/addstr/agi/vit/ene/cmd <n>", "Hızlı stat puanı ver"},
            {"/evo", "Sınıf evrimi bilgi / görev kontrolü"},
            {"/expinfo", "EXP oranlarını ve aktif bonusları göster"},
            {"/request on|off", "Ticaret isteklerini aç veya kapat"},
            {"/ware <1..6>", "Kasa sayfasını değiştir (canlı / VIP)"},
            {"/reset", "Mevcut karakteri resetle (şartlar uygunsa)"},
            {"/grandreset", "Grand Reset yap (şartlar uygunsa)"},
        };
        model.hotkeys = {
            {"F8", "Reset Yetenek Ağacı & Kanat/At Aura"},
            {"F6", "Parti Arama, Lider Devri & /re Ayarları"},
            {"F7", "3D Karakter Sıralama (Ranking)"},
            {"F8", "Canavar HP Barı aç / kapat"},
            {"F9 / F11", "3D Kamera aç / kapat ve sıfırla"},
            {"U", "Oyun Menüsü (Parti, Sıralama, VIP, Komutlar)"},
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
            {"/offlevel", "Запустить оффлайн-кач с MU Helper"},
            {"/offtrade", "Оставить личную лавку оффлайн"},
            {"/quest", "Прогресс Quest Master (64) / награда"},
            {"/partysearch", "Список открытых групп"},
            {"/setparty [пароль|off]", "Открыть авто-пати (опц. пароль) / убрать"},
            {"/joinparty <имя> [пароль]", "Вступить в открытую группу"},
            {"/partyleader <ник>", "Передать лидерство в группе"},
            {"/re auto|on|off", "Запросы пати: авто / вопрос / отказ"},
            {"/jbank /jdeposit /jwithdraw", "Банк камней: просмотр / вклад / вывод"},
            {"/addstr/agi/vit/ene/cmd <n>", "Быстро распределить статы"},
            {"/evo", "Информация о смене профессии"},
            {"/expinfo", "Показать рейты EXP и бонусы"},
            {"/request on|off", "Вкл/выкл запросы обмена"},
            {"/ware <1..6>", "Сменить вкладку сундука (мгновенно / VIP)"},
            {"/reset", "Сделать ресет персонажа"},
            {"/grandreset", "Выполнить Grand Reset"},
        };
        model.hotkeys = {
            {"F8", "Дерево ресет-скиллов и аура крыльев/коня"},
            {"F6", "Поиск группы, лидерство и /re"},
            {"F7", "Рейтинг игроков (3D)"},
            {"F8", "Полоска HP монстров вкл/выкл"},
            {"F9 / F11", "3D камера вкл/выкл и сброс"},
            {"U", "Меню игры (Пати, Рейтинг, VIP, Команды)"},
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
            {"/offlevel", "Uruchom offline exp z MU Helper"},
            {"/offtrade", "Zostaw prywatny sklep offline"},
            {"/quest", "Postęp Quest Master (64) / nagroda"},
            {"/partysearch", "Pokaż otwarte drużyny"},
            {"/setparty [hasło|off]", "Otwórz auto-party (opc. hasło) / usuń"},
            {"/joinparty <nick> [hasło]", "Dołącz do otwartego party"},
            {"/re auto|on|off", "Zaproszenia: auto / pytaj / odrzucaj"},
            {"/jbank /jdeposit /jwithdraw", "Bank klejnotów: stan / wpłata / wypłata"},
            {"/addstr/agi/vit/ene/cmd <n>", "Szybkie dodawanie statystyk"},
            {"/evo", "Informacje o ewolucji klasy"},
            {"/expinfo", "Pokaż mnożniki EXP i bonusy"},
            {"/request on|off", "Włącz/wyłącz zaproszenia do handlu"},
            {"/ware <numer>", "Zmień stronę depozytu (VIP)"},
            {"/reset", "Wykonaj reset postaci"},
            {"/grandreset", "Wykonaj Grand Reset"},
        };
        model.hotkeys = {
            {"F6", "Szukanie party i opcje /re"},
            {"F7", "Ranking graczy (3D)"},
            {"F8", "Pasek HP potworów wł/wył"},
            {"F9 / F11", "Kamera 3D wł/wył i reset"},
            {"U", "Menu gry (Party, Ranking, VIP, Komendy)"},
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
            {"/offlevel", "Iniciar leveo offline con MU Helper"},
            {"/offtrade", "Dejar tienda personal offline"},
            {"/quest", "Progreso Quest Master (64) / recompensa"},
            {"/partysearch", "Ver grupos abiertos"},
            {"/setparty [clave|off]", "Crear auto-grupo (opc. clave) / cerrar"},
            {"/joinparty <nombre> [clave]", "Unirse a un grupo abierto"},
            {"/re auto|on|off", "Solicitudes: auto / preguntar / rechazar"},
            {"/jbank /jdeposit /jwithdraw", "Banco de joyas: ver / depositar / retirar"},
            {"/addstr/agi/vit/ene/cmd <n>", "Añadir puntos de atributo rápido"},
            {"/evo", "Información de evolución de clase"},
            {"/expinfo", "Mostrar tasa de EXP y bonos"},
            {"/request on|off", "Activar/desactivar solicitudes de trade"},
            {"/ware <número>", "Cambiar baúl (VIP)"},
            {"/reset", "Hacer reset al personaje"},
            {"/grandreset", "Hacer Grand Reset"},
        };
        model.hotkeys = {
            {"F6", "Buscar grupo y opciones /re"},
            {"F7", "Clasificación (3D)"},
            {"F8", "Barra de HP de monstruos"},
            {"F9 / F11", "Cámara 3D on/off y reinicio"},
            {"U", "Menú (Grupo, Ranking, VIP, Comandos)"},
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
            {"/offlevel", "Iniciar up offline com MU Helper"},
            {"/offtrade", "Deixar loja pessoal offline"},
            {"/quest", "Progresso Quest Master (64) / prêmio"},
            {"/partysearch", "Listar grupos abertos"},
            {"/setparty [senha|off]", "Abrir auto-party (opc. senha) / fechar"},
            {"/joinparty <nome> [senha]", "Entrar em um grupo aberto"},
            {"/re auto|on|off", "Pedidos: auto / perguntar / recusar"},
            {"/jbank /jdeposit /jwithdraw", "Banco de joias: ver / depositar / sacar"},
            {"/addstr/agi/vit/ene/cmd <n>", "Adicionar pontos de status rápido"},
            {"/evo", "Informações de evolução de classe"},
            {"/expinfo", "Mostrar taxa de EXP e bônus"},
            {"/request on|off", "Ativar/desativar pedidos de trade"},
            {"/ware <número>", "Trocar baú (VIP)"},
            {"/reset", "Resetar personagem"},
            {"/grandreset", "Executar Grand Reset"},
        };
        model.hotkeys = {
            {"F6", "Buscar party e opções /re"},
            {"F7", "Ranking de jogadores (3D)"},
            {"F8", "Barra de HP dos monstros"},
            {"F9 / F11", "Câmera 3D liga/desliga e reset"},
            {"U", "Menu (Party, Ranking, VIP, Comandos)"},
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
            {"/offlevel", "Start offline leveling with MU Helper"},
            {"/offtrade", "Keep your personal store open offline"},
            {"/quest", "Quest Master (64 stages) progress / reward"},
            {"/partysearch", "List open party advertisements"},
            {"/setparty [pass|off]", "Open auto-party (opt. pass) / close"},
            {"/joinparty <name> [pass]", "Join an open party listing"},
            {"/partyleader <name>", "Transfer party leadership to a member"},
            {"/re auto|on|off", "Party requests: auto / ask / reject"},
            {"/jbank /jdeposit /jwithdraw", "Jewel Bank: view / deposit / withdraw"},
            {"/addstr/agi/vit/ene/cmd <n>", "Quick-add character stat points"},
            {"/evo", "Class evolution info / quest check"},
            {"/expinfo", "Show EXP rates and active bonuses"},
            {"/request on|off", "Enable or disable trade requests"},
            {"/ware <1..6>", "Switch vault page live (VIP)"},
            {"/reset", "Perform a character reset"},
            {"/grandreset", "Perform a Grand Reset"},
        };
        model.hotkeys = {
            {"F8", "Reset Skill Tree & Wing/Horse Aura"},
            {"F6", "Party Search, Leader Transfer & /re"},
            {"F7", "3D Player Ranking"},
            {"F8", "Toggle Monster HP Bar"},
            {"F9 / F11", "Toggle / Reset 3D Camera"},
            {"U", "Game Menu (Party, Ranking, VIP, Commands)"},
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
