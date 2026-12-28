#pragma once

#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowObject.h"
#include "UI/RmlBridge/RmlStackingOrder.h"
#include "UI/RmlBridge/RmlThemedView.h"

#include <RmlUi/Core/Types.h>

#include <vector>

namespace VeyloraModules
{
struct CommandGuideEntry
{
    Rml::String command;
    Rml::String description;
};

struct CommandListRmlModel
{
    Rml::String title;
    Rml::String sectionCommands;
    Rml::String sectionHotkeys;
    Rml::String closeLabel;
    std::vector<CommandGuideEntry> commands;
    std::vector<CommandGuideEntry> hotkeys;
};

class CCommandListWindow : public mu::ui::window::CObject
{
public:
    static constexpr float LayerDepth = UI::RmlBridge::ForegroundPanelLayerDepth;

    CCommandListWindow();
    ~CCommandListWindow() override;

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

private:
    void BindRmlModel(Rml::DataModelConstructor& c, CommandListRmlModel& model);
    void OnRmlBuilt();
    void PopulateLocalized();

    mu::ui::window::CManager* m_pNewUIMng = nullptr;
    bool m_dirty = true;
    bool m_pendingClose = false;

    UI::RmlBridge::ThemedView<CommandListRmlModel> m_RmlView{
        "veylora_commands",
        [this](Rml::DataModelConstructor& c, CommandListRmlModel& model) { BindRmlModel(c, model); },
        {{"Data/Interface/RmlUi/veylora_commands.rml"}},
        {.afterBuild = [this] { OnRmlBuilt(); }},
    };
};
} // namespace VeyloraModules
