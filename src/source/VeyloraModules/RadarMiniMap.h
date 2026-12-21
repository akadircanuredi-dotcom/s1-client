#pragma once

#include "Core/Globals/_struct.h"
#include "UI/HUD/MiniMapRmlModel.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace Rml
{
class DataModelConstructor;
}

namespace VeyloraModules
{
struct RadarMiniMapRmlModel
{
    bool collapsed = false;
    float left = 0.f;
    float top = 0.f;

    Rml::String mapSource;
    Rml::String mapTransform;
    std::vector<mu::ui::window::MiniMapMarkerEntry> markers;
    std::vector<Rml::String> routeDots;
    bool navVisible = false;
    float navPinSize = 10.f;
    Rml::String navTransform;
};

struct RadarMiniMapContext
{
    bool fullMiniMapVisible = false;
    bool hasMap = false;
    const wchar_t* worldName = L"";
    const MINI_MAP* markers = nullptr;
    int maxMarkers = 0;
    bool navActive = false;
    int navWorld = -1;
    int navTargetX = 0;
    int navTargetY = 0;
    const std::vector<std::pair<int, int>>* navWaypoints = nullptr;
    std::size_t navWaypointIdx = 0;
    std::function<void(int, int)> onNavigate;
    std::function<void()> onCancelNav;
};

// Compact 144px round draggable corner radar mini-map module.
class RadarMiniMap
{
public:
    void Update(const RadarMiniMapContext& ctx);
    void Release();

private:
    void EnsureView();
    void BindModel(Rml::DataModelConstructor& c, RadarMiniMapRmlModel& model);
    void AdjustZoom(float delta);
    void HandleClick(const RadarMiniMapContext& ctx);
    void SyncMap(const RadarMiniMapContext& ctx);

    struct Impl;
    Impl* m_impl = nullptr;

    bool m_collapsed = false;
    bool m_posInit = false;
    float m_posX = 0.f;
    float m_posY = 0.f;
    bool m_dragActive = false;
    bool m_dragMoved = false;
    bool m_dragIsPill = false;
    float m_dragStartMouseX = 0.f;
    float m_dragStartMouseY = 0.f;
    float m_dragStartX = 0.f;
    float m_dragStartY = 0.f;
    float m_zoom = 0.75f;
    bool m_pendingNavClick = false;
    float m_pendingClickX = 0.f;
    float m_pendingClickY = 0.f;
    bool m_pendingCancelNav = false;
};
} // namespace VeyloraModules
