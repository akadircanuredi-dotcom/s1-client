#pragma once

#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowObject.h"
#include "UI/RmlBridge/RmlStackingOrder.h"
#include "UI/RmlBridge/RmlThemedView.h"

#include <RmlUi/Core/Types.h>

#include <array>
#include <cstdint>
#include <vector>

namespace VeyloraModules
{
struct ResetSkillEntryRml
{
    int index = 0;
    Rml::String name;
    Rml::String bonusText;
    Rml::String levelText;
    bool canUpgrade = false;
    Rml::String btnLabel;
};

struct ResetSkillRmlModel
{
    Rml::String title;
    Rml::String summaryText;
    Rml::String auraText;
    Rml::String ruleText;
    Rml::String statusText;
    Rml::String btnClose;
    Rml::String btnReset;
    std::vector<ResetSkillEntryRml> skills;
};

class CResetSkillWindow : public mu::ui::window::CObject
{
public:
    static constexpr float LayerDepth = UI::RmlBridge::ForegroundPanelLayerDepth;

    CResetSkillWindow();
    ~CResetSkillWindow() override;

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

    void HandleResetSkillPacket(const BYTE* data, int size);

private:
    void BindRmlModel(Rml::DataModelConstructor& c, ResetSkillRmlModel& model);
    void OnRmlBuilt();
    void RequestState();
    void RebuildModel();

    mu::ui::window::CManager* m_pNewUIMng = nullptr;
    std::array<std::uint8_t, 8> m_levels{};
    std::uint16_t m_available = 0;
    std::uint16_t m_totalResets = 0;
    std::uint8_t m_auraTier = 0;
    std::uint8_t m_lastStatus = 0;
    bool m_dirty = true;
    bool m_pendingClose = false;

    UI::RmlBridge::ThemedView<ResetSkillRmlModel> m_RmlView{
        "veylora_reset_skills",
        [this](Rml::DataModelConstructor& c, ResetSkillRmlModel& model) { BindRmlModel(c, model); },
        {{"Data/Interface/RmlUi/veylora_reset_skills.rml"}},
        {.afterBuild = [this] { OnRmlBuilt(); }},
    };
};

void OnResetSkillPacket(const BYTE* data, int size);
} // namespace VeyloraModules
