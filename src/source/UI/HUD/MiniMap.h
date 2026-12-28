#pragma once

#include "UI/Core/WindowObject.h"
#include "UI/Core/WindowManager.h"
#include "UI/HUD/MainFrameWindow.h"
#include "UI/HUD/ChatLogWindow.h"
#include "UI/Inventory/MyInventory.h"
#include "UI/HUD/MiniMapLayout.h"
#include "UI/HUD/MiniMapRmlModel.h"
#include "UI/RmlBridge/RmlThemedView.h"
// [VEYLORA-CUSTOM START: Veylora HUD module headers]
#include "VeyloraModules/EventScheduleHud.h"
#include "VeyloraModules/InvasionTrackerHud.h"
#include "VeyloraModules/RadarMiniMap.h"
// [VEYLORA-CUSTOM END]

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
    void NavigateToTile(int tx, int ty); // [VEYLORA-CUSTOM: Shared RadarMiniMap navigation]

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
    bool m_PendingClose = false;
    bool m_PendingNavClick = false;
    bool m_PendingNavCancel = false;
    float m_PendingClickMouseX = 0.f;
    float m_PendingClickMouseY = 0.f;
    float m_zoom = 1.0f;
    bool m_navActive = false;
    int m_navTargetX = 0;
    int m_navTargetY = 0;
    int m_navWorld = -1;
    std::vector<std::pair<int, int>> m_navWaypoints;
    std::size_t m_navWaypointIdx = 0;
    // The screen the border tiles' matrices were built for (SyncScreen()).
    UI::MiniMap::Screen m_SideLinesScreen;
    // [VEYLORA-CUSTOM START: Veylora HUD module instances]
    VeyloraModules::RadarMiniMap m_RadarMiniMap;
    VeyloraModules::EventScheduleHud m_EventScheduleHud;
    VeyloraModules::InvasionTrackerHud m_InvasionTrackerHud;
    // [VEYLORA-CUSTOM END]
};
} // namespace mu::ui::window
