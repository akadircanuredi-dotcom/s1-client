#include "stdafx.h"
#include "VeyloraModules/RadarMiniMap.h"

#include "Audio/DSPlaySound.h"
#include "Core/Utilities/StringUtils.h"
#include "Engine/Object/ZzzCharacter.h"
#include "Scenes/SceneCore.h"
#include "UI/Core/WindowCommon.h"
#include "UI/HUD/MiniMapLayout.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlThemedView.h"
#include "VeyloraModules/HudInputGuard.h"
#include "World/MapInfra/MapManager.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

extern BYTE m_OccupationState;
extern float g_fWindowMouseX;
extern float g_fWindowMouseY;
extern unsigned int WindowWidth;
extern unsigned int WindowHeight;
extern EGameScene SceneFlag;

namespace
{
constexpr float kRadarSize = 144.f;
constexpr float kRadarCollapsedSize = 28.f;
constexpr float kRadarMargin = 12.f;
constexpr float kRadarInitialTop = 32.f;
constexpr float kRadarNpcSize = 8.f;
constexpr float kRadarPortalSize = 12.f;
constexpr float kRadarPinSize = 9.f;
constexpr float kRadarDotSize = 4.f;
constexpr float kRadarDragThreshold = 5.f;

template <typename Model, typename T>
void SyncField(RmlModelBinder<Model>& binder, T Model::* field, const char* name, T value)
{
    Model& model = binder.GetModel();
    if (model.*field == value)
        return;
    model.*field = std::move(value);
    binder.MarkDirty(name);
}

Rml::String MatrixText(const UI::MiniMap::CssMatrix& m)
{
    char buffer[192];
    std::snprintf(buffer, sizeof(buffer), "matrix(%.5f, %.5f, %.5f, %.5f, %.3f, %.3f)", m.a, m.b, m.c, m.d, m.e, m.f);
    return buffer;
}

bool MarkerVisible(const MINI_MAP& data)
{
    if (data.Kind == 2)
        return true;
    return !(gMapManager.WorldActive == WD_34CRYWOLF_1ST && m_OccupationState > 0) ||
           (data.Location[0] == 228 && data.Location[1] == 48 && gMapManager.WorldActive == WD_34CRYWOLF_1ST);
}
} // namespace

