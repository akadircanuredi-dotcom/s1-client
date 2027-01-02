#include "stdafx.h"
#include "I18N/All.h"

#include "UI/Dialogs/JewelBankWindow.h"

#include "Audio/DSPlaySound.h"
#include "Character/CharacterManager.h"
#include "Core/Season1Config.h"
#include "Core/Utilities/StringUtils.h"
#include "Engine/Object/ZzzCharacter.h"
#include "Network/Server/WSclient.h"
#include "Render/RmlUi/RmlUiRuntime.h"
#include "Render/Text/CUIRenderText.h"
#include "UI/Core/WindowCommon.h"
#include "UI/Core/WindowSystem.h"
#include "UI/HUD/HudUpdates.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlNativeTextSize.h"
#include "UI/RmlBridge/RmlPointer.h"
#include "UI/RmlBridge/RmlSyncField.h"

#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string_view>
#include <cwchar>

using namespace SEASON3B;
using namespace mu::ui::window;

namespace
{
constexpr wchar_t kSyncPrefix[] = L"[JBANK_SYNC]";
constexpr wchar_t kSyncAppendPrefix[] = L"[JBANK_SYNCP]";

struct EntryDef
{
    const char* key;
    const char* syncCode;
    const char* displayName;
    int page;
    int maxPerCommand;
};

const std::array<EntryDef, CJewelBankWindow::EntryCount> kEntries = {{
    {"zen", "z", "Money (kk)", 0, 2000},
    {"chaos", "c", "Jewel of Chaos", 0, 32},
    {"bless", "b", "Jewel of Bless", 0, 32},
    {"soul", "s", "Jewel of Soul", 0, 32},
    {"life", "l", "Jewel of Life", 0, 32},
    {"creation", "cr", "Jewel of Creation", 0, 32},
    {"harmony", "h", "Jewel of Harmony", 0, 32},
    {"lowstone", "ls", "Low Refine Stone", 0, 32},
    {"highstone", "hs", "High Ref. Stone", 0, 32},
    {"gemstone", "gm", "Gemstone", 0, 32},
    {"imp", "im", "Imp", 1, 32},
    {"angel", "an", "Guardian Angel", 1, 32},
    {"uniria", "un", "Horn of Uniria", 1, 32},
    {"boxluck", "bl", "Box of Luck", 1, 32},
    {"firecracker", "fc", "Firecracker", 1, 32},
    {"heartlove", "hl", "Heart of Love", 1, 32},
    {"silvermedal", "sm", "Silver Medal", 1, 32},
    {"goldmedal", "gd", "Gold Medal", 1, 32},
    {"luckycoin", "lc", "Lucky Coin", 1, 255},
    {"rena", "rn", "Rena", 1, 32},
    {"signoflord", "sl", "Sign of Lord", 1, 32},
    {"lochfeather", "lf", "Loch's Feather", 1, 32},
    {"crestmonarch", "cm", "Crest of Monarch", 1, 32},
    {"bcscroll4", "s4", "Scroll Arch. +4", 2, 32},
    {"bcscroll5", "s5", "Scroll Arch. +5", 2, 32},
    {"bcscroll6", "s6", "Scroll Arch. +6", 2, 32},
    {"bcscroll7", "s7", "Scroll Arch. +7", 2, 32},
    {"bcbone4", "b4", "Blood Bone +4", 2, 32},
    {"bcbone5", "b5", "Blood Bone +5", 2, 32},
    {"bcbone6", "b6", "Blood Bone +6", 2, 32},
    {"bcbone7", "b7", "Blood Bone +7", 2, 32},
    {"dseye3", "e3", "Devil's Eye +3", 2, 32},
    {"dseye4", "e4", "Devil's Eye +4", 2, 32},
    {"dseye5", "e5", "Devil's Eye +5", 2, 32},
    {"dseye6", "e6", "Devil's Eye +6", 2, 32},
    {"dskey3", "k3", "Devil's Key +3", 2, 32},
    {"dskey4", "k4", "Devil's Key +4", 2, 32},
    {"dskey5", "k5", "Devil's Key +5", 2, 32},
    {"dskey6", "k6", "Devil's Key +6", 2, 32},
}};

int FindEntryIndexBySyncCode(const std::wstring& code)
{
    for (int i = 0; i < CJewelBankWindow::EntryCount; ++i)
    {
        const std::wstring entryCode = StringUtils::NarrowToWide(kEntries[static_cast<size_t>(i)].syncCode);
        if (entryCode == code)
        {
            return i;
        }
    }
    return -1;
}
} // namespace

