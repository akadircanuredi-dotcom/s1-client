#include "stdafx.h"
#include "VeyloraModules/RankingWindow.h"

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
#include <cstdio>
#include <cstring>

namespace VeyloraModules
{
namespace
{
constexpr std::array<const char*, CRankingWindow::CategoryCount> kCategoryLabels = {
    "Resets", "Guilds", "Blood Castle", "Devil Square", "Chaos Castle", "PK",
};

constexpr std::array<const char*, CRankingWindow::CategoryCount> kScoreHeaders = {
    "Resets", "Score", "Score", "Score", "Score", "PK",
};

constexpr std::array<const char*, CRankingWindow::CategoryCount> kSubHeaders = {
    "Level", "Members", "", "", "", "Level",
};

CLASS_TYPE ToClientClass(std::uint8_t openMuClassNumber)
{
    switch (openMuClassNumber)
    {
    case 0:
        return CLASS_WIZARD;
    case 2:
        return CLASS_SOULMASTER;
    case 3:
        return CLASS_GRANDMASTER;
    case 4:
        return CLASS_KNIGHT;
    case 6:
        return CLASS_BLADEKNIGHT;
    case 7:
        return CLASS_BLADEMASTER;
    case 8:
        return CLASS_ELF;
    case 10:
        return CLASS_MUSEELF;
    case 11:
        return CLASS_HIGHELF;
    case 12:
        return CLASS_DARK;
    case 13:
        return CLASS_DUELMASTER;
    case 16:
        return CLASS_DARK_LORD;
    case 17:
        return CLASS_LORDEMPEROR;
    case 20:
        return CLASS_SUMMONER;
    case 22:
        return CLASS_BLOODYSUMMONER;
    case 23:
        return CLASS_DIMENSIONMASTER;
    case 24:
        return CLASS_RAGEFIGHTER;
    case 25:
        return CLASS_TEMPLENIGHT;
    default:
        return CLASS_WIZARD;
    }
}

const char* ClassDisplayName(std::uint8_t openMuClassNumber)
{
    switch (openMuClassNumber)
    {
    case 0:
        return "Dark Wizard";
    case 2:
        return "Soul Master";
    case 3:
        return "Grand Master";
    case 4:
        return "Dark Knight";
    case 6:
        return "Blade Knight";
    case 7:
        return "Blade Master";
    case 8:
        return "Fairy Elf";
    case 10:
        return "Muse Elf";
    case 11:
        return "High Elf";
    case 12:
        return "Magic Glad.";
    case 13:
        return "Duel Master";
    case 16:
        return "Dark Lord";
    case 17:
        return "Lord Emperor";
    case 20:
        return "Summoner";
    case 22:
        return "Bloody Sum.";
    case 23:
        return "Dim. Master";
    case 24:
        return "Rage Fighter";
    case 25:
        return "Fist Master";
    case 0xFF:
        return "Guild";
    default:
        return "-";
    }
}

std::uint32_t ReadU32LE(const BYTE* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint16_t ReadU16LE(const BYTE* p)
{
    return static_cast<std::uint16_t>(p[0]) | static_cast<std::uint16_t>(p[1] << 8);
}
} // namespace

CRankingWindow::CRankingWindow() = default;

CRankingWindow::~CRankingWindow()
{
    Release();
}

bool CRankingWindow::Create(mu::ui::window::CManager* pNewUIMng)
{
    if (pNewUIMng == nullptr)
        return false;

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_VEYLORA_RANKING, this);
    Show(false);
    return true;
}

void CRankingWindow::EnsurePhotoInitialized()
{
    if (m_photoInitialized || Hero == nullptr)
        return;

    m_Photo.Init(0);
    m_Photo.SetCanControl(true);
    m_Photo.SetAngle(90.f);
    m_Photo.SetZoom(0.85f);
    m_photoInitialized = true;
}

void CRankingWindow::Release()
{
    m_PhotoControl.Detach();
    if (m_pNewUIMng != nullptr)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = nullptr;
    }
    m_RmlView.Release();
    m_entries.clear();
}

void CRankingWindow::OnRmlBuilt()
{
    if (auto* doc = m_RmlView.Document())
    {
        if (auto* grip = doc->GetElementById("drag_strip"))
        {
            UI::RmlBridge::MakeDraggable(grip, doc);
        }
        m_PhotoControl.Attach(doc, m_Photo);
    }
}

void CRankingWindow::OnRmlUnloading()
{
    m_PhotoControl.Detach();
}

bool CRankingWindow::UpdateMouseEvent()
{
    return !(IsVisible() && UI::RmlBridge::IsPointerOver(m_RmlView.Document()));
}

bool CRankingWindow::UpdateKeyEvent()
{
    if (!IsVisible())
        return true;

    if (mu::ui::window::IsPress(VK_ESCAPE))
    {
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_RANKING);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }

    if (mu::ui::window::IsPress(VK_LEFT))
    {
        const int next = (m_category + CategoryCount - 1) % CategoryCount;
        RequestCategory(next);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }

    if (mu::ui::window::IsPress(VK_RIGHT))
    {
        const int next = (m_category + 1) % CategoryCount;
        RequestCategory(next);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }

    return true;
}

