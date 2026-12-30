#include "stdafx.h"
#include "VeyloraModules/EventScheduleHud.h"

#include "Audio/DSPlaySound.h"
#include "Core/Content/ContentStore.h"
#include "Data/GameData/Common/DataJson.h"
#include "Scenes/SceneCore.h"
#include "UI/Core/WindowCommon.h"
#include "UI/Core/WindowSystem.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlThemedView.h"
#include "VeyloraModules/HudInputGuard.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <memory>

extern float g_fWindowMouseX;
extern float g_fWindowMouseY;
extern unsigned int WindowWidth;
extern unsigned int WindowHeight;
extern EGameScene SceneFlag;

namespace
{
constexpr float kPillWidth = 118.f;
constexpr float kPillHeight = 22.f;
constexpr float kPanelWidth = 196.f;
constexpr float kPanelHeight = 218.f;
constexpr float kDragThreshold = 5.f;

template <typename Model, typename T>
void SyncField(RmlModelBinder<Model>& binder, T Model::* field, const char* name, T value)
{
    Model& model = binder.GetModel();
    if (model.*field == value)
        return;
    model.*field = std::move(value);
    binder.MarkDirty(name);
}

int ParseHHMM(const std::string& text)
{
    int hh = 0;
    int mm = 0;
    if (std::sscanf(text.c_str(), "%d:%d", &hh, &mm) == 2 && hh >= 0 && hh < 24 && mm >= 0 && mm < 60)
    {
        return hh * 3600 + mm * 60;
    }
    return -1;
}

Rml::String FormatCountdown(int seconds)
{
    if (seconds < 0)
        seconds = 0;
    const int hh = seconds / 3600;
    const int mm = (seconds % 3600) / 60;
    const int ss = seconds % 60;
    char buf[32];
    if (hh > 0)
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hh, mm, ss);
    else
        std::snprintf(buf, sizeof(buf), "%02d:%02d", mm, ss);
    return Rml::String(buf);
}
} // namespace

namespace VeyloraModules
{
struct EventScheduleHud::Impl
{
    using EventScheduleView = UI::RmlBridge::ThemedView<EventScheduleRmlModel>;
    std::unique_ptr<EventScheduleView> view;
};

void EventScheduleHud::EnsureView()
{
    if (m_impl == nullptr)
        m_impl = new Impl();
    if (!m_impl->view)
    {
        using EventScheduleView = UI::RmlBridge::ThemedView<EventScheduleRmlModel>;
        m_impl->view = std::make_unique<EventScheduleView>(
            "event_schedule_hud",
            [this](Rml::DataModelConstructor& c, EventScheduleRmlModel& model) { BindModel(c, model); },
            std::vector<UI::RmlBridge::ThemedDocumentSpec>{{"Data/Interface/RmlUi/event_schedule_hud.rml"}});
    }
    m_impl->view->Ensure();
}

void EventScheduleHud::Release()
{
    if (m_impl != nullptr)
    {
        if (m_impl->view)
            m_impl->view->Release();
        delete m_impl;
        m_impl = nullptr;
    }
}

void EventScheduleHud::LoadSchedule()
{
    if (m_scheduleLoaded)
        return;
    m_scheduleLoaded = true;
    m_schedule.clear();
    m_utcOffsetMin = 0;

    if (const auto bytes = Content::ReadFile(L"Data\\Interface\\RmlUi\\event_schedule.json"))
    {
        try
        {
            const auto doc = Data::Json::OrderedJson::parse(*bytes);
            if (doc.contains("utcOffsetMinutes") && doc["utcOffsetMinutes"].is_number_integer())
            {
                m_utcOffsetMin = doc["utcOffsetMinutes"].get<int>();
            }
            if (doc.contains("events") && doc["events"].is_array())
            {
                for (const auto& item : doc["events"])
                {
                    EventScheduleDef def;
                    def.name = item.value("name", "");
                    def.shortName = item.value("shortName", def.name);
                    def.durationMinutes = item.value("durationMinutes", 20);
                    if (item.contains("times") && item["times"].is_array())
                    {
                        for (const auto& t : item["times"])
                        {
                            if (!t.is_string())
                                continue;
                            const int sec = ParseHHMM(t.get<std::string>());
                            if (sec >= 0)
                                def.startSecondsOfDay.push_back(sec);
                        }
                    }
                    if (!def.name.empty() && !def.startSecondsOfDay.empty())
                    {
                        m_schedule.push_back(std::move(def));
                    }
                }
            }
        }
        catch (...)
        {
            m_schedule.clear();
        }
    }

    if (m_schedule.empty())
    {
        auto addDef = [&](const char* name, const char* shortName, int durMin, std::initializer_list<const char*> times)
        {
            EventScheduleDef def;
            def.name = name;
            def.shortName = shortName;
            def.durationMinutes = durMin;
            for (const char* t : times)
            {
                const int sec = ParseHHMM(t);
                if (sec >= 0)
                    def.startSecondsOfDay.push_back(sec);
            }
            m_schedule.push_back(std::move(def));
        };
        addDef("Blood Castle", "BC", 20, {"01:00", "05:00", "09:00", "13:00", "17:00", "21:00"});
        addDef("Devil Square", "DS", 25, {"00:00", "04:00", "08:00", "12:00", "16:00", "20:00"});
        addDef("Chaos Castle", "CC", 15, {"10:00", "22:00"});
        addDef("Golden Invasion", "GOLD", 30, {"00:30", "04:30", "08:30", "12:30", "16:30", "20:30"});
        addDef("Red Dragon", "DRAG", 30, {"01:30", "05:30", "09:30", "13:30", "17:30", "21:30"});
        addDef("White Wizard", "WW", 30, {"02:30", "06:30", "10:30", "14:30", "18:30", "22:30"});
        addDef("Happy Hour", "EXP", 60, {"00:05", "06:05", "12:05", "18:05"});
    }
}

void EventScheduleHud::BindModel(Rml::DataModelConstructor& c, EventScheduleRmlModel& model)
{
    c.Bind("expanded", &model.expanded);
    c.Bind("left", &model.left);
    c.Bind("top", &model.top);
    c.Bind("summary_text", &model.summaryText);
    c.Bind("clock_short", &model.clockShort);
    c.Bind("local_time_text", &model.localTimeText);
    c.Bind("server_time_text", &model.serverTimeText);
    c.Bind("any_open", &model.anyOpen);

    auto entry = c.RegisterStruct<EventScheduleEntry>();
    entry.RegisterMember("name", &EventScheduleEntry::name);
    entry.RegisterMember("countdown", &EventScheduleEntry::countdown);
    entry.RegisterMember("open", &EventScheduleEntry::open);
    c.RegisterArray<std::vector<EventScheduleEntry>>();
    c.Bind("events", &model.events);

    c.BindEventCallback("event_timer_pill_mousedown",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (!HudInputGuard::IsLeftMouseEvent(event) ||
                                HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kEventScheduleHudDepth))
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
    c.BindEventCallback("event_timer_drag_start",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (!HudInputGuard::IsLeftMouseEvent(event) ||
                                HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kEventScheduleHudDepth))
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
    c.BindEventCallback("event_timer_close",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kEventScheduleHudDepth))
                            {
                                return;
                            }
                            event.StopPropagation();
                            m_dragActive = false;
                            m_dragMoved = false;
                            m_dragIsPill = false;
                            m_expanded = false;
                            PlayBuffer(SOUND_CLICK01);
                        });
}