mu::ui::window::CJewelBankWindow::CJewelBankWindow() = default;

mu::ui::window::CJewelBankWindow::~CJewelBankWindow()
{
    Release();
}

bool mu::ui::window::CJewelBankWindow::Create(CManager* pNewUIMng)
{
    if (pNewUIMng == nullptr)
    {
        return false;
    }

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_JEWEL_BANK, this);
    BuildRmlUi();
    Show(false);
    return true;
}

void mu::ui::window::CJewelBankWindow::Release()
{
    m_RmlView.Release();
    if (m_pNewUIMng != nullptr)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = nullptr;
    }
}

bool mu::ui::window::CJewelBankWindow::UpdateMouseEvent()
{
    if (!UI::RmlBridge::IsPointerOver(m_RmlView.Document()))
    {
        return true;
    }

    return false;
}

bool mu::ui::window::CJewelBankWindow::UpdateKeyEvent()
{
    if (!g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_JEWEL_BANK))
    {
        return true;
    }

    if (mu::ui::window::IsPress(VK_ESCAPE))
    {
        g_pNewUISystem->Hide(mu::ui::window::INTERFACE_JEWEL_BANK);
        PlayBuffer(SOUND_CLICK01);
        return false;
    }

    return true;
}

bool mu::ui::window::CJewelBankWindow::Update()
{
    const bool exit = m_pendingExit;
    const bool depositAll = m_pendingDepositAll;
    const bool togglePage = m_pendingTogglePage;
    const int setPage = m_pendingSetPage;
    const bool cycleStep = m_pendingCycleStep;
    const bool refresh = m_pendingRefresh;
    const bool toggleAuto = m_pendingToggleAuto;
    std::vector<PendingHit> hits;
    hits.swap(m_pendingHits);

    m_pendingExit = false;
    m_pendingDepositAll = false;
    m_pendingTogglePage = false;
    m_pendingSetPage = -1;
    m_pendingCycleStep = false;
    m_pendingRefresh = false;
    m_pendingToggleAuto = false;

    if (IsVisible())
    {
        if (exit)
        {
            g_pNewUISystem->Hide(mu::ui::window::INTERFACE_JEWEL_BANK);
            PlayBuffer(SOUND_CLICK01);
        }
        else if (togglePage)
        {
            SwitchPage((m_page + 1) % 3);
            PlayBuffer(SOUND_CLICK01);
        }
        else if (setPage >= 0 && setPage <= 2)
        {
            SwitchPage(setPage);
            PlayBuffer(SOUND_CLICK01);
        }
        else if (cycleStep)
        {
            CycleStepAmount();
            PlayBuffer(SOUND_CLICK01);
        }
        else if (refresh)
        {
            SendBankCommand(L"/jbank sync");
            PlayBuffer(SOUND_CLICK01);
        }
        else if (toggleAuto)
        {
            m_autoDeposit = !m_autoDeposit;
            m_dirty = true;
            SendBankCommand(m_autoDeposit ? L"/jbank auto on" : L"/jbank auto off");
            PlayBuffer(SOUND_CLICK01);
        }
        else if (depositAll)
        {
            SendBankCommand(L"/jdeposit all");
            PlayBuffer(SOUND_CLICK01);
        }
        else if (!hits.empty())
        {
            ExecutePendingAction(hits.front().action, hits.front().rowIndex);
            PlayBuffer(SOUND_CLICK01);
        }
    }

    SyncRmlModel();
    return true;
}

