#pragma once

#include <RmlUi/Core/Types.h>

#include <vector>

namespace mu::ui::window
{
// A rectangle of the window, physical px: one of the regions the map may paint (see
// CMiniMap::SyncClips()).
struct MiniMapClipEntry
{
    float left = 0.f, top = 0.f, width = 0.f, height = 0.f;
    // -left / -top: .world's offset back to window coordinates (the data expressions have no
    // unary minus).
    float worldLeft = 0.f, worldTop = 0.f;
};

struct MiniMapMarkerEntry
{
    bool portal = false;   // MINI_MAP::Kind 2 (a gate), else an NPC
    float size = 15.f;     // the icon's side, physical px (the original never scaled it)
    Rml::String transform; // CSS matrix() placing the icon element
};

struct MiniMapRmlModel
{
    float textPx = 0.f; // native text size in physical px (RmlNativeTextSize.h)

    std::vector<MiniMapClipEntry> clips;

    Rml::String mapSource;    // the world's mini_map texture, relative to the document
    Rml::String mapTransform; // CSS matrix() placing the 800x800 map element
    std::vector<MiniMapMarkerEntry> markers;
    std::vector<Rml::String> sideLines; // CSS matrix() of each left/right border tile
    Rml::String closeHint;

    // The hovered marker's name (CMiniMap::Check_Btn()), physical px.
    bool hintVisible = false;
    Rml::String hintText;
    float hintLeft = 0.f, hintTop = 0.f, hintWidth = 0.f, hintHeight = 0.f;

    // Zoom & Click-to-Walk Navigator state.
    Rml::String zoomText = "100%";
    bool navVisible = false;
    float navPinSize = 14.f;
    Rml::String navTransform;
    Rml::String navText;
    std::vector<Rml::String> routeDots;
};

struct RadarMiniMapRmlModel
{
    bool collapsed = false;
    float left = 0.f;
    float top = 0.f;

    Rml::String mapSource;
    Rml::String mapTransform;
    std::vector<MiniMapMarkerEntry> markers;
    std::vector<Rml::String> routeDots;
    bool navVisible = false;
    float navPinSize = 10.f;
    Rml::String navTransform;
};

struct EventScheduleEntry
{
    Rml::String name;
    Rml::String countdown;
    bool open = false;
};

struct EventScheduleRmlModel
{
    bool expanded = false;
    float left = 12.f;
    float top = 32.f;
    Rml::String summaryText = "EVENT";
    bool anyOpen = false;
    std::vector<EventScheduleEntry> events;
};
} // namespace mu::ui::window