namespace VeyloraModules
{
struct RadarMiniMap::Impl
{
    using RadarView = UI::RmlBridge::ThemedView<RadarMiniMapRmlModel>;
    std::unique_ptr<RadarView> view;
};

void RadarMiniMap::EnsureView()
{
    if (m_impl == nullptr)
        m_impl = new Impl();
    if (!m_impl->view)
    {
        using RadarView = UI::RmlBridge::ThemedView<RadarMiniMapRmlModel>;
        m_impl->view = std::make_unique<RadarView>(
            "radar_minimap", [this](Rml::DataModelConstructor& c, RadarMiniMapRmlModel& model) { BindModel(c, model); },
            std::vector<UI::RmlBridge::ThemedDocumentSpec>{{"Data/Interface/RmlUi/radar_minimap.rml"}});
    }
    m_impl->view->Ensure();
}

void RadarMiniMap::Release()
{
    if (m_impl != nullptr)
    {
        if (m_impl->view)
            m_impl->view->Release();
        delete m_impl;
        m_impl = nullptr;
    }
}

void RadarMiniMap::AdjustZoom(float delta)
{
    const float next = std::clamp(m_zoom + delta, 0.25f, 2.00f);
    m_zoom = std::round(next * 4.f) / 4.f;
}

void RadarMiniMap::HandleClick(const RadarMiniMapContext& ctx)
{
    if (Hero == nullptr || Hero->Dead > 0 || !ctx.onNavigate)
        return;

    if (HudInputGuard::IsPointBlockedForBackgroundHud({m_posX + m_pendingClickX, m_posY + m_pendingClickY},
                                                      HudInputGuard::kRadarHudDepth))
    {
        return;
    }

    const float half = kRadarSize * 0.5f;
    const float dx = m_pendingClickX - half;
    const float dy = m_pendingClickY - half;
    if ((dx * dx + dy * dy) > (half * half))
        return;

    const UI::MiniMap::Screen radarScreen{kRadarSize, kRadarSize, 1.f, 1.f, 0.f, 0.f};
    const float length = UI::MiniMap::MapLength * m_zoom;
    const float heroY = (static_cast<float>(Hero->PositionX) / 256.f) * length;
    const float heroX = (static_cast<float>(Hero->PositionY) / 256.f) * length;

    int tx = 0;
    int ty = 0;
    if (!UI::MiniMap::ScreenToMapTile(radarScreen, heroX, heroY, length, UI::MiniMap::MapRotation, m_pendingClickX,
                                      m_pendingClickY, tx, ty))
    {
        return;
    }
    ctx.onNavigate(tx, ty);
}

void RadarMiniMap::BindModel(Rml::DataModelConstructor& c, RadarMiniMapRmlModel& model)
{
    c.Bind("collapsed", &model.collapsed);
    c.Bind("left", &model.left);
    c.Bind("top", &model.top);
    c.Bind("map_source", &model.mapSource);
    c.Bind("map_transform", &model.mapTransform);

    auto marker = c.RegisterStruct<mu::ui::window::MiniMapMarkerEntry>();
    marker.RegisterMember("portal", &mu::ui::window::MiniMapMarkerEntry::portal);
    marker.RegisterMember("size", &mu::ui::window::MiniMapMarkerEntry::size);
    marker.RegisterMember("transform", &mu::ui::window::MiniMapMarkerEntry::transform);
    c.RegisterArray<std::vector<mu::ui::window::MiniMapMarkerEntry>>();
    c.Bind("markers", &model.markers);

    c.RegisterArray<std::vector<Rml::String>>();
    c.Bind("route_dots", &model.routeDots);
    c.Bind("nav_visible", &model.navVisible);
    c.Bind("nav_pin_size", &model.navPinSize);
    c.Bind("nav_transform", &model.navTransform);

    c.BindEventCallback("radar_toggle",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kRadarHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            m_dragActive = false;
                            m_dragMoved = false;
                            m_dragIsPill = false;
                            m_collapsed = !m_collapsed;
                            const float boxW = m_collapsed ? kRadarCollapsedSize : kRadarSize;
                            const float boxH = m_collapsed ? kRadarCollapsedSize : kRadarSize;
                            const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - boxW);
                            const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - boxH);
                            m_posX = std::clamp(m_posX, 0.f, maxX);
                            m_posY = std::clamp(m_posY, 0.f, maxY);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("radar_drag_start",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (!HudInputGuard::IsLeftMouseEvent(event) ||
                                HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kRadarHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            m_dragActive = true;
                            m_dragMoved = false;
                            m_dragIsPill = false;
                            m_dragStartMouseX = g_fWindowMouseX;
                            m_dragStartMouseY = g_fWindowMouseY;
                            m_dragStartX = m_posX;
                            m_dragStartY = m_posY;
                        });
    c.BindEventCallback("radar_pill_mousedown",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (!HudInputGuard::IsLeftMouseEvent(event) ||
                                HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kRadarHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            m_dragActive = true;
                            m_dragMoved = false;
                            m_dragIsPill = true;
                            m_dragStartMouseX = g_fWindowMouseX;
                            m_dragStartMouseY = g_fWindowMouseY;
                            m_dragStartX = m_posX;
                            m_dragStartY = m_posY;
                        });
    c.BindEventCallback("radar_zoom_in",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kRadarHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            AdjustZoom(0.25f);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("radar_zoom_out",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kRadarHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            AdjustZoom(-0.25f);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("radar_nav_cancel",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kRadarHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            m_pendingCancelNav = true;
                            PlayBuffer(SOUND_CLICK01);
                        });
}

void RadarMiniMap::Update(const RadarMiniMapContext& ctx)
{
    if (m_pendingCancelNav)
    {
        m_pendingCancelNav = false;
        if (ctx.onCancelNav)
            ctx.onCancelNav();
    }

    if (m_pendingNavClick)
    {
        m_pendingNavClick = false;
        HandleClick(ctx);
    }

    if (m_dragActive)
    {
        const bool leftMouseHeld = mu::ui::window::IsRepeat(VK_LBUTTON) || mu::ui::window::IsPress(VK_LBUTTON);
        if (leftMouseHeld)
        {
            const float dx = g_fWindowMouseX - m_dragStartMouseX;
            const float dy = g_fWindowMouseY - m_dragStartMouseY;
            if (std::fabs(dx) > kRadarDragThreshold || std::fabs(dy) > kRadarDragThreshold)
                m_dragMoved = true;
            if (m_dragMoved)
            {
                const float boxW = m_collapsed ? kRadarCollapsedSize : kRadarSize;
                const float boxH = m_collapsed ? kRadarCollapsedSize : kRadarSize;
                const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - boxW);
                const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - boxH);
                m_posX = std::clamp(m_dragStartX + dx, 0.f, maxX);
                m_posY = std::clamp(m_dragStartY + dy, 0.f, maxY);
            }
        }
        else
        {
            const bool wasMoved = m_dragMoved;
            const bool wasPill = m_dragIsPill;
            m_dragActive = false;
            m_dragMoved = false;
            m_dragIsPill = false;
            if (!wasMoved)
            {
                if (wasPill)
                {
                    m_collapsed = false;
                    const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - kRadarSize);
                    const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - kRadarSize);
                    m_posX = std::clamp(m_posX, 0.f, maxX);
                    m_posY = std::clamp(m_posY, 0.f, maxY);
                    PlayBuffer(SOUND_CLICK01);
                }
                else
                {
                    m_pendingClickX = g_fWindowMouseX - m_posX;
                    m_pendingClickY = g_fWindowMouseY - m_posY;
                    HandleClick(ctx);
                }
            }
        }
    }
    else if (ctx.navActive && !ctx.fullMiniMapVisible && mu::ui::window::IsPress(VK_LBUTTON))
    {
        const float boxW = m_collapsed ? kRadarCollapsedSize : kRadarSize;
        const float boxH = m_collapsed ? kRadarCollapsedSize : kRadarSize;
        const bool insideRadar = g_fWindowMouseX >= m_posX && g_fWindowMouseX <= (m_posX + boxW) &&
                                 g_fWindowMouseY >= m_posY && g_fWindowMouseY <= (m_posY + boxH);
        const bool blockedByUi =
            HudInputGuard::IsPointBlockedForBackgroundHud({g_fWindowMouseX, g_fWindowMouseY},
                                                          HudInputGuard::kRadarHudDepth) ||
            (g_pMainFrame != nullptr && g_pMainFrame->IsMouseOverHud());
        if (!insideRadar && !blockedByUi && ctx.onCancelNav)
        {
            ctx.onCancelNav();
        }
    }

    EnsureView();
    if (!m_impl || !m_impl->view || !m_impl->view->Document())
        return;

    const bool radarVisible = (SceneFlag == MAIN_SCENE) && !ctx.fullMiniMapVisible && ctx.hasMap && Hero != nullptr;
    UI::RmlBridge::SyncDocumentVisibilityInFront(m_impl->view->Document(), radarVisible);
    if (!radarVisible)
    {
        m_dragActive = false;
        m_dragMoved = false;
        return;
    }

    if (!m_posInit && WindowWidth > 0 && WindowHeight > 0)
    {
        m_posInit = true;
        m_posX = std::max(0.f, static_cast<float>(WindowWidth) - kRadarSize - kRadarMargin);
        m_posY = kRadarInitialTop;
    }

    const float boxW = m_collapsed ? kRadarCollapsedSize : kRadarSize;
    const float boxH = m_collapsed ? kRadarCollapsedSize : kRadarSize;
    m_posX = std::clamp(m_posX, 0.f, std::max(0.f, static_cast<float>(WindowWidth) - boxW));
    m_posY = std::clamp(m_posY, 0.f, std::max(0.f, static_cast<float>(WindowHeight) - boxH));

    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::collapsed, "collapsed", m_collapsed);
    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::left, "left", m_posX);
    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::top, "top", m_posY);

    if (!m_collapsed)
    {
        SyncMap(ctx);
    }

    const bool pointerBlocked =
        !m_dragActive &&
        HudInputGuard::IsPointBlockedForBackgroundHud({g_fWindowMouseX, g_fWindowMouseY},
                                                      HudInputGuard::kRadarHudDepth);
    HudInputGuard::SyncInteractivePointerEvents(
        m_impl->view->Document(), {".radar-pill", ".radar-hit", ".radar-ctrl"}, pointerBlocked);
}

