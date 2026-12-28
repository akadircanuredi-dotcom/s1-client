#pragma once

#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowObject.h"
#include "UI/RmlBridge/RmlStackingOrder.h"
#include "UI/RmlBridge/RmlThemedView.h"

#include <RmlUi/Core/Types.h>

#include <chrono>
#include <cstdint>

namespace VeyloraModules
{
struct VipInfoRmlModel
{
    Rml::String title;
    Rml::String tierName;
    Rml::String statusText;
    Rml::String timeLabel;
    Rml::String timeValue;
    Rml::String colFeature;
    Rml::String rowExp;
    Rml::String rowChaos;
    Rml::String rowWare;
    Rml::String rowBank;
    Rml::String footerNote;
    Rml::String closeLabel;
    bool isFree = true;
    bool isSilver = false;
    bool isGold = false;
    bool loading = false;
};

class CVipInfoWindow : public mu::ui::window::CObject
{
public:
    static constexpr float LayerDepth = UI::RmlBridge::ForegroundPanelLayerDepth;

    CVipInfoWindow();
    ~CVipInfoWindow() override;

    bool Create(mu::ui::window::CManager* pNewUIMng);
    void Release();

    bool UpdateMouseEvent() override;
    bool UpdateKeyEvent() override;
    bool Update() override;
    bool Render() override;
    Rml::ElementDocument* GetPlacedDocument() const override
    {
        return m_RmlView.Document();
    }

    float GetLayerDepth() override;
    float GetKeyEventOrder() override;

    void OpenningProcess();
    void ClosingProcess();

    void HandleVipInfoPacket(const BYTE* data, int size);

private:
    void BindRmlModel(Rml::DataModelConstructor& c, VipInfoRmlModel& model);
    void OnRmlBuilt();
    void RequestVipInfo();
    void RebuildModel();
    void UpdateCountdownOnly();
    std::uint32_t CurrentRemainingSeconds() const;

    mu::ui::window::CManager* m_pNewUIMng = nullptr;
    std::uint8_t m_tier = 0;
    std::uint32_t m_baseRemainingSeconds = 0;
    std::uint32_t m_lastDisplayedSeconds = 0;
    std::chrono::steady_clock::time_point m_receivedAt{};
    bool m_hasData = false;
    bool m_loading = false;
    bool m_dirty = true;
    bool m_pendingClose = false;
    bool m_pendingRefresh = false;

    UI::RmlBridge::ThemedView<VipInfoRmlModel> m_RmlView{
        "veylora_vip",
        [this](Rml::DataModelConstructor& c, VipInfoRmlModel& model) { BindRmlModel(c, model); },
        {{"Data/Interface/RmlUi/veylora_vip.rml"}},
        {.afterBuild = [this] { OnRmlBuilt(); }},
    };
};

void OnVipInfoPacket(const BYTE* data, int size);
} // namespace VeyloraModules
