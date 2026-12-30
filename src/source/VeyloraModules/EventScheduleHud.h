#pragma once

#include <RmlUi/Core/Types.h>

#include <string>
#include <vector>

namespace Rml
{
class DataModelConstructor;
}

namespace VeyloraModules
{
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
    Rml::String summaryText = "EVENT TIME";
    Rml::String clockShort = "LOC --:-- | SRV --:--";
    Rml::String localTimeText = "--:--:--";
    Rml::String serverTimeText = "--:--:-- UTC";
    bool anyOpen = false;
    std::vector<EventScheduleEntry> events;
};

// Draggable collapsible EVENT TIME widget backed by Data/Interface/RmlUi/event_schedule.json.
class EventScheduleHud
{
public:
    void Update(bool fullMiniMapVisible);
    void Release();

private:
    struct EventScheduleDef
    {
        std::string name;
        std::string shortName;
        int durationMinutes = 20;
        std::vector<int> startSecondsOfDay;
    };

    void EnsureView();
    void LoadSchedule();
    void BindModel(Rml::DataModelConstructor& c, EventScheduleRmlModel& model);
    void HandleDragAndToggle();

    struct Impl;
    Impl* m_impl = nullptr;

    bool m_expanded = false;
    bool m_posInitialized = false;
    bool m_scheduleLoaded = false;
    int m_utcOffsetMin = 0;
    std::vector<EventScheduleDef> m_schedule;
    long long m_lastSecond = -1;
    float m_posX = 12.f;
    float m_posY = 32.f;
    bool m_dragActive = false;
    bool m_dragMoved = false;
    bool m_dragIsPill = false;
    float m_dragStartMouseX = 0.f;
    float m_dragStartMouseY = 0.f;
    float m_dragStartX = 0.f;
    float m_dragStartY = 0.f;
};
} // namespace VeyloraModules