bool mu::ui::window::CJewelBankWindow::Render()
{
    return true;
}

float mu::ui::window::CJewelBankWindow::GetLayerDepth()
{
    return LayerDepth;
}

float mu::ui::window::CJewelBankWindow::GetKeyEventOrder()
{
    return 7.5f;
}

void mu::ui::window::CJewelBankWindow::OpenningProcess()
{
    m_dirty = true;
    SendBankCommand(L"/jbank sync");
}

void mu::ui::window::CJewelBankWindow::ClosingProcess()
{
    m_pendingHits.clear();
    m_pendingExit = false;
    m_pendingDepositAll = false;
    m_pendingTogglePage = false;
    m_pendingSetPage = -1;
    m_pendingCycleStep = false;
    m_pendingRefresh = false;
    m_pendingToggleAuto = false;
}

void mu::ui::window::CJewelBankWindow::HandleSyncNotice(const wchar_t* noticeText)
{
    if (noticeText == nullptr)
    {
        return;
    }

    const size_t syncLen = std::wcslen(kSyncPrefix);
    const size_t appendLen = std::wcslen(kSyncAppendPrefix);
    const wchar_t* payload = nullptr;

    if (std::wcsncmp(noticeText, kSyncPrefix, syncLen) == 0)
    {
        m_balances.fill(0);
        m_autoDeposit = false;
        payload = noticeText + syncLen;
    }
    else if (std::wcsncmp(noticeText, kSyncAppendPrefix, appendLen) == 0)
    {
        payload = noticeText + appendLen;
    }
    else
    {
        return;
    }

    const std::wstring body(payload);
    size_t pos = 0;
    while (pos < body.size())
    {
        size_t next = body.find(L';', pos);
        if (next == std::wstring::npos)
        {
            next = body.size();
        }

        const std::wstring token = body.substr(pos, next - pos);
        const size_t eq = token.find(L'=');
        if (eq != std::wstring::npos && eq > 0)
        {
            const std::wstring code = token.substr(0, eq);
            const std::wstring valStr = token.substr(eq + 1);
            if (code == L"auto")
            {
                m_autoDeposit = (std::wcstol(valStr.c_str(), nullptr, 10) > 0);
            }
            else
            {
                const int idx = FindEntryIndexBySyncCode(code);
                if (idx >= 0)
                {
                    const int parsed = std::max(0, static_cast<int>(std::wcstol(valStr.c_str(), nullptr, 10)));
                    m_balances[static_cast<size_t>(idx)] = parsed;
                }
            }
        }

        pos = next + 1;
    }

    m_dirty = true;
}

void mu::ui::window::CJewelBankWindow::ExecutePendingAction(JewelBankAction action, int rowIndex)
{
    int entryIdx = -1;
    if (rowIndex == -1)
    {
        entryIdx = 0; // Money (kk)
    }
    else
    {
        int currentRow = 0;
        for (int i = 1; i < EntryCount; ++i)
        {
            const EntryDef& def = kEntries[static_cast<size_t>(i)];
            if (def.page != m_page)
            {
                continue;
            }
            // [VEYLORA-CUSTOM START: Match hidden non-S1 items skipped in SyncRmlModel (#107)]
            if (mu::kSeason1Mode)
            {
                const std::string_view key = def.key;
                if (key == "harmony" || key == "lowstone" || key == "highstone" || key == "gemstone" || key == "luckycoin")
                {
                    continue;
                }
            }
            // [VEYLORA-CUSTOM END]
            if (currentRow == rowIndex)
            {
                entryIdx = i;
                break;
            }
            ++currentRow;
        }
    }

    if (entryIdx < 0 || entryIdx >= EntryCount)
    {
        return;
    }

    const EntryDef& entry = kEntries[static_cast<size_t>(entryIdx)];
    const int effectiveCount = std::min(m_stepAmount, entry.maxPerCommand);
    const std::wstring wKey = StringUtils::NarrowToWide(entry.key);

    if (action == JewelBankAction::Deposit)
    {
        SendBankCommand(L"/jdeposit " + wKey + L" " + std::to_wstring(effectiveCount));
    }
    else if (action == JewelBankAction::Withdraw)
    {
        SendBankCommand(L"/jwithdraw " + wKey + L" " + std::to_wstring(effectiveCount));
    }
}