bool CRankingWindow::Update()
{
    if (m_pendingClose)
    {
        m_pendingClose = false;
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_VEYLORA_RANKING);
        PlayBuffer(SOUND_CLICK01);
        return true;
    }

    if (m_pendingCategory >= 0)
    {
        const int cat = m_pendingCategory;
        m_pendingCategory = -1;
        RequestCategory(cat);
        PlayBuffer(SOUND_CLICK01);
    }

    if (m_pendingRefresh)
    {
        m_pendingRefresh = false;
        RequestCategory(m_category);
        PlayBuffer(SOUND_CLICK01);
    }

    if (m_pendingSelect >= 0)
    {
        const int idx = m_pendingSelect;
        m_pendingSelect = -1;
        SelectRow(idx);
        PlayBuffer(SOUND_CLICK01);
    }

    if (!IsVisible())
    {
        m_PhotoControl.Suspend();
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

    if (m_photoInitialized && m_category != 1)
    {
        m_Photo.Update();
        m_Photo.SetShowType(2);
        m_Photo.SetPointerOver(UI::RmlBridge::IsPointerWithin(m_RmlView.Document()->GetElementById("photo_slot")));
        m_Photo.DoAction(FALSE);
        m_PhotoControl.Sync();
    }
    else
    {
        m_PhotoControl.Suspend();
    }

    return true;
}

bool CRankingWindow::Render()
{
    return true;
}

float CRankingWindow::GetLayerDepth()
{
    return LayerDepth;
}

float CRankingWindow::GetKeyEventOrder()
{
    return 10.f;
}

void CRankingWindow::OpenningProcess()
{
    m_pendingClose = false;
    m_pendingCategory = -1;
    m_pendingRefresh = false;
    m_pendingSelect = -1;

    EnsurePhotoInitialized();
    if (m_photoInitialized)
    {
        m_Photo.CopyPlayer();
        m_Photo.SetAutoupdatePlayer(TRUE);
        m_Photo.SetAnimation(AT_STAND1);
        m_Photo.SetAngle(90.f);
        m_Photo.SetZoom(0.85f);
    }

    RequestCategory(m_category);
}

void CRankingWindow::ClosingProcess()
{
    m_PhotoControl.Suspend();
    m_pendingClose = false;
}

void CRankingWindow::RequestCategory(int category)
{
    m_category = std::clamp(category, 0, CategoryCount - 1);
    m_loading = true;
    m_selectedIndex = -1;
    m_entries.clear();
    m_dirty = true;

    if (SocketClient != nullptr)
    {
        BYTE pkt[5] = {0xC1, 0x05, 0xFA, 0x10, static_cast<BYTE>(m_category)};
        SocketClient->Send(pkt, static_cast<int32_t>(sizeof(pkt)));
    }
}

void CRankingWindow::SelectRow(int index)
{
    if (index < 0 || index >= static_cast<int>(m_entries.size()))
        return;

    m_selectedIndex = index;
    const auto& entry = m_entries[index];

    if (entry.classNumber != 0xFF)
    {
        EnsurePhotoInitialized();
        if (m_photoInitialized)
        {
            m_Photo.SetAutoupdatePlayer(FALSE);
            m_Photo.SetClass(ToClientClass(entry.classNumber));
            std::array<BYTE, AppearanceSize> equipCopy = entry.appearance;
            m_Photo.SetEquipmentPacket(equipCopy.data());
            m_Photo.SetAnimation(AT_STAND1);
        }
    }

    m_dirty = true;
}

void CRankingWindow::HandleRankingPacket(const BYTE* data, int size)
{
    // Header: C2 <hiLen> <loLen> 0xFA 0x11 <cat> <totalCats> <count>
    if (data == nullptr || size < 8 || data[0] != 0xC2 || data[3] != 0xFA || data[4] != 0x11)
        return;

    constexpr int kHeaderSize = 8;
    constexpr int kEntrySize = 44;

    const int category = data[5];
    const int count = data[7];
    if (category >= 0 && category < CategoryCount)
    {
        m_category = category;
    }

    m_entries.clear();
    m_entries.reserve(count);

    for (int i = 0; i < count; ++i)
    {
        const int off = kHeaderSize + (i * kEntrySize);
        if (off + kEntrySize > size)
            break;

        const BYTE* rec = data + off;
        Entry entry;

        char nameBuf[12]{};
        std::memcpy(nameBuf, rec, 11);
        nameBuf[11] = '\0';
        entry.name = nameBuf;

        entry.classNumber = rec[11];
        entry.vipTier = rec[12];
        entry.score = ReadU32LE(rec + 13);
        entry.subValue = ReadU16LE(rec + 17);
        std::memcpy(entry.appearance.data(), rec + 19, AppearanceSize);

        m_entries.push_back(std::move(entry));
    }

    m_loading = false;
    m_selectedIndex = -1;
    if (!m_entries.empty())
    {
        SelectRow(0);
    }
    else
    {
        m_dirty = true;
    }
}

