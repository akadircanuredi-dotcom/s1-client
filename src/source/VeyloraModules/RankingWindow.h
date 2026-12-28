#pragma once

#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowObject.h"
#include "UI/RmlBridge/RmlStackingOrder.h"
#include "UI/RmlBridge/RmlThemedView.h"
#include "UI/Social/PhotoViewer.h"
#include "UI/Social/PhotoViewerControl.h"

#include <RmlUi/Core/Types.h>

#include <array>
#include <cstdint>
#include <vector>

namespace VeyloraModules
{
struct RankingRowModel
{
    int index = 0;
    Rml::String rankText;
    Rml::String name;
    Rml::String className;
    Rml::String scoreText;
    Rml::String subText;
    int vip = 0;
    bool selected = false;
};

struct RankingCategoryTab
{
    int index = 0;
    Rml::String label;
    bool active = false;
};

struct RankingRmlModel
{
    Rml::String title;
    Rml::String categoryName;
    Rml::String colScore;
    Rml::String colSub;
    Rml::String selectedName;
    Rml::String selectedClass;
    Rml::String selectedScore;
    bool isGuildView = false;
    bool loading = false;
    bool empty = true;
    std::vector<RankingCategoryTab> tabs;
    std::vector<RankingRowModel> rows;
};

class CRankingWindow : public mu::ui::window::CObject
{
public:
    static constexpr float LayerDepth = UI::RmlBridge::ForegroundPanelLayerDepth;
    static constexpr int CategoryCount = 6;
    static constexpr int AppearanceSize = 25;

    struct Entry
    {
        std::string name;
        std::uint8_t classNumber = 0;
        std::uint8_t vipTier = 0;
        std::uint32_t score = 0;
        std::uint16_t subValue = 0;
        std::array<BYTE, AppearanceSize> appearance{};
    };

    CRankingWindow();
    ~CRankingWindow() override;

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

    void HandleRankingPacket(const BYTE* data, int size);

private:
    void BindRmlModel(Rml::DataModelConstructor& c, RankingRmlModel& model);
    void EnsurePhotoInitialized();
    void OnRmlBuilt();
    void OnRmlUnloading();
    void RequestCategory(int category);
    void SelectRow(int index);
    void RebuildModel();

    mu::ui::window::CManager* m_pNewUIMng = nullptr;
    CUIPhotoViewer m_Photo;
    UI::Social::PhotoViewerControl m_PhotoControl;
    bool m_photoInitialized = false;

    int m_category = 0;
    int m_selectedIndex = -1;
    bool m_loading = false;
    bool m_dirty = true;
    bool m_pendingClose = false;
    bool m_pendingRefresh = false;
    int m_pendingCategory = -1;
    int m_pendingSelect = -1;
    std::vector<Entry> m_entries;

    UI::RmlBridge::ThemedView<RankingRmlModel> m_RmlView{
        "veylora_ranking",
        [this](Rml::DataModelConstructor& c, RankingRmlModel& model) { BindRmlModel(c, model); },
        {{"Data/Interface/RmlUi/veylora_ranking.rml"}},
        {.afterBuild = [this] { OnRmlBuilt(); }, .beforeUnload = [this] { OnRmlUnloading(); }},
    };
};

void OnRankingPacket(const BYTE* data, int size);
} // namespace VeyloraModules