void mu::ui::window::CJewelBankWindow::SendBankCommand(const std::wstring& command)
{
    if (Hero == nullptr || SocketClient == nullptr)
    {
        return;
    }

    auto* gameServer = SocketClient->ToGameServer();
    if (gameServer == nullptr)
    {
        return;
    }

    gameServer->SendPublicChatMessage(MU_C16(Hero->ID), MU_C16(command.c_str()));
}

void mu::ui::window::CJewelBankWindow::CycleStepAmount()
{
    if (m_stepAmount == 1)
    {
        m_stepAmount = 10;
    }
    else if (m_stepAmount == 10)
    {
        m_stepAmount = 25;
    }
    else
    {
        m_stepAmount = 1;
    }
    m_dirty = true;
}

void mu::ui::window::CJewelBankWindow::SwitchPage(int page)
{
    const int clamped = std::clamp(page, 0, 2);
    if (m_page != clamped)
    {
        m_page = clamped;
        m_dirty = true;
    }
}

void mu::ui::window::CJewelBankWindow::BindRmlModel(Rml::DataModelConstructor& c, JewelBankRmlModel& model)
{
    c.Bind("text_px", &model.textPx);
    c.Bind("small_text_px", &model.smallTextPx);

    c.Bind("page", &model.page);

    c.Bind("title", &model.title);
    c.Bind("step_label", &model.stepLabel);
    c.Bind("refresh_label", &model.refreshLabel);
    c.Bind("deposit_all_label", &model.depositAllLabel);
    c.Bind("page_toggle_label", &model.pageToggleLabel);
    c.Bind("auto_deposit_label", &model.autoDepositLabel);
    c.Bind("auto_deposit", &model.autoDeposit);
    c.Bind("shortcut_hint", &model.shortcutHint);

    c.Bind("zen_label", &model.zenLabel);
    c.Bind("zen_count_text", &model.zenCountText);
    c.Bind("zen_has_balance", &model.zenHasBalance);

    auto rowType = c.RegisterStruct<JewelBankRow>();
    rowType.RegisterMember("key", &JewelBankRow::key);
    rowType.RegisterMember("label", &JewelBankRow::label);
    rowType.RegisterMember("count_text", &JewelBankRow::countText);
    rowType.RegisterMember("has_balance", &JewelBankRow::hasBalance);
    c.RegisterArray<std::vector<JewelBankRow>>();
    c.Bind("rows", &model.rows);

    c.Bind("exit_tooltip", &model.exitTooltip);

    c.BindEventCallback("jbank_hit",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& arguments)
                        {
                            if (arguments.size() == 2)
                            {
                                m_pendingHits.push_back({static_cast<JewelBankAction>(arguments[0].Get<int>(0)),
                                                         arguments[1].Get<int>(-1)});
                            }
                        });
    c.BindEventCallback("jbank_exit",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m_pendingExit = true; });
    c.BindEventCallback("jbank_deposit_all", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingDepositAll = true; });
    c.BindEventCallback("jbank_toggle_page", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingTogglePage = true; });
    c.BindEventCallback("jbank_set_page",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList& arguments)
                        {
                            if (!arguments.empty())
                            {
                                m_pendingSetPage = arguments[0].Get<int>(0);
                            }
                        });
    c.BindEventCallback("jbank_cycle_step", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingCycleStep = true; });
    c.BindEventCallback("jbank_refresh", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingRefresh = true; });
    c.BindEventCallback("jbank_toggle_auto", [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        { m_pendingToggleAuto = true; });

    wchar_t closeText[256] = {};
    mu_swprintf_s(closeText, I18N::Game::CloseS, L"J");
    model.exitTooltip = StringUtils::WideToNarrow(closeText);
}

