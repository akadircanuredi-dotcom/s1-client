#pragma once

#include <RmlUi/Core/Types.h>

#include <vector>

namespace Rml
{
class DataModelConstructor;
}

namespace VeyloraModules
{
struct InvasionTrackerEntry
{
    Rml::String name;
    Rml::String countText;
    bool alive = false;
};

struct InvasionTrackerRmlModel
{
    bool expanded = false;
    bool anyAlive = false;
    float left = 12.f;
    float top = 60.f;
    Rml::String pillText = "GOLDEN / BOSS";
    std::vector<InvasionTrackerEntry> entries;
};

// Parses [INV_SYNC]Name:alive/total;... notice packets sent by VeyloraInvasionTrackerPlugIn.
void HandleInvasionSyncNotice(const wchar_t* text);

// Draggable collapsible Golden Invasion & Field Boss live tracker HUD widget.
class InvasionTrackerHud
{
public:
    void Update(bool fullMiniMapVisible);
    void Release();

private:
    void EnsureView();
    void BindModel(Rml::DataModelConstructor& c, InvasionTrackerRmlModel& model);
    void HandleDragAndToggle();

    struct Impl;
    Impl* m_impl = nullptr;

    bool m_expanded = false;
    bool m_posInitialized = false;
    unsigned long long m_lastRevision = 0;
    float m_posX = 12.f;
    float m_posY = 60.f;
    bool m_dragActive = false;
    bool m_dragMoved = false;
    bool m_dragIsPill = false;
    float m_dragStartMouseX = 0.f;
    float m_dragStartMouseY = 0.f;
    float m_dragStartX = 0.f;
    float m_dragStartY = 0.f;
};
} // namespace VeyloraModules