void CRankingWindow::BindRmlModel(Rml::DataModelConstructor& c, RankingRmlModel& model)
{
    c.Bind("title", &model.title);
    c.Bind("category_name", &model.categoryName);
    c.Bind("col_score", &model.colScore);
    c.Bind("col_sub", &model.colSub);
    c.Bind("selected_name", &model.selectedName);
    c.Bind("selected_class", &model.selectedClass);
    c.Bind("selected_score", &model.selectedScore);
    c.Bind("is_guild_view", &model.isGuildView);
    c.Bind("loading", &model.loading);
    c.Bind("empty", &model.empty);

    auto tabType = c.RegisterStruct<RankingCategoryTab>();
    tabType.RegisterMember("index", &RankingCategoryTab::index);
    tabType.RegisterMember("label", &RankingCategoryTab::label);
    tabType.RegisterMember("active", &RankingCategoryTab::active);
    c.RegisterArray<std::vector<RankingCategoryTab>>();
    c.Bind("tabs", &model.tabs);

    auto rowType = c.RegisterStruct<RankingRowModel>();
    rowType.RegisterMember("index", &RankingRowModel::index);
    rowType.RegisterMember("rank_text", &RankingRowModel::rankText);
    rowType.RegisterMember("name", &RankingRowModel::name);
    rowType.RegisterMember("class_name", &RankingRowModel::className);
    rowType.RegisterMember("score_text", &RankingRowModel::scoreText);
    rowType.RegisterMember("sub_text", &RankingRowModel::subText);
    rowType.RegisterMember("vip", &RankingRowModel::vip);
    rowType.RegisterMember("selected", &RankingRowModel::selected);
    c.RegisterArray<std::vector<RankingRowModel>>();
    c.Bind("rows", &model.rows);

    c.BindEventCallback("ranking_select",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args)
                        {
                            if (!args.empty())
                                m_pendingSelect = args[0].Get<int>(-1);
                        });
    c.BindEventCallback("ranking_category",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& args)
                        {
                            if (!args.empty())
                                m_pendingCategory = args[0].Get<int>(0);
                        });
    c.BindEventCallback("ranking_prev",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingCategory = (m_category + CategoryCount - 1) % CategoryCount; });
    c.BindEventCallback("ranking_next",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingCategory = (m_category + 1) % CategoryCount; });
    c.BindEventCallback("ranking_refresh",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingRefresh = true; });
    c.BindEventCallback("ranking_close",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingClose = true; });
}

void CRankingWindow::RebuildModel()
{
    auto& model = m_RmlView.GetModel();
    model.title = "Ranking";
    model.categoryName = kCategoryLabels[m_category];
    model.colScore = kScoreHeaders[m_category];
    model.colSub = kSubHeaders[m_category];
    model.isGuildView = (m_category == 1);
    model.loading = m_loading;
    model.empty = !m_loading && m_entries.empty();

    model.tabs.clear();
    for (int i = 0; i < CategoryCount; ++i)
    {
        model.tabs.push_back({i, kCategoryLabels[i], i == m_category});
    }

    model.rows.clear();
    for (int i = 0; i < static_cast<int>(m_entries.size()); ++i)
    {
        const auto& e = m_entries[i];
        char rankBuf[16]{};
        char scoreBuf[16]{};
        char subBuf[16]{};
        std::snprintf(rankBuf, sizeof(rankBuf), "%02d", i + 1);
        std::snprintf(scoreBuf, sizeof(scoreBuf), "%u", e.score);
        if (kSubHeaders[m_category][0] != '\0')
        {
            std::snprintf(subBuf, sizeof(subBuf), "%u", static_cast<unsigned>(e.subValue));
        }

        model.rows.push_back({
            i,
            rankBuf,
            e.name,
            ClassDisplayName(e.classNumber),
            scoreBuf,
            subBuf,
            static_cast<int>(e.vipTier),
            i == m_selectedIndex,
        });
    }

    if (m_selectedIndex >= 0 && m_selectedIndex < static_cast<int>(m_entries.size()))
    {
        const auto& sel = m_entries[m_selectedIndex];
        char scoreBuf[16]{};
        std::snprintf(scoreBuf, sizeof(scoreBuf), "%u", sel.score);
        model.selectedName = sel.name;
        model.selectedClass = ClassDisplayName(sel.classNumber);
        model.selectedScore = scoreBuf;
    }
    else
    {
        model.selectedName.clear();
        model.selectedClass.clear();
        model.selectedScore.clear();
    }

    for (const char* key : {"title", "category_name", "col_score", "col_sub", "selected_name",
                            "selected_class", "selected_score", "is_guild_view",
                            "loading", "empty", "tabs", "rows"})
    {
        m_RmlView.MarkDirty(key);
    }
}

void OnRankingPacket(const BYTE* data, int size)
{
    if (auto* win = g_pVeyloraRankingWindow)
    {
        win->HandleRankingPacket(data, size);
    }
}
} // namespace VeyloraModules