void RadarMiniMap::SyncMap(const RadarMiniMapContext& ctx)
{
    const UI::MiniMap::Screen radarScreen{kRadarSize, kRadarSize, 1.f, 1.f, 0.f, 0.f};
    const float baseLength = UI::MiniMap::MapLength;
    const float length = baseLength * m_zoom;
    const float heroY = (static_cast<float>(Hero->PositionX) / 256.f) * length;
    const float heroX = (static_cast<float>(Hero->PositionY) / 256.f) * length;

    Rml::String source;
    if (ctx.worldName != nullptr && ctx.worldName[0] != L'\0')
        source = "../../../../" + StringUtils::WideToNarrow(ctx.worldName) + "/mini_map.tga";
    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::mapSource, "map_source", std::move(source));

    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::mapTransform, "map_transform",
              MatrixText(UI::MiniMap::ElementToQuad(
                  UI::MiniMap::MapQuad(radarScreen, heroX, heroY, length, UI::MiniMap::MapRotation), baseLength,
                  baseLength)));

    const bool showNav = ctx.navActive && gMapManager.WorldActive == ctx.navWorld;
    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::navVisible, "nav_visible", showNav);
    std::vector<Rml::String> routeDots;
    if (showNav)
    {
        const float navY = (static_cast<float>(ctx.navTargetX) / 256.f) * length;
        const float navX = (static_cast<float>(ctx.navTargetY) / 256.f) * length;
        SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::navPinSize, "nav_pin_size", kRadarPinSize);
        const UI::MiniMap::Quad navQuad = UI::MiniMap::NavPinQuad(radarScreen, heroX, heroY, navX, navY, kRadarPinSize,
                                                                  length, UI::MiniMap::MapRotation);
        SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::navTransform, "nav_transform",
                  MatrixText(UI::MiniMap::ElementToQuad(navQuad, kRadarPinSize, kRadarPinSize)));

        if (ctx.navWaypoints != nullptr && ctx.navWaypointIdx < ctx.navWaypoints->size())
        {
            const std::size_t remaining = ctx.navWaypoints->size() - ctx.navWaypointIdx;
            const std::size_t stride = std::max<std::size_t>(4, remaining / 60);
            routeDots.reserve((remaining / stride) + 1);
            for (std::size_t i = ctx.navWaypointIdx; i < ctx.navWaypoints->size(); i += stride)
            {
                const auto [wx, wy] = (*ctx.navWaypoints)[i];
                if (std::max(std::abs(wx - Hero->PositionX), std::abs(wy - Hero->PositionY)) <= 2)
                    continue;
                if (std::max(std::abs(wx - ctx.navTargetX), std::abs(wy - ctx.navTargetY)) <= 2)
                    continue;
                const float dotY = (static_cast<float>(wx) / 256.f) * length;
                const float dotX = (static_cast<float>(wy) / 256.f) * length;
                routeDots.push_back(MatrixText(
                    UI::MiniMap::ElementToQuad(UI::MiniMap::NavPinQuad(radarScreen, heroX, heroY, dotX, dotY,
                                                                       kRadarDotSize, length, UI::MiniMap::MapRotation),
                                               kRadarDotSize, kRadarDotSize)));
            }
        }
    }
    SyncField(m_impl->view->Binder(), &RadarMiniMapRmlModel::routeDots, "route_dots", std::move(routeDots));

    const float maxRadiusSq = (kRadarSize * 0.5f + 12.f) * (kRadarSize * 0.5f + 12.f);
    std::vector<mu::ui::window::MiniMapMarkerEntry> markers;
    if (ctx.markers != nullptr)
    {
        for (int i = 0; i < ctx.maxMarkers; ++i)
        {
            const MINI_MAP& data = ctx.markers[i];
            if (data.Kind <= 0)
                break;
            if (data.Kind != 1 && data.Kind != 2)
                continue;
            if (!MarkerVisible(data))
                continue;

            const bool portal = data.Kind == 2;
            const float size = portal ? kRadarPortalSize : kRadarNpcSize;
            const float pointY = (static_cast<float>(data.Location[0]) / 256.f) * length;
            const float pointX = (static_cast<float>(data.Location[1]) / 256.f) * length;
            const UI::MiniMap::Quad quad = UI::MiniMap::NavPinQuad(radarScreen, heroX, heroY, pointX, pointY, size,
                                                                   length, UI::MiniMap::MapRotation);
            const float cx = (quad.topLeft.x + quad.topRight.x) * 0.5f - kRadarSize * 0.5f;
            const float cy = (quad.topLeft.y + quad.bottomLeft.y) * 0.5f - kRadarSize * 0.5f;
            if ((cx * cx + cy * cy) > maxRadiusSq)
                continue;
            markers.push_back({portal, size, MatrixText(UI::MiniMap::ElementToQuad(quad, size, size))});
        }
    }

    auto& model = m_impl->view->GetModel();
    bool same = model.markers.size() == markers.size();
    for (std::size_t i = 0; same && i < markers.size(); ++i)
    {
        const auto& a = model.markers[i];
        const auto& b = markers[i];
        same = (a.portal == b.portal && a.size == b.size && a.transform == b.transform);
    }
    if (!same)
    {
        model.markers = std::move(markers);
        m_impl->view->MarkDirty("markers");
    }
}
} // namespace VeyloraModules