void mu::ui::window::CJewelBankWindow::OnRmlUnloading()
{
    m_dirty = true;
}

void mu::ui::window::CJewelBankWindow::BuildRmlUi()
{
    m_RmlView.Ensure();
}

void mu::ui::window::CJewelBankWindow::SyncRmlModel()
{
    BuildRmlUi();
    if (!m_RmlView.Document())
    {
        return;
    }

    UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), IsVisible());
    if (!IsVisible())
    {
        return;
    }

    UI::RmlBridge::SyncNativeTextSize(m_RmlView.Binder());
    SyncContent();
}

void mu::ui::window::CJewelBankWindow::SyncContent()
{
    JewelBankRmlModel& model = m_RmlView.GetModel();
    auto& binder = m_RmlView.Binder();

    const float smallPx = std::max(9.f, model.textPx * 0.90f);
    if (model.smallTextPx != smallPx)
    {
        model.smallTextPx = smallPx;
        binder.MarkDirty("small_text_px");
    }

    const std::string nextStepLabel = "x" + std::to_string(m_stepAmount);
    if (!m_dirty && model.page == m_page && model.stepLabel == nextStepLabel && model.autoDeposit == m_autoDeposit)
    {
        return;
    }

    model.page = m_page;
    model.title = "Jewels Bank";
    model.stepLabel = nextStepLabel;
    model.refreshLabel = "Sync";
    model.depositAllLabel = "Dep. All";
    // [VEYLORA-CUSTOM: 3-page Jewel Bank sync & S1 filter]
    model.pageToggleLabel = m_page == 0 ? "Page 2 >" : (m_page == 1 ? "Page 3 >" : "< Page 1");
    model.autoDeposit = m_autoDeposit;
    model.autoDepositLabel = m_autoDeposit ? "Auto: ON" : "Auto: OFF";
    model.shortcutHint = "Hotkey: [J]";

    const int zenBal = m_balances[0];
    model.zenLabel = kEntries[0].displayName;
    model.zenCountText = std::to_string(zenBal);
    model.zenHasBalance = zenBal > 0;

    std::vector<JewelBankRow> nextRows;
    nextRows.reserve(10);
    for (int i = 1; i < EntryCount; ++i)
    {
        const EntryDef& def = kEntries[static_cast<size_t>(i)];
        if (def.page != m_page)
        {
            continue;
        }
        // [VEYLORA-CUSTOM START: Hide non-S1 items from Jewel Bank]
        if (mu::kSeason1Mode)
        {
            const std::string_view key = def.key;
            if (key == "harmony" || key == "lowstone" || key == "highstone" || key == "gemstone" || key == "luckycoin")
            {
                continue;
            }
        }
        // [VEYLORA-CUSTOM END]
        const int bal = m_balances[static_cast<size_t>(i)];
        nextRows.push_back({
            def.key,
            def.displayName,
            std::to_string(bal),
            bal > 0,
        });
    }

    if (model.rows != nextRows)
    {
        model.rows = std::move(nextRows);
        binder.MarkDirty("rows");
    }

    binder.MarkDirty("page");
    binder.MarkDirty("title");
    binder.MarkDirty("step_label");
    binder.MarkDirty("refresh_label");
    binder.MarkDirty("deposit_all_label");
    binder.MarkDirty("page_toggle_label");
    binder.MarkDirty("auto_deposit_label");
    binder.MarkDirty("auto_deposit");
    binder.MarkDirty("shortcut_hint");
    binder.MarkDirty("zen_label");
    binder.MarkDirty("zen_count_text");
    binder.MarkDirty("zen_has_balance");
    m_dirty = false;
}

namespace UI::Hud
{
void HandleJewelBankSyncNotice(const wchar_t* noticeText)
{
    if (auto* jewelBank = g_pJewelBankWindow)
    {
        jewelBank->HandleSyncNotice(noticeText);
    }
}
} // namespace UI::Hud