void EventScheduleHud::HandleDragAndToggle()
{
    if (!m_dragActive)
        return;

    const bool leftMouseHeld = mu::ui::window::IsRepeat(VK_LBUTTON) || mu::ui::window::IsPress(VK_LBUTTON);
    if (leftMouseHeld)
    {
        const float dx = g_fWindowMouseX - m_dragStartMouseX;
        const float dy = g_fWindowMouseY - m_dragStartMouseY;
        if (std::fabs(dx) > kDragThreshold || std::fabs(dy) > kDragThreshold)
        {
            m_dragMoved = true;
        }
        if (m_dragMoved)
        {
            const float boxW = m_expanded ? kPanelWidth : kPillWidth;
            const float boxH = m_expanded ? kPanelHeight : kPillHeight;
            const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - boxW);
            const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - boxH);
            m_posX = std::clamp(m_dragStartX + dx, 0.f, maxX);
            m_posY = std::clamp(m_dragStartY + dy, 0.f, maxY);
        }
        return;
    }

    const bool wasMoved = m_dragMoved;
    const bool wasPill = m_dragIsPill;
    m_dragActive = false;
    m_dragMoved = false;
    m_dragIsPill = false;
    if (!wasMoved && wasPill)
    {
        m_expanded = true;
        const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - kPanelWidth);
        const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - kPanelHeight);
        m_posX = std::clamp(m_posX, 0.f, maxX);
        m_posY = std::clamp(m_posY, 0.f, maxY);
        m_lastSecond = -1;
        PlayBuffer(SOUND_CLICK01);
    }
}

