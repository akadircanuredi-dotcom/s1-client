#pragma once

#include "UI/Core/WindowObject.h"
#include "UI/Core/WindowManager.h"
#include "UI/HUD/MainFrameWindow.h"
#include "UI/HUD/ChatLogWindow.h"
#include "UI/Inventory/MyInventory.h"
#include "UI/HUD/MiniMapLayout.h"
#include "UI/HUD/MiniMapRmlModel.h"
#include "UI/RmlBridge/RmlThemedView.h"

#include <string>
#include <utility>
#include <vector>

namespace Rml
{
class ElementDocument;
}

namespace mu::ui::window
{
// The full-screen mini map. mini_map.rml draws it; C++ keeps the world's marker data, the
// hero's position, the turned quads of the map and its markers (MiniMapLayout.h), the marker
// name hint, Tab/Escape and the close request.
class CMiniMap : public CObject
{
public:
    bool m_bSuccess;

    CMiniMap();
    virtual ~CMiniMap();

    bool Create(CManager* pNewUIMng);
    void Release();

    void SetBtnPos(int Num, float x, float y, float nx, float ny);

    bool UpdateMouseEvent();
    bool UpdateKeyEvent();
    bool Update();
    bool Render();

    float GetLayerDepth(); //. 8.1f

    void OpenningProcess();
    void ClosingProcess();
    void LoadImages(const wchar_t* Filename);
    void UnloadImages();

private:
    void BuildRmlUi();
    void SyncRmlModel();
    void SyncScreen();
    void SyncMap();
    void SyncHint();
    void SyncClips();
    void UpdateNavigator();
    void ClearNavigator();
    void AdjustZoom(float delta);
    void HandleNavigatorClick();
    void BindRadarRmlModel(Rml::DataModelConstructor& c, RadarMiniMapRmlModel& model);
    void SyncRadarModel();
    void SyncRadarMap();
    void AdjustRadarZoom(float delta);
    void HandleRadarClick();
    void BindEventTimerRmlModel(Rml::DataModelConstructor& c, EventScheduleRmlModel& model);
    void LoadEventSchedule();
    void SyncEventTimerModel();

    struct EventScheduleDef
    {
        std::string name;
        std::string shortName;
        int durationMinutes = 20;
        std::vector<int> startSecondsOfDay;
    };

    CManager* m_pNewUIMng;
    MINI_MAP m_Mini_Map_Data[MAX_MINI_MAP_DATA];
    float m_Btn_Loc[MAX_MINI_MAP_DATA][4];

    // The world folder (e.g. L"World1") whose mini_map texture the document shows.
    std::wstring m_WorldName;

    void BindRmlModel(Rml::DataModelConstructor& c, MiniMapRmlModel& model);
    UI::RmlBridge::ThemedView<MiniMapRmlModel> m_RmlView{"mini_map",
                                                         [this](Rml::DataModelConstructor& c, MiniMapRmlModel& model)
                                                         { BindRmlModel(c, model); },
                                                         {{"Data/Interface/RmlUi/mini_map.rml"}}};
    UI::RmlBridge::ThemedView<RadarMiniMapRmlModel> m_RadarView{
        "radar_minimap",
        [this](Rml::DataModelConstructor& c, RadarMiniMapRmlModel& model) { BindRadarRmlModel(c, model); },
        {{"Data/Interface/RmlUi/radar_minimap.rml"}}};
    UI::RmlBridge::ThemedView<EventScheduleRmlModel> m_EventTimerView{
        "event_schedule_hud",
        [this](Rml::DataModelConstructor& c, EventScheduleRmlModel& model) { BindEventTimerRmlModel(c, model); },
        {{"Data/Interface/RmlUi/event_schedule_hud.rml"}}};
    bool m_PendingClose = false;
    bool m_PendingNavClick = false;
    bool m_PendingNavCancel = false;
    float m_PendingClickMouseX = 0.f;
    float m_PendingClickMouseY = 0.f;
    float m_zoom = 1.0f;
    bool m_radarCollapsed = false;
    bool m_radarPosInit = false;
    float m_radarX = 0.f;
    float m_radarY = 0.f;
    bool m_radarDragActive = false;
    bool m_radarDragMoved = false;
    bool m_radarDragIsPill = false;
    float m_radarDragStartMouseX = 0.f;
    float m_radarDragStartMouseY = 0.f;
    float m_radarDragStartX = 0.f;
    float m_radarDragStartY = 0.f;
    float m_radarZoom = 0.75f;
    bool m_pendingRadarNavClick = false;
    float m_pendingRadarClickX = 0.f;
    float m_pendingRadarClickY = 0.f;
    bool m_eventExpanded = false;
    bool m_eventScheduleLoaded = false;
    int m_eventUtcOffsetMin = 0;
    std::vector<EventScheduleDef> m_eventSchedule;
    long long m_eventLastSecond = -1;
    float m_eventX = 12.f;
    float m_eventY = 32.f;
    bool m_eventDragActive = false;
    bool m_eventDragMoved = false;
    bool m_eventDragIsPill = false;
    float m_eventDragStartMouseX = 0.f;
    float m_eventDragStartMouseY = 0.f;
    float m_eventDragStartX = 0.f;
    float m_eventDragStartY = 0.f;
    bool m_navActive = false;
    int m_navTargetX = 0;
    int m_navTargetY = 0;
    int m_navWorld = -1;
    std::vector<std::pair<int, int>> m_navWaypoints;
    std::size_t m_navWaypointIdx = 0;
    // The screen the border tiles' matrices were built for (SyncScreen()).
    UI::MiniMap::Screen m_SideLinesScreen;
};
} // namespace mu::ui::window
