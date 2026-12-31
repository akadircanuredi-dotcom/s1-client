#pragma once

#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowObject.h"
#include "UI/RmlBridge/RmlStackingOrder.h"
#include "UI/RmlBridge/RmlThemedView.h"

#include <RmlUi/Core/Types.h>

#include <chrono>
#include <cstdint>
#include <vector>

namespace VeyloraModules
{
struct PartySearchEntryRml
{
    Rml::String master;
    Rml::String members;
    Rml::String mapName;
    Rml::String levelText;
    Rml::String statusText;
    Rml::String joinLabel;
    bool compatible = true;
    bool hasPassword = false;
    bool isOfflevel = false;
};

struct PartySearchRmlModel
{
    Rml::String title;
    Rml::String colLeader;
    Rml::String colMembers;
    Rml::String colMap;
    Rml::String colLevel;
    Rml::String colStatus;
    Rml::String emptyText;
    Rml::String passwordPlaceholder;
    Rml::String btnList;
    Rml::String btnUnlist;
    Rml::String btnRefresh;
    Rml::String btnClose;
    Rml::String btnTransfer;
    Rml::String passwordInput;
    Rml::String footerHint;
    Rml::String lblReMode;
    Rml::String btnReAuto;
    Rml::String btnReOn;
    Rml::String btnReOff;
    Rml::String reMode = "on";
    bool empty = true;
    std::vector<PartySearchEntryRml> entries;
};

class CPartySearchWindow : public mu::ui::window::CObject
{
public:
    static constexpr float LayerDepth = UI::RmlBridge::ForegroundPanelLayerDepth;

    CPartySearchWindow();
    ~CPartySearchWindow() override;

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

    void HandlePartySearchPacket(const BYTE* data, int size);

private:
    struct RawListing
    {
        std::string master;
        std::uint8_t memberCount = 0;
        std::uint8_t maxMembers = 5;
        std::uint16_t masterLevel = 1;
        std::uint8_t mapNumber = 0;
        bool hasPassword = false;
        bool isOfflevel = false;
    };

    void BindRmlModel(Rml::DataModelConstructor& c, PartySearchRmlModel& model);
    void OnRmlBuilt();
    void RequestListings();
    void RebuildModel();

    mu::ui::window::CManager* m_pNewUIMng = nullptr;
    std::vector<RawListing> m_listings;
    std::chrono::steady_clock::time_point m_lastRefresh{};
    bool m_dirty = true;
    bool m_pendingClose = false;
    bool m_pendingRefresh = false;
    std::string m_reMode = "on";

    UI::RmlBridge::ThemedView<PartySearchRmlModel> m_RmlView{
        "veylora_party_search",
        [this](Rml::DataModelConstructor& c, PartySearchRmlModel& model) { BindRmlModel(c, model); },
        {{"Data/Interface/RmlUi/veylora_party_search.rml"}},
        {.afterBuild = [this] { OnRmlBuilt(); }},
    };
};

void OnPartySearchPacket(const BYTE* data, int size);
} // namespace VeyloraModules