void EventScheduleHud::Update(bool fullMiniMapVisible)
{
    HandleDragAndToggle();
    EnsureView();
    if (!m_impl || !m_impl->view || !m_impl->view->Document())
        return;

    const bool inShop = g_pNewUISystem != nullptr && g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_INGAMESHOP);
    const bool visible = (SceneFlag == MAIN_SCENE) && !fullMiniMapVisible && !inShop && Hero != nullptr;
    UI::RmlBridge::SyncDocumentVisibilityInFront(m_impl->view->Document(), visible);
    if (!visible)
    {
        m_dragActive = false;
        m_dragMoved = false;
        return;
    }

    LoadSchedule();

    if (!m_posInitialized && WindowWidth > 0 && WindowHeight > 0)
    {
        m_posInitialized = true;
        m_posX = std::max(0.f, static_cast<float>(WindowWidth) - kPillWidth - 16.f);
        m_posY = std::max(0.f, static_cast<float>(WindowHeight) - 178.f);
    }

    const float boxW = m_expanded ? kPanelWidth : kPillWidth;
    const float boxH = m_expanded ? kPanelHeight : kPillHeight;
    m_posX = std::clamp(m_posX, 0.f, std::max(0.f, static_cast<float>(WindowWidth) - boxW));
    m_posY = std::clamp(m_posY, 0.f, std::max(0.f, static_cast<float>(WindowHeight) - boxH));

    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::expanded, "expanded", m_expanded);
    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::left, "left", m_posX);
    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::top, "top", m_posY);

    const bool pointerBlocked =
        !m_dragActive &&
        HudInputGuard::IsPointBlockedForBackgroundHud({g_fWindowMouseX, g_fWindowMouseY},
                                                      HudInputGuard::kEventScheduleHudDepth);
    HudInputGuard::SyncInteractivePointerEvents(
        m_impl->view->Document(), {".et-pill", ".et-title", ".et-close-btn"}, pointerBlocked);

    const std::time_t nowUtc = std::time(nullptr);
    if (static_cast<long long>(nowUtc) == m_lastSecond)
        return;
    m_lastSecond = static_cast<long long>(nowUtc);

    const std::time_t shifted = nowUtc + static_cast<std::time_t>(m_utcOffsetMin) * 60;
    std::tm utcTm{};
#if defined(_WIN32)
    gmtime_s(&utcTm, &shifted);
#else
    gmtime_r(&shifted, &utcTm);
#endif
    const int curSec = utcTm.tm_hour * 3600 + utcTm.tm_min * 60 + utcTm.tm_sec;
    constexpr int kDaySec = 86400;

    // [VEYLORA-CUSTOM START] Update Local Time and Server Time (UTC) clock strings (#64).
    std::tm localTm{};
#if defined(_WIN32)
    localtime_s(&localTm, &nowUtc);
#else
    localtime_r(&nowUtc, &localTm);
#endif
    char shortClockBuf[64];
    std::snprintf(shortClockBuf, sizeof(shortClockBuf), "LOC %02d:%02d | SRV %02d:%02d",
                  localTm.tm_hour, localTm.tm_min, utcTm.tm_hour, utcTm.tm_min);
    char locBuf[32];
    std::snprintf(locBuf, sizeof(locBuf), "%02d:%02d:%02d",
                  localTm.tm_hour, localTm.tm_min, localTm.tm_sec);
    char srvBuf[32];
    std::snprintf(srvBuf, sizeof(srvBuf), "%02d:%02d:%02d UTC",
                  utcTm.tm_hour, utcTm.tm_min, utcTm.tm_sec);
    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::clockShort, "clock_short", Rml::String(shortClockBuf));
    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::localTimeText, "local_time_text", Rml::String(locBuf));
    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::serverTimeText, "server_time_text", Rml::String(srvBuf));
    // [VEYLORA-CUSTOM END]

    std::vector<EventScheduleEntry> entries;
    entries.reserve(m_schedule.size());
    bool anyOpen = false;
    int bestOpenIdx = -1;
    int bestNextSec = kDaySec + 1;
    int bestNextIdx = -1;

    for (std::size_t i = 0; i < m_schedule.size(); ++i)
    {
        const EventScheduleDef& def = m_schedule[i];
        const int durSec = def.durationMinutes * 60;
        bool isOpen = false;
        int minDelta = kDaySec + 1;

        for (const int startSec : def.startSecondsOfDay)
        {
            const int elapsed = (curSec - startSec + kDaySec) % kDaySec;
            if (elapsed >= 0 && elapsed < durSec)
            {
                isOpen = true;
                break;
            }
            const int delta = (startSec - curSec + kDaySec) % kDaySec;
            const int nextWait = (delta == 0) ? kDaySec : delta;
            if (nextWait < minDelta)
                minDelta = nextWait;
        }

        if (isOpen)
        {
            anyOpen = true;
            if (bestOpenIdx < 0)
                bestOpenIdx = static_cast<int>(i);
            entries.push_back({Rml::String(def.name), Rml::String("OPEN"), true});
        }
        else
        {
            if (minDelta < bestNextSec)
            {
                bestNextSec = minDelta;
                bestNextIdx = static_cast<int>(i);
            }
            entries.push_back({Rml::String(def.name), FormatCountdown(minDelta), false});
        }
    }

    Rml::String summary = "EVENT TIME";
    if (bestOpenIdx >= 0)
    {
        summary = Rml::String(m_schedule[bestOpenIdx].name + " - OPEN");
    }
    else if (bestNextIdx >= 0)
    {
        summary = Rml::String(m_schedule[bestNextIdx].name + " - ") + FormatCountdown(bestNextSec);
    }

    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::anyOpen, "any_open", anyOpen);
    SyncField(m_impl->view->Binder(), &EventScheduleRmlModel::summaryText, "summary_text", std::move(summary));
    m_impl->view->GetModel().events = std::move(entries);
    m_impl->view->MarkDirty("events");
}
} // namespace VeyloraModules
