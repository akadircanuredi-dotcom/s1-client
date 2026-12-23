#pragma once

#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowObject.h"
#include "UI/Dialogs/JewelBankRmlModel.h"
#include "UI/RmlBridge/RmlStackingOrder.h"
#include "UI/RmlBridge/RmlThemedView.h"
#include "UI/Scaling/UITransform.h"

#include <array>
#include <string>
#include <vector>

namespace mu::ui::window
{
class CJewelBankWindow : public CObject
{
public:
    static constexpr float LayerDepth = UI::RmlBridge::ForegroundPanelLayerDepth;
    static constexpr int WindowHeight = UI::Scaling::DockLogicalBottom;
    static constexpr int EntryCount = 25; // Zen + 9 P1 (Free) + 11 P2 (Silver VIP, incl. Uniria) + 4 P3 (Gold VIP BC/DS)

    CJewelBankWindow();
    ~CJewelBankWindow() override;

    bool Create(CManager* pNewUIMng);
    void Release();

    bool UpdateMouseEvent() override;
    Rml::ElementDocument* GetPlacedDocument() const override
    {
        return m_RmlView.Document();
    }
    bool UpdateKeyEvent() override;
    bool Update() override;
    bool Render() override;

    float GetLayerDepth() override;
    float GetKeyEventOrder() override;

    void OpenningProcess();
    void ClosingProcess();

    // Parses `[JBANK_SYNC]...` and `[JBANK_SYNCP]...` server notices pushed by OpenMU.
    void HandleSyncNotice(const wchar_t* noticeText);

private:
    struct PendingHit
    {
        JewelBankAction action;
        int rowIndex; // -1 targets Zen (kk)
    };

    void ExecutePendingAction(JewelBankAction action, int rowIndex);
    void SendBankCommand(const std::wstring& command);
    void CycleStepAmount();
    void SwitchPage(int page);

    void BindRmlModel(Rml::DataModelConstructor& c, JewelBankRmlModel& model);
    void OnRmlUnloading();
    void BuildRmlUi();
    void SyncRmlModel();
    void SyncContent();

private:
    CManager* m_pNewUIMng = nullptr;
    int m_page = 0;
    int m_stepAmount = 1;
    bool m_autoDeposit = false;
    bool m_dirty = true;
    std::array<int, EntryCount> m_balances{};

    std::vector<PendingHit> m_pendingHits;
    bool m_pendingExit = false;
    bool m_pendingDepositAll = false;
    bool m_pendingTogglePage = false;
    int m_pendingSetPage = -1;
    bool m_pendingCycleStep = false;
    bool m_pendingRefresh = false;
    bool m_pendingToggleAuto = false;

    UI::RmlBridge::ThemedView<JewelBankRmlModel> m_RmlView{
        "jewel_bank",
        [this](Rml::DataModelConstructor& c, JewelBankRmlModel& model) { BindRmlModel(c, model); },
        {{"Data/Interface/RmlUi/jewel_bank.rml"}},
        {.beforeUnload = [this] { OnRmlUnloading(); }},
    };
};
} // namespace mu::ui::window
