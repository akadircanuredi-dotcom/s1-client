
#include "stdafx.h"
#include "Core/Input/KeyBindings.h"
#include "Core/Content/ContentStore.h"
#include "Data/DataHandler/DataFileIO.h"
#include "Data/GameData/Common/DataJson.h"
#include "UI/Placement/WindowPlacement.h"
#include "I18N/All.h"

#include "UI/HUD/MiniMap.h"
#include "UI/Core/WindowSystem.h"
#include "UI/Dialogs/CommonMessageBox.h"
#include "UI/Dialogs/CustomMessageBox.h"
#include "Audio/DSPlaySound.h"

#include "Guild/GuildInfoWindow.h"
#include "UI/Inventory/MyInventory.h"
#include "GameLogic/Automation/Movement.h"
#include "GameLogic/Items/CSItemOption.h"
#include "Render/Terrain/ZzzLodTerrain.h"
#include "World/MapInfra/MapManager.h"

#include "Core/Utilities/StringUtils.h"
#include "Render/RmlUi/RmlUiRuntime.h"
#include "UI/HUD/MiniMapLayout.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlNativeTextSize.h"
#include "UI/RmlBridge/RmlTheme.h"
#include "Render/Text/CUIRenderText.h"

#include <RmlUi/Core/ElementDocument.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <limits>
#include <queue>

extern BYTE m_OccupationState;
extern float g_fWindowMouseX;
extern float g_fWindowMouseY;
extern int MouseWheel;
extern EGameScene SceneFlag;

using namespace SEASON3B;
using namespace mu::ui::window;

namespace
{
// The part of the screen the original's mouse handler kept to itself.
constexpr int kMapAreaHeight = 430;
// Marker sizes, physical px (the original never scaled them).
constexpr float kNpcSize = 15.f;
constexpr float kPortalSize = 30.f;
// The side border tiles: 35 x 6 reference units, 20 down each side, turned a quarter.
constexpr float kTileWidth = 35.f;
constexpr float kTileHeight = 6.f;
constexpr int kSideTiles = 20;
// .edge-side's element size in mini_map.rcss (the tile's texel rectangle).
constexpr float kSideElementWidth = 41.7f;
constexpr float kSideElementHeight = 8.f;

// Corner round radar mini-map geometry (physical px, matches radar_minimap.rcss).
constexpr float kRadarSize = 144.f;
constexpr float kRadarCollapsedSize = 28.f;
constexpr float kRadarMargin = 12.f;
constexpr float kRadarInitialTop = 32.f;
constexpr float kRadarNpcSize = 8.f;
constexpr float kRadarPortalSize = 12.f;
constexpr float kRadarPinSize = 9.f;
constexpr float kRadarDotSize = 4.f;
constexpr float kRadarDragThreshold = 5.f;

// Top-left collapsible draggable Event Schedule HUD geometry (physical px, matches event_schedule_hud.rcss).
constexpr float kEventPillWidth = 118.f;
constexpr float kEventPillHeight = 22.f;
constexpr float kEventPanelWidth = 196.f;
constexpr float kEventPanelHeight = 176.f;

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

template <typename Model, typename T>
void Sync(RmlModelBinder<Model>& binder, T Model::* field, const char* name, T value)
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

// The original drew the map under the screen overlay's W/640 x H/480 stretch.
UI::Scaling::Transform OverlayTransform()
{
    return UI::Scaling::ScreenOverlayTransform(static_cast<int>(WindowWidth), static_cast<int>(WindowHeight));
}

UI::MiniMap::Screen CurrentScreen()
{
    const UI::Scaling::Transform transform = OverlayTransform();
    return {static_cast<float>(WindowWidth),
            static_cast<float>(WindowHeight),
            transform.scaleX,
            transform.scaleY,
            transform.offsetX,
            transform.offsetY};
}

// The marker the original drew: Kind 1 an NPC (hidden in Crywolf while it is occupied, but the
// one at 228/48), Kind 2 a gate.
bool MarkerDrawn(const MINI_MAP& data)
{
    if (data.Kind == 2)
        return true;
    return !(gMapManager.WorldActive == WD_34CRYWOLF_1ST && m_OccupationState > 0) ||
           (data.Location[0] == 228 && data.Location[1] == 48 && gMapManager.WorldActive == WD_34CRYWOLF_1ST);
}

constexpr int kGridSize = 256;
constexpr int kGridTiles = kGridSize * kGridSize;
constexpr WORD kBlockedTerrainMask = TW_NOMOVE | TW_NOGROUND | TW_WATER;

bool IsNavTileWalkable(int x, int y)
{
    if (x < 1 || x > 254 || y < 1 || y > 254)
        return false;
    return (TerrainWall[TERRAIN_INDEX(x, y)] & kBlockedTerrainMask) == 0;
}

bool SnapToNearestWalkableTile(int& tx, int& ty, int maxRadius = 4)
{
    tx = std::clamp(tx, 1, 254);
    ty = std::clamp(ty, 1, 254);
    if (IsNavTileWalkable(tx, ty))
        return true;

    int bestDistSq = std::numeric_limits<int>::max();
    int bestX = tx;
    int bestY = ty;
    bool found = false;
    for (int dy = -maxRadius; dy <= maxRadius; ++dy)
    {
        for (int dx = -maxRadius; dx <= maxRadius; ++dx)
        {
            const int nx = tx + dx;
            const int ny = ty + dy;
            if (!IsNavTileWalkable(nx, ny))
                continue;
            const int distSq = dx * dx + dy * dy;
            if (distSq < bestDistSq)
            {
                bestDistSq = distSq;
                bestX = nx;
                bestY = ny;
                found = true;
            }
        }
    }
    if (found)
    {
        tx = bestX;
        ty = bestY;
    }
    return found;
}

int OctileHeuristic(int x1, int y1, int x2, int y2)
{
    const int dx = std::abs(x2 - x1);
    const int dy = std::abs(y2 - y1);
    const auto [minD, maxD] = std::minmax(dx, dy);
    return 14 * minD + 10 * (maxD - minD);
}

std::vector<std::pair<int, int>> ComputeMapRoute(int sx, int sy, int tx, int ty)
{
    sx = std::clamp(sx, 1, 254);
    sy = std::clamp(sy, 1, 254);
    if (!SnapToNearestWalkableTile(tx, ty))
        return {};

    if (sx == tx && sy == ty)
        return {};

    struct OpenNode
    {
        int f;
        int g;
        int idx;
        bool operator>(const OpenNode& o) const
        {
            return f > o.f;
        }
    };

    constexpr int kInf = std::numeric_limits<int>::max() / 4;
    std::vector<int> gScore(kGridTiles, kInf);
    std::vector<int> parent(kGridTiles, -1);
    std::vector<std::uint8_t> closed(kGridTiles, 0);

    const int startIdx = sy * kGridSize + sx;
    const int goalIdx = ty * kGridSize + tx;

    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;
    gScore[startIdx] = 0;
    open.push({OctileHeuristic(sx, sy, tx, ty), 0, startIdx});

    static constexpr std::array<std::pair<int, int>, 8> kDirs{{
        {-1, -1},
        {0, -1},
        {1, -1},
        {-1, 0},
        {1, 0},
        {-1, 1},
        {0, 1},
        {1, 1},
    }};

    bool found = false;
    while (!open.empty())
    {
        const OpenNode cur = open.top();
        open.pop();

        if (closed[cur.idx])
            continue;
        closed[cur.idx] = 1;

        if (cur.idx == goalIdx)
        {
            found = true;
            break;
        }

        const int cx = cur.idx & 255;
        const int cy = cur.idx >> 8;

        for (const auto& [dx, dy] : kDirs)
        {
            const int nx = cx + dx;
            const int ny = cy + dy;
            if (!IsNavTileWalkable(nx, ny))
                continue;

            // Prevent cutting across wall corners so local 15-tile walking stays clear.
            if (dx != 0 && dy != 0 && (!IsNavTileWalkable(cx + dx, cy) || !IsNavTileWalkable(cx, cy + dy)))
                continue;

            const int nIdx = ny * kGridSize + nx;
            if (closed[nIdx])
                continue;

            const int stepCost = (dx != 0 && dy != 0) ? 14 : 10;
            const int tentativeG = cur.g + stepCost;
            if (tentativeG < gScore[nIdx])
            {
                gScore[nIdx] = tentativeG;
                parent[nIdx] = cur.idx;
                open.push({tentativeG + OctileHeuristic(nx, ny, tx, ty), tentativeG, nIdx});
            }
        }
    }

    if (!found)
        return {};

    std::vector<std::pair<int, int>> route;
    for (int p = goalIdx; p != -1 && p != startIdx; p = parent[p])
    {
        route.emplace_back(p & 255, p >> 8);
    }
    std::reverse(route.begin(), route.end());
    return route;
}
} // namespace

mu::ui::window::CMiniMap::CMiniMap()
{
    m_pNewUIMng = NULL;
    m_bSuccess = false;
    for (auto& data : m_Mini_Map_Data)
        data.Kind = 0;
    for (auto& box : m_Btn_Loc)
        box[0] = box[1] = box[2] = box[3] = 0.f;
}

mu::ui::window::CMiniMap::~CMiniMap()
{
    Release();
}

bool mu::ui::window::CMiniMap::Create(CManager* pNewUIMng)
{
    if (NULL == pNewUIMng)
        return false;

    m_pNewUIMng = pNewUIMng;
    m_pNewUIMng->AddUIObj(mu::ui::window::INTERFACE_MINI_MAP, this);
    m_bSuccess = false;

    BuildRmlUi();
    return true;
}

void mu::ui::window::CMiniMap::ClosingProcess()
{
    SocketClient->ToGameServer()->SendCloseNpcRequest();
}

float mu::ui::window::CMiniMap::GetLayerDepth()
{
    return 8.1f;
}

void mu::ui::window::CMiniMap::OpenningProcess()
{
    m_PendingClose = false;
}

void mu::ui::window::CMiniMap::Release()
{
    if (m_pNewUIMng)
    {
        m_pNewUIMng->RemoveUIObj(this);
        m_pNewUIMng = NULL;
    }

    m_RmlView.Release();
    m_RadarView.Release();
    m_EventTimerView.Release();
}

void mu::ui::window::CMiniMap::SetBtnPos(int Num, float x, float y, float nx, float ny)
{
    m_Btn_Loc[Num][0] = x;
    m_Btn_Loc[Num][1] = y;
    m_Btn_Loc[Num][2] = nx;
    m_Btn_Loc[Num][3] = ny;
}

bool mu::ui::window::CMiniMap::UpdateKeyEvent()
{
    if (g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_MINI_MAP))
    {
        if (IsPress(VK_ESCAPE) == true || Core::Input::IsActionPressed(Core::Input::KeyAction::MiniMap))
        {
            g_pNewUISystem->Hide(mu::ui::window::INTERFACE_MINI_MAP);
            PlayBuffer(SOUND_CLICK01);
            return false;
        }
    }
    return true;
}

bool mu::ui::window::CMiniMap::Render()
{
    // Nothing native left: the map, its markers, the frame and the hint are RmlUi. Kept because
    // CObject requires the override.
    return m_bSuccess;
}

void mu::ui::window::CMiniMap::AdjustZoom(float delta)
{
    const float next = std::clamp(m_zoom + delta, 0.50f, 2.00f);
    m_zoom = std::round(next * 4.f) / 4.f;
}

void mu::ui::window::CMiniMap::ClearNavigator()
{
    m_navActive = false;
    m_navWaypoints.clear();
    m_navWaypointIdx = 0;
}

void mu::ui::window::CMiniMap::HandleNavigatorClick()
{
    if (Hero == nullptr || Hero->Dead > 0)
        return;

    const UI::MiniMap::Screen screen = CurrentScreen();
    const float length = UI::MiniMap::MapLength * m_zoom;
    const float heroY = (static_cast<float>(Hero->PositionX) / 256.f) * length;
    const float heroX = (static_cast<float>(Hero->PositionY) / 256.f) * length;

    int tx = 0;
    int ty = 0;
    if (!UI::MiniMap::ScreenToMapTile(screen, heroX, heroY, length, UI::MiniMap::MapRotation, m_PendingClickMouseX,
                                      m_PendingClickMouseY, tx, ty))
    {
        return;
    }

    std::vector<std::pair<int, int>> route = ComputeMapRoute(Hero->PositionX, Hero->PositionY, tx, ty);
    if (route.empty())
    {
        ClearNavigator();
        PlayBuffer(SOUND_CLICK01);
        return;
    }

    // Override any in-progress walk with the newly clicked destination.
    Hero->Path.PathNum = 0;
    Hero->Path.CurrentPath = 0;
    Hero->Movement = false;

    m_navWaypoints = std::move(route);
    m_navWaypointIdx = 0;
    m_navTargetX = m_navWaypoints.back().first;
    m_navTargetY = m_navWaypoints.back().second;
    m_navWorld = gMapManager.WorldActive;
    m_navActive = true;

    UpdateNavigator();
    PlayBuffer(SOUND_CLICK01);
}

void mu::ui::window::CMiniMap::UpdateNavigator()
{
    if (!m_navActive)
        return;

    if (Hero == nullptr || Hero->Dead > 0 || gMapManager.WorldActive != m_navWorld)
    {
        ClearNavigator();
        return;
    }

    while (m_navWaypointIdx < m_navWaypoints.size())
    {
        const auto [wx, wy] = m_navWaypoints[m_navWaypointIdx];
        const int threshold = (m_navWaypointIdx + 1 < m_navWaypoints.size()) ? 2 : 1;
        if (std::max(std::abs(Hero->PositionX - wx), std::abs(Hero->PositionY - wy)) <= threshold)
        {
            ++m_navWaypointIdx;
        }
        else
        {
            break;
        }
    }

    if (m_navWaypointIdx >= m_navWaypoints.size())
    {
        ClearNavigator();
        return;
    }

    if (GameLogic::Automation::IsWalkInProgress())
        return;

    constexpr std::array<std::size_t, 4> kLookAheadOffsets{8, 4, 1, 0};
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        for (const std::size_t offset : kLookAheadOffsets)
        {
            const std::size_t probeIdx = std::min(m_navWaypointIdx + offset, m_navWaypoints.size() - 1);
            const auto [wx, wy] = m_navWaypoints[probeIdx];
            const auto result = GameLogic::Automation::WalkTo(wx, wy);
            if (result == GameLogic::Automation::MoveResult::Walking)
                return;
            if (result == GameLogic::Automation::MoveResult::Arrived)
            {
                m_navWaypointIdx = probeIdx + 1;
                if (m_navWaypointIdx >= m_navWaypoints.size())
                {
                    ClearNavigator();
                }
                return;
            }
        }

        // Recompute once around dynamic obstacles (e.g. players/NPCs with TW_CHARACTER).
        if (attempt == 0)
        {
            auto replanned = ComputeMapRoute(Hero->PositionX, Hero->PositionY, m_navTargetX, m_navTargetY);
            if (!replanned.empty())
            {
                m_navWaypoints = std::move(replanned);
                m_navWaypointIdx = 0;
                continue;
            }
        }
        break;
    }

    ClearNavigator();
}

bool mu::ui::window::CMiniMap::Update()
{
    if (IsVisible() && m_bSuccess)
    {
        if (MouseWheel > 0)
        {
            AdjustZoom(0.25f);
            MouseWheel = 0;
        }
        else if (MouseWheel < 0)
        {
            AdjustZoom(-0.25f);
            MouseWheel = 0;
        }
    }

    if (m_PendingNavCancel)
    {
        m_PendingNavCancel = false;
        ClearNavigator();
        if (Hero != nullptr)
        {
            Hero->Path.PathNum = 0;
            Hero->Path.CurrentPath = 0;
            Hero->Movement = false;
        }
    }

    if (m_PendingNavClick)
    {
        m_PendingNavClick = false;
        HandleNavigatorClick();
    }

    if (m_pendingRadarNavClick)
    {
        m_pendingRadarNavClick = false;
        HandleRadarClick();
    }

    if (m_radarDragActive)
    {
        const bool leftMouseHeld = mu::ui::window::IsRepeat(VK_LBUTTON) || mu::ui::window::IsPress(VK_LBUTTON);
        if (leftMouseHeld)
        {
            const float dx = g_fWindowMouseX - m_radarDragStartMouseX;
            const float dy = g_fWindowMouseY - m_radarDragStartMouseY;
            if (std::fabs(dx) > kRadarDragThreshold || std::fabs(dy) > kRadarDragThreshold)
            {
                m_radarDragMoved = true;
            }
            if (m_radarDragMoved)
            {
                const float boxW = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
                const float boxH = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
                const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - boxW);
                const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - boxH);
                m_radarX = std::clamp(m_radarDragStartX + dx, 0.f, maxX);
                m_radarY = std::clamp(m_radarDragStartY + dy, 0.f, maxY);
            }
        }
        else
        {
            const bool wasMoved = m_radarDragMoved;
            const bool wasPill = m_radarDragIsPill;
            m_radarDragActive = false;
            m_radarDragMoved = false;
            m_radarDragIsPill = false;
            if (!wasMoved)
            {
                if (wasPill)
                {
                    m_radarCollapsed = false;
                    const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - kRadarSize);
                    const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - kRadarSize);
                    m_radarX = std::clamp(m_radarX, 0.f, maxX);
                    m_radarY = std::clamp(m_radarY, 0.f, maxY);
                    PlayBuffer(SOUND_CLICK01);
                }
                else
                {
                    m_pendingRadarClickX = g_fWindowMouseX - m_radarX;
                    m_pendingRadarClickY = g_fWindowMouseY - m_radarY;
                    HandleRadarClick();
                }
            }
        }
    }
    else if (m_navActive && !IsVisible() && !m_pendingRadarNavClick && mu::ui::window::IsPress(VK_LBUTTON))
    {
        const float boxW = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
        const float boxH = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
        const bool insideRadar = g_fWindowMouseX >= m_radarX && g_fWindowMouseX <= (m_radarX + boxW) &&
                                 g_fWindowMouseY >= m_radarY && g_fWindowMouseY <= (m_radarY + boxH);
        if (!insideRadar)
        {
            ClearNavigator();
        }
    }

    if (m_eventDragActive)
    {
        const bool leftMouseHeld = mu::ui::window::IsRepeat(VK_LBUTTON) || mu::ui::window::IsPress(VK_LBUTTON);
        if (leftMouseHeld)
        {
            const float dx = g_fWindowMouseX - m_eventDragStartMouseX;
            const float dy = g_fWindowMouseY - m_eventDragStartMouseY;
            if (std::fabs(dx) > kRadarDragThreshold || std::fabs(dy) > kRadarDragThreshold)
            {
                m_eventDragMoved = true;
            }
            if (m_eventDragMoved)
            {
                const float boxW = m_eventExpanded ? kEventPanelWidth : kEventPillWidth;
                const float boxH = m_eventExpanded ? kEventPanelHeight : kEventPillHeight;
                const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - boxW);
                const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - boxH);
                m_eventX = std::clamp(m_eventDragStartX + dx, 0.f, maxX);
                m_eventY = std::clamp(m_eventDragStartY + dy, 0.f, maxY);
            }
        }
        else
        {
            const bool wasMoved = m_eventDragMoved;
            const bool wasPill = m_eventDragIsPill;
            m_eventDragActive = false;
            m_eventDragMoved = false;
            m_eventDragIsPill = false;
            if (!wasMoved && wasPill)
            {
                m_eventExpanded = true;
                const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - kEventPanelWidth);
                const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - kEventPanelHeight);
                m_eventX = std::clamp(m_eventX, 0.f, maxX);
                m_eventY = std::clamp(m_eventY, 0.f, maxY);
                m_eventLastSecond = -1;
                PlayBuffer(SOUND_CLICK01);
            }
        }
    }

    UpdateNavigator();
    SyncRmlModel();
    SyncRadarModel();
    SyncEventTimerModel();

    if (m_PendingClose)
    {
        m_PendingClose = false;
        if (IsVisible())
            g_pNewUISystem->Hide(mu::ui::window::INTERFACE_MINI_MAP);
    }
    return true;
}

void mu::ui::window::CMiniMap::LoadImages(const wchar_t* Filename)
{
    wchar_t Fname[300];
    int i = 0;
    mu_swprintf(Fname, L"Data\\%ls\\mini_map.ozt", Filename);
    if (Content::Probe(Fname) != Content::Found::File)
    {
        m_bSuccess = false;
        m_WorldName.clear();
        return;
    }
    else
    {
        m_bSuccess = true;
        // The texture itself is loaded by the document (mini_map.rml's .map).
        m_WorldName = Filename;
    }

    mu_swprintf(Fname, L"Data\\Local\\%ls\\Minimap\\Minimap_%ls_%ls.bmd", g_strSelectedML.c_str(), Filename,
                g_strSelectedML.c_str());

    for (i = 0; i < MAX_MINI_MAP_DATA; i++)
    {
        m_Mini_Map_Data[i].Kind = 0;
    }

    const Content::Stream fp = Content::OpenIO(Fname);

    if (fp != nullptr)
    {
        int Size = sizeof(MINI_MAP_FILE);
        BYTE* Buffer = new BYTE[Size * MAX_MINI_MAP_DATA + 45];
        DWORD dwCheckSum;
        const bool complete = DataFileIO::ReadExact(fp.get(), Buffer, (Size * MAX_MINI_MAP_DATA) + 45) &&
                              DataFileIO::ReadExact(fp.get(), &dwCheckSum, sizeof(DWORD));

        if (!complete || dwCheckSum != GenerateCheckSum2(Buffer, (Size * MAX_MINI_MAP_DATA) + 45, 0x2BC1))
        {
            DataFileIO::ReportUnusableFile(Fname, L"File corrupted.");
        }
        else
        {
            BYTE* pSeek = Buffer;

            for (i = 0; i < MAX_MINI_MAP_DATA; i++)
            {
                BuxConvert(pSeek, Size);

                MINI_MAP_FILE current{};
                auto target = &(m_Mini_Map_Data[i]);
                memcpy(&current, pSeek, Size);
                memcpy(target, pSeek, Size);

                CMultiLanguage::ConvertFromUtf8(target->Name, current.Name);
                pSeek += Size;
            }
        }

        delete[] Buffer;
    }
}

void mu::ui::window::CMiniMap::UnloadImages()
{
    m_WorldName.clear();
}

bool mu::ui::window::CMiniMap::UpdateMouseEvent()
{
    // The close button's click is RmlUi's (minimap_close); like the original, the pointer over the
    // top 430 rows goes to nothing behind the map.
    const UI::Scaling::Transform overlay = OverlayTransform();
    const float pointerY = UI::Scaling::LogicalY(overlay, g_fWindowMouseY);
    return !(pointerY >= 0.f && pointerY < static_cast<float>(kMapAreaHeight));
}

void mu::ui::window::CMiniMap::BindRmlModel(Rml::DataModelConstructor& c, MiniMapRmlModel& model)
{
    c.Bind("text_px", &model.textPx);
    c.Bind("close_hint", &model.closeHint);

    auto clip = c.RegisterStruct<MiniMapClipEntry>();
    clip.RegisterMember("left", &MiniMapClipEntry::left);
    clip.RegisterMember("top", &MiniMapClipEntry::top);
    clip.RegisterMember("width", &MiniMapClipEntry::width);
    clip.RegisterMember("height", &MiniMapClipEntry::height);
    clip.RegisterMember("world_left", &MiniMapClipEntry::worldLeft);
    clip.RegisterMember("world_top", &MiniMapClipEntry::worldTop);
    c.RegisterArray<std::vector<MiniMapClipEntry>>();
    c.Bind("clips", &model.clips);

    c.Bind("map_source", &model.mapSource);
    c.Bind("map_transform", &model.mapTransform);

    auto marker = c.RegisterStruct<MiniMapMarkerEntry>();
    marker.RegisterMember("portal", &MiniMapMarkerEntry::portal);
    marker.RegisterMember("size", &MiniMapMarkerEntry::size);
    marker.RegisterMember("transform", &MiniMapMarkerEntry::transform);
    c.RegisterArray<std::vector<MiniMapMarkerEntry>>();
    c.Bind("markers", &model.markers);

    c.RegisterArray<std::vector<Rml::String>>();
    c.Bind("side_lines", &model.sideLines);
    c.RegisterArray<std::vector<float>>();

    c.Bind("hint_visible", &model.hintVisible);
    c.Bind("hint_text", &model.hintText);
    c.Bind("hint_left", &model.hintLeft);
    c.Bind("hint_top", &model.hintTop);
    c.Bind("hint_width", &model.hintWidth);
    c.Bind("hint_height", &model.hintHeight);

    c.Bind("zoom_text", &model.zoomText);
    c.Bind("nav_visible", &model.navVisible);
    c.Bind("nav_pin_size", &model.navPinSize);
    c.Bind("nav_transform", &model.navTransform);
    c.Bind("nav_text", &model.navText);
    c.Bind("route_dots", &model.routeDots);

    c.BindEventCallback("minimap_close",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) { m_PendingClose = true; });
    c.BindEventCallback("minimap_zoom_in",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        {
                            AdjustZoom(0.25f);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("minimap_zoom_out",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        {
                            AdjustZoom(-0.25f);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("minimap_nav_click",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        {
                            m_PendingClickMouseX = g_fWindowMouseX;
                            m_PendingClickMouseY = g_fWindowMouseY;
                            m_PendingNavClick = true;
                        });
    c.BindEventCallback("minimap_nav_cancel",
                        [this](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                        {
                            m_PendingNavCancel = true;
                            PlayBuffer(SOUND_CLICK01);
                        });
}

void mu::ui::window::CMiniMap::BuildRmlUi()
{
    m_RmlView.Ensure();
}

void mu::ui::window::CMiniMap::SyncRmlModel()
{
    BuildRmlUi();
    if (!m_RmlView.Document())
        return;

    const bool visible = IsVisible() && m_bSuccess && Hero != nullptr;
    // Over the location bar, the logs and the buff strip, under the bottom HUD: the stacking table
    // (UI/RmlBridge/RmlStackingOrder.cpp) orders it as the original's layer depths did.
    UI::RmlBridge::SyncDocumentVisibilityInFront(m_RmlView.Document(), visible);

    if (!visible)
        return;

    SyncScreen();
    SyncClips();
    SyncMap();
    SyncHint();
}

void mu::ui::window::CMiniMap::SyncScreen()
{
    UI::RmlBridge::SyncNativeTextSize(m_RmlView.Binder());
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::closeHint, "close_hint",
         StringUtils::WideToNarrow(I18N::Game::Close388));

    // The border tiles depend on the screen alone: rebuilt when it changes, or when a theme reload
    // left the model empty.
    const UI::MiniMap::Screen screen = CurrentScreen();
    if (screen == m_SideLinesScreen && !m_RmlView.GetModel().sideLines.empty())
        return;
    m_SideLinesScreen = screen;
    std::vector<Rml::String> sideLines;
    sideLines.reserve(kSideTiles * 2);
    for (int i = 0; i < kSideTiles; ++i)
    {
        const float y = static_cast<float>(i) * (kTileWidth - 3.f);
        sideLines.push_back(MatrixText(UI::MiniMap::ElementToQuad(
            UI::MiniMap::RotatedQuad(screen, kTileHeight / 2.f, y, kTileWidth, kTileHeight, -90.f), kSideElementWidth,
            kSideElementHeight)));
        sideLines.push_back(MatrixText(UI::MiniMap::ElementToQuad(
            UI::MiniMap::RotatedQuad(screen, REFERENCE_WIDTH - kTileHeight / 2.f, y, kTileWidth, kTileHeight, 90.f),
            kSideElementWidth, kSideElementHeight)));
    }
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::sideLines, "side_lines", std::move(sideLines));
}

void mu::ui::window::CMiniMap::SyncClips()
{
    // The original drew the bottom HUD strip over the map, so the map paints only outside it:
    // above the strip, and beside it down to the screen's bottom edge.
    const float width = static_cast<float>(WindowWidth);
    const float height = static_cast<float>(WindowHeight);
    UI::Placement::PlacementParticipant::Box strip;
    const bool hasStrip = UI::Placement::SlotBox("main_hud", strip);
    const float bandTop = hasStrip ? std::clamp(strip.top, 0.f, height) : height;
    const float bandBottom = hasStrip ? std::clamp(strip.top + strip.height, bandTop, height) : height;
    const float bandLeft = std::clamp(strip.left, 0.f, width);
    const float bandRight = std::clamp(strip.left + strip.width, bandLeft, width);

    std::vector<MiniMapClipEntry> clips;
    clips.push_back({0.f, 0.f, width, bandTop, 0.f, 0.f});
    if (bandLeft > 0.f && bandBottom > bandTop)
        clips.push_back({0.f, bandTop, bandLeft, bandBottom - bandTop, 0.f, -bandTop});
    if (bandRight < width && bandBottom > bandTop)
        clips.push_back({bandRight, bandTop, width - bandRight, bandBottom - bandTop, -bandRight, -bandTop});
    if (bandBottom < height)
        clips.push_back({0.f, bandBottom, width, height - bandBottom, 0.f, -bandBottom});

    MiniMapRmlModel& model = m_RmlView.GetModel();
    const bool same =
        model.clips.size() == clips.size() &&
        std::equal(clips.begin(), clips.end(), model.clips.begin(),
                   [](const MiniMapClipEntry& a, const MiniMapClipEntry& b)
                   { return a.left == b.left && a.top == b.top && a.width == b.width && a.height == b.height; });
    if (same)
        return;
    model.clips = std::move(clips);
    m_RmlView.MarkDirty("clips");
}

void mu::ui::window::CMiniMap::SyncMap()
{
    const UI::MiniMap::Screen screen = CurrentScreen();
    const float baseLength = UI::MiniMap::MapLength;
    const float length = baseLength * m_zoom;
    const float heroY = (static_cast<float>(Hero->PositionX) / 256.f) * length;
    const float heroX = (static_cast<float>(Hero->PositionY) / 256.f) * length;

    char zoomBuf[16];
    std::snprintf(zoomBuf, sizeof(zoomBuf), "%d%%", static_cast<int>(std::lround(m_zoom * 100.f)));
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::zoomText, "zoom_text", Rml::String(zoomBuf));

    // Relative to the document: themes/<theme>/mini_map.rml -> Data/<World>/mini_map.tga.
    Rml::String source;
    if (!m_WorldName.empty())
        source = "../../../../" + StringUtils::WideToNarrow(m_WorldName.c_str()) + "/mini_map.tga";
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::mapSource, "map_source", std::move(source));

    Sync(m_RmlView.Binder(), &MiniMapRmlModel::mapTransform, "map_transform",
         MatrixText(UI::MiniMap::ElementToQuad(
             UI::MiniMap::MapQuad(screen, heroX, heroY, length, UI::MiniMap::MapRotation), baseLength, baseLength)));

    const bool showNav = m_navActive && gMapManager.WorldActive == m_navWorld;
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::navVisible, "nav_visible", showNav);
    std::vector<Rml::String> routeDots;
    if (showNav)
    {
        const float navY = (static_cast<float>(m_navTargetX) / 256.f) * length;
        const float navX = (static_cast<float>(m_navTargetY) / 256.f) * length;
        constexpr float kPinSize = 14.f;
        Sync(m_RmlView.Binder(), &MiniMapRmlModel::navPinSize, "nav_pin_size", kPinSize);
        Sync(m_RmlView.Binder(), &MiniMapRmlModel::navTransform, "nav_transform",
             MatrixText(UI::MiniMap::ElementToQuad(
                 UI::MiniMap::NavPinQuad(screen, heroX, heroY, navX, navY, kPinSize, length, UI::MiniMap::MapRotation),
                 kPinSize, kPinSize)));

        char navBuf[48];
        std::snprintf(navBuf, sizeof(navBuf), "Nav: %d, %d", m_navTargetX, m_navTargetY);
        Sync(m_RmlView.Binder(), &MiniMapRmlModel::navText, "nav_text", Rml::String(navBuf));

        if (m_navWaypointIdx < m_navWaypoints.size())
        {
            constexpr float kDotSize = 5.f;
            const std::size_t remaining = m_navWaypoints.size() - m_navWaypointIdx;
            const std::size_t stride = std::max<std::size_t>(4, remaining / 100);
            routeDots.reserve((remaining / stride) + 1);
            for (std::size_t i = m_navWaypointIdx; i < m_navWaypoints.size(); i += stride)
            {
                const auto [wx, wy] = m_navWaypoints[i];
                if (std::max(std::abs(wx - Hero->PositionX), std::abs(wy - Hero->PositionY)) <= 2)
                    continue;
                if (std::max(std::abs(wx - m_navTargetX), std::abs(wy - m_navTargetY)) <= 2)
                    continue;
                const float dotY = (static_cast<float>(wx) / 256.f) * length;
                const float dotX = (static_cast<float>(wy) / 256.f) * length;
                routeDots.push_back(MatrixText(
                    UI::MiniMap::ElementToQuad(UI::MiniMap::NavPinQuad(screen, heroX, heroY, dotX, dotY, kDotSize,
                                                                       length, UI::MiniMap::MapRotation),
                                               kDotSize, kDotSize)));
            }
        }
    }
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::routeDots, "route_dots", std::move(routeDots));

    std::vector<MiniMapMarkerEntry> markers;
    for (int i = 0; i < MAX_MINI_MAP_DATA; i++)
    {
        const MINI_MAP& data = m_Mini_Map_Data[i];
        if (data.Kind <= 0)
            break;
        if (data.Kind != 1 && data.Kind != 2)
            continue;

        const bool portal = data.Kind == 2;
        const float size = portal ? kPortalSize : kNpcSize;
        const float pointY = (static_cast<float>(data.Location[0]) / 256.f) * length;
        const float pointX = (static_cast<float>(data.Location[1]) / 256.f) * length;
        const UI::MiniMap::Marker marker =
            UI::MiniMap::MarkerQuad(screen, heroX, heroY, pointX, pointY, size, static_cast<float>(data.Rotation),
                                    length, UI::MiniMap::MapRotation, portal);
        if (!MarkerDrawn(data))
            continue;
        // The original stored the name hint's box of every marker it drew.
        SetBtnPos(i, marker.hitBox[0], marker.hitBox[1], marker.hitBox[2], marker.hitBox[3]);
        markers.push_back({portal, size, MatrixText(UI::MiniMap::ElementToQuad(marker.quad, size, size))});
    }

    MiniMapRmlModel& model = m_RmlView.GetModel();
    const bool same = model.markers.size() == markers.size() &&
                      std::equal(markers.begin(), markers.end(), model.markers.begin(),
                                 [](const MiniMapMarkerEntry& a, const MiniMapMarkerEntry& b)
                                 { return a.portal == b.portal && a.size == b.size && a.transform == b.transform; });
    if (!same)
    {
        model.markers = std::move(markers);
        m_RmlView.MarkDirty("markers");
    }
}

void mu::ui::window::CMiniMap::SyncHint()
{
    // Check_Btn(): the first marker whose stored box holds the pointer shows its name above that
    // box, white on RGBA(0, 0, 0, 180), in a box 6 units wider than the text, starting where the
    // text would be centred on the box (so the text sits 3 units right of centre).
    bool found = false;
    std::wstring name;
    float left = 0.f, top = 0.f, width = 0.f, height = 0.f;
    const UI::Scaling::Transform transform = OverlayTransform();
    // The names are measured in that stretch too.
    const UI::Scaling::ScopedScreenStretch screen(static_cast<int>(WindowWidth), static_cast<int>(WindowHeight));
    const float pointerX = UI::Scaling::LogicalX(transform, g_fWindowMouseX);
    const float pointerY = UI::Scaling::LogicalY(transform, g_fWindowMouseY);
    for (int i = 0; i < MAX_MINI_MAP_DATA && !found; i++)
    {
        if (m_Mini_Map_Data[i].Kind <= 0)
            break;
        const float* box = m_Btn_Loc[i];
        if (pointerX > box[0] && pointerX < (box[0] + box[2]) && pointerY > box[1] && pointerY < (box[1] + box[3]))
        {
            found = true;
            name = m_Mini_Map_Data[i].Name;
            g_pRenderText->SetFont(g_hFont);
            const SIZE size = g_pRenderText->MeasureText(name.c_str(), static_cast<int>(name.size()));
            // The original's int / float mix: the text half-width in whole units.
            const int x = static_cast<int>(box[0] + ((box[2] / 2) - static_cast<float>(size.cx / 2)));
            const int y = static_cast<int>(box[1] - static_cast<float>(size.cy + 2));
            left = UI::Scaling::PositionX(transform, static_cast<float>(x));
            top = UI::Scaling::PositionY(transform, static_cast<float>(y));
            width = UI::Scaling::SizeX(transform, static_cast<float>(size.cx + 6));
            height = UI::Scaling::SizeY(transform, static_cast<float>(size.cy));
        }
    }

    Sync(m_RmlView.Binder(), &MiniMapRmlModel::hintVisible, "hint_visible", found);
    if (!found)
        return;
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::hintText, "hint_text", StringUtils::WideToNarrow(name.c_str()));
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::hintLeft, "hint_left", left);
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::hintTop, "hint_top", top);
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::hintWidth, "hint_width", width);
    Sync(m_RmlView.Binder(), &MiniMapRmlModel::hintHeight, "hint_height", height);
}

void mu::ui::window::CMiniMap::AdjustRadarZoom(float delta)
{
    const float next = std::clamp(m_radarZoom + delta, 0.25f, 2.00f);
    m_radarZoom = std::round(next * 4.f) / 4.f;
}

void mu::ui::window::CMiniMap::HandleRadarClick()
{
    if (Hero == nullptr || Hero->Dead > 0)
        return;

    const float half = kRadarSize * 0.5f;
    const float dx = m_pendingRadarClickX - half;
    const float dy = m_pendingRadarClickY - half;
    if ((dx * dx + dy * dy) > (half * half))
        return;

    const UI::MiniMap::Screen radarScreen{kRadarSize, kRadarSize, 1.f, 1.f, 0.f, 0.f};
    const float length = UI::MiniMap::MapLength * m_radarZoom;
    const float heroY = (static_cast<float>(Hero->PositionX) / 256.f) * length;
    const float heroX = (static_cast<float>(Hero->PositionY) / 256.f) * length;

    int tx = 0;
    int ty = 0;
    if (!UI::MiniMap::ScreenToMapTile(radarScreen, heroX, heroY, length, UI::MiniMap::MapRotation, m_pendingRadarClickX,
                                      m_pendingRadarClickY, tx, ty))
    {
        return;
    }

    std::vector<std::pair<int, int>> route = ComputeMapRoute(Hero->PositionX, Hero->PositionY, tx, ty);
    if (route.empty())
    {
        ClearNavigator();
        PlayBuffer(SOUND_CLICK01);
        return;
    }

    Hero->Path.PathNum = 0;
    Hero->Path.CurrentPath = 0;
    Hero->Movement = false;

    m_navWaypoints = std::move(route);
    m_navWaypointIdx = 0;
    m_navTargetX = m_navWaypoints.back().first;
    m_navTargetY = m_navWaypoints.back().second;
    m_navWorld = gMapManager.WorldActive;
    m_navActive = true;

    UpdateNavigator();
    PlayBuffer(SOUND_CLICK01);
}

void mu::ui::window::CMiniMap::BindRadarRmlModel(Rml::DataModelConstructor& c, RadarMiniMapRmlModel& model)
{
    c.Bind("collapsed", &model.collapsed);
    c.Bind("left", &model.left);
    c.Bind("top", &model.top);
    c.Bind("map_source", &model.mapSource);
    c.Bind("map_transform", &model.mapTransform);

    auto marker = c.RegisterStruct<MiniMapMarkerEntry>();
    marker.RegisterMember("portal", &MiniMapMarkerEntry::portal);
    marker.RegisterMember("size", &MiniMapMarkerEntry::size);
    marker.RegisterMember("transform", &MiniMapMarkerEntry::transform);
    c.RegisterArray<std::vector<MiniMapMarkerEntry>>();
    c.Bind("markers", &model.markers);

    c.RegisterArray<std::vector<Rml::String>>();
    c.Bind("route_dots", &model.routeDots);
    c.Bind("nav_visible", &model.navVisible);
    c.Bind("nav_pin_size", &model.navPinSize);
    c.Bind("nav_transform", &model.navTransform);

    c.BindEventCallback("radar_toggle",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            m_radarDragActive = false;
                            m_radarDragMoved = false;
                            m_radarDragIsPill = false;
                            m_radarCollapsed = !m_radarCollapsed;
                            const float boxW = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
                            const float boxH = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
                            const float maxX = std::max(0.f, static_cast<float>(WindowWidth) - boxW);
                            const float maxY = std::max(0.f, static_cast<float>(WindowHeight) - boxH);
                            m_radarX = std::clamp(m_radarX, 0.f, maxX);
                            m_radarY = std::clamp(m_radarY, 0.f, maxY);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("radar_drag_start",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            m_radarDragActive = true;
                            m_radarDragMoved = false;
                            m_radarDragIsPill = false;
                            m_radarDragStartMouseX = g_fWindowMouseX;
                            m_radarDragStartMouseY = g_fWindowMouseY;
                            m_radarDragStartX = m_radarX;
                            m_radarDragStartY = m_radarY;
                        });
    c.BindEventCallback("radar_pill_mousedown",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            m_radarDragActive = true;
                            m_radarDragMoved = false;
                            m_radarDragIsPill = true;
                            m_radarDragStartMouseX = g_fWindowMouseX;
                            m_radarDragStartMouseY = g_fWindowMouseY;
                            m_radarDragStartX = m_radarX;
                            m_radarDragStartY = m_radarY;
                        });
    c.BindEventCallback("radar_zoom_in",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            AdjustRadarZoom(0.25f);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("radar_zoom_out",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            AdjustRadarZoom(-0.25f);
                            PlayBuffer(SOUND_CLICK01);
                        });
    c.BindEventCallback("radar_nav_cancel",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            m_PendingNavCancel = true;
                            PlayBuffer(SOUND_CLICK01);
                        });
}

void mu::ui::window::CMiniMap::SyncRadarModel()
{
    m_RadarView.Ensure();
    if (!m_RadarView.Document())
        return;

    const bool radarVisible = (SceneFlag == MAIN_SCENE) && !IsVisible() && m_bSuccess && Hero != nullptr;
    UI::RmlBridge::SyncDocumentVisibilityInFront(m_RadarView.Document(), radarVisible);
    if (!radarVisible)
    {
        m_radarDragActive = false;
        m_radarDragMoved = false;
        return;
    }

    if (!m_radarPosInit && WindowWidth > 0 && WindowHeight > 0)
    {
        m_radarPosInit = true;
        m_radarX = std::max(0.f, static_cast<float>(WindowWidth) - kRadarSize - kRadarMargin);
        m_radarY = kRadarInitialTop;
    }

    const float boxW = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
    const float boxH = m_radarCollapsed ? kRadarCollapsedSize : kRadarSize;
    m_radarX = std::clamp(m_radarX, 0.f, std::max(0.f, static_cast<float>(WindowWidth) - boxW));
    m_radarY = std::clamp(m_radarY, 0.f, std::max(0.f, static_cast<float>(WindowHeight) - boxH));

    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::collapsed, "collapsed", m_radarCollapsed);
    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::left, "left", m_radarX);
    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::top, "top", m_radarY);

    if (m_radarCollapsed)
        return;

    SyncRadarMap();
}

void mu::ui::window::CMiniMap::SyncRadarMap()
{
    const UI::MiniMap::Screen radarScreen{kRadarSize, kRadarSize, 1.f, 1.f, 0.f, 0.f};
    const float baseLength = UI::MiniMap::MapLength;
    const float length = baseLength * m_radarZoom;
    const float heroY = (static_cast<float>(Hero->PositionX) / 256.f) * length;
    const float heroX = (static_cast<float>(Hero->PositionY) / 256.f) * length;

    Rml::String source;
    if (!m_WorldName.empty())
        source = "../../../../" + StringUtils::WideToNarrow(m_WorldName.c_str()) + "/mini_map.tga";
    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::mapSource, "map_source", std::move(source));

    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::mapTransform, "map_transform",
         MatrixText(UI::MiniMap::ElementToQuad(
             UI::MiniMap::MapQuad(radarScreen, heroX, heroY, length, UI::MiniMap::MapRotation), baseLength,
             baseLength)));

    const bool showNav = m_navActive && gMapManager.WorldActive == m_navWorld;
    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::navVisible, "nav_visible", showNav);
    std::vector<Rml::String> routeDots;
    if (showNav)
    {
        const float navY = (static_cast<float>(m_navTargetX) / 256.f) * length;
        const float navX = (static_cast<float>(m_navTargetY) / 256.f) * length;
        Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::navPinSize, "nav_pin_size", kRadarPinSize);
        const UI::MiniMap::Quad navQuad = UI::MiniMap::NavPinQuad(radarScreen, heroX, heroY, navX, navY, kRadarPinSize,
                                                                  length, UI::MiniMap::MapRotation);
        Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::navTransform, "nav_transform",
             MatrixText(UI::MiniMap::ElementToQuad(navQuad, kRadarPinSize, kRadarPinSize)));

        if (m_navWaypointIdx < m_navWaypoints.size())
        {
            const std::size_t remaining = m_navWaypoints.size() - m_navWaypointIdx;
            const std::size_t stride = std::max<std::size_t>(4, remaining / 60);
            routeDots.reserve((remaining / stride) + 1);
            for (std::size_t i = m_navWaypointIdx; i < m_navWaypoints.size(); i += stride)
            {
                const auto [wx, wy] = m_navWaypoints[i];
                if (std::max(std::abs(wx - Hero->PositionX), std::abs(wy - Hero->PositionY)) <= 2)
                    continue;
                if (std::max(std::abs(wx - m_navTargetX), std::abs(wy - m_navTargetY)) <= 2)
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
    Sync(m_RadarView.Binder(), &RadarMiniMapRmlModel::routeDots, "route_dots", std::move(routeDots));

    const float maxRadiusSq = (kRadarSize * 0.5f + 12.f) * (kRadarSize * 0.5f + 12.f);
    std::vector<MiniMapMarkerEntry> markers;
    for (int i = 0; i < MAX_MINI_MAP_DATA; i++)
    {
        const MINI_MAP& data = m_Mini_Map_Data[i];
        if (data.Kind <= 0)
            break;
        if (data.Kind != 1 && data.Kind != 2)
            continue;
        if (!MarkerDrawn(data))
            continue;

        const bool portal = data.Kind == 2;
        const float size = portal ? kRadarPortalSize : kRadarNpcSize;
        const float pointY = (static_cast<float>(data.Location[0]) / 256.f) * length;
        const float pointX = (static_cast<float>(data.Location[1]) / 256.f) * length;
        const UI::MiniMap::Quad quad =
            UI::MiniMap::NavPinQuad(radarScreen, heroX, heroY, pointX, pointY, size, length, UI::MiniMap::MapRotation);
        const float cx = (quad.topLeft.x + quad.topRight.x) * 0.5f - kRadarSize * 0.5f;
        const float cy = (quad.topLeft.y + quad.bottomLeft.y) * 0.5f - kRadarSize * 0.5f;
        if ((cx * cx + cy * cy) > maxRadiusSq)
            continue;
        markers.push_back({portal, size, MatrixText(UI::MiniMap::ElementToQuad(quad, size, size))});
    }

    RadarMiniMapRmlModel& model = m_RadarView.GetModel();
    const bool same = model.markers.size() == markers.size() &&
                      std::equal(markers.begin(), markers.end(), model.markers.begin(),
                                 [](const MiniMapMarkerEntry& a, const MiniMapMarkerEntry& b)
                                 { return a.portal == b.portal && a.size == b.size && a.transform == b.transform; });
    if (!same)
    {
        model.markers = std::move(markers);
        m_RadarView.MarkDirty("markers");
    }
}

void mu::ui::window::CMiniMap::LoadEventSchedule()
{
    if (m_eventScheduleLoaded)
        return;
    m_eventScheduleLoaded = true;
    m_eventSchedule.clear();
    m_eventUtcOffsetMin = 0;

    if (const auto bytes = Content::ReadFile(L"Data\\Interface\\RmlUi\\event_schedule.json"))
    {
        try
        {
            const auto doc = Data::Json::OrderedJson::parse(*bytes);
            if (doc.contains("utcOffsetMinutes") && doc["utcOffsetMinutes"].is_number_integer())
            {
                m_eventUtcOffsetMin = doc["utcOffsetMinutes"].get<int>();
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
                        m_eventSchedule.push_back(std::move(def));
                    }
                }
            }
        }
        catch (...)
        {
            m_eventSchedule.clear();
        }
    }

    if (m_eventSchedule.empty())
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
            m_eventSchedule.push_back(std::move(def));
        };
        addDef("Blood Castle", "BC", 20, {"01:00", "05:00", "09:00", "13:00", "17:00", "21:00"});
        addDef("Devil Square", "DS", 25, {"00:00", "04:00", "08:00", "12:00", "16:00", "20:00"});
        addDef("Chaos Castle", "CC", 15, {"12:00", "22:00"});
        addDef("Golden Invasion", "GOLD", 30, {"00:30", "04:30", "08:30", "12:30", "16:30", "20:30"});
        addDef("Red Dragon", "DRAG", 30, {"01:30", "05:30", "09:30", "13:30", "17:30", "21:30"});
        addDef("White Wizard", "WW", 30, {"02:30", "06:30", "10:30", "14:30", "18:30", "22:30"});
        addDef("Happy Hour", "EXP", 60, {"00:05", "06:05", "12:05", "18:05"});
    }
}

void mu::ui::window::CMiniMap::BindEventTimerRmlModel(Rml::DataModelConstructor& c, EventScheduleRmlModel& model)
{
    c.Bind("expanded", &model.expanded);
    c.Bind("left", &model.left);
    c.Bind("top", &model.top);
    c.Bind("summary_text", &model.summaryText);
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
                            event.StopPropagation();
                            m_eventDragActive = true;
                            m_eventDragMoved = false;
                            m_eventDragIsPill = true;
                            m_eventDragStartMouseX = g_fWindowMouseX;
                            m_eventDragStartMouseY = g_fWindowMouseY;
                            m_eventDragStartX = m_eventX;
                            m_eventDragStartY = m_eventY;
                        });
    c.BindEventCallback("event_timer_drag_start",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            m_eventDragActive = true;
                            m_eventDragMoved = false;
                            m_eventDragIsPill = false;
                            m_eventDragStartMouseX = g_fWindowMouseX;
                            m_eventDragStartMouseY = g_fWindowMouseY;
                            m_eventDragStartX = m_eventX;
                            m_eventDragStartY = m_eventY;
                        });
    c.BindEventCallback("event_timer_close",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            event.StopPropagation();
                            m_eventDragActive = false;
                            m_eventDragMoved = false;
                            m_eventDragIsPill = false;
                            m_eventExpanded = false;
                            PlayBuffer(SOUND_CLICK01);
                        });
}

void mu::ui::window::CMiniMap::SyncEventTimerModel()
{
    m_EventTimerView.Ensure();
    if (!m_EventTimerView.Document())
        return;

    const bool inShop = g_pNewUISystem != nullptr && g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_INGAMESHOP);
    const bool visible = (SceneFlag == MAIN_SCENE) && !IsVisible() && !inShop && Hero != nullptr;
    UI::RmlBridge::SyncDocumentVisibilityInFront(m_EventTimerView.Document(), visible);
    if (!visible)
    {
        m_eventDragActive = false;
        m_eventDragMoved = false;
        return;
    }

    LoadEventSchedule();

    const float boxW = m_eventExpanded ? kEventPanelWidth : kEventPillWidth;
    const float boxH = m_eventExpanded ? kEventPanelHeight : kEventPillHeight;
    m_eventX = std::clamp(m_eventX, 0.f, std::max(0.f, static_cast<float>(WindowWidth) - boxW));
    m_eventY = std::clamp(m_eventY, 0.f, std::max(0.f, static_cast<float>(WindowHeight) - boxH));

    Sync(m_EventTimerView.Binder(), &EventScheduleRmlModel::expanded, "expanded", m_eventExpanded);
    Sync(m_EventTimerView.Binder(), &EventScheduleRmlModel::left, "left", m_eventX);
    Sync(m_EventTimerView.Binder(), &EventScheduleRmlModel::top, "top", m_eventY);

    const std::time_t nowUtc = std::time(nullptr);
    if (static_cast<long long>(nowUtc) == m_eventLastSecond)
        return;
    m_eventLastSecond = static_cast<long long>(nowUtc);

    const std::time_t shifted = nowUtc + static_cast<std::time_t>(m_eventUtcOffsetMin) * 60;
    std::tm utcTm{};
#if defined(_WIN32)
    gmtime_s(&utcTm, &shifted);
#else
    gmtime_r(&shifted, &utcTm);
#endif
    const int curSec = utcTm.tm_hour * 3600 + utcTm.tm_min * 60 + utcTm.tm_sec;
    constexpr int kDaySec = 86400;

    std::vector<EventScheduleEntry> entries;
    entries.reserve(m_eventSchedule.size());
    bool anyOpen = false;
    int bestOpenIdx = -1;
    int bestNextSec = kDaySec + 1;
    int bestNextIdx = -1;

    for (std::size_t i = 0; i < m_eventSchedule.size(); ++i)
    {
        const EventScheduleDef& def = m_eventSchedule[i];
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
            {
                minDelta = nextWait;
            }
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

    Rml::String summary = "EVENT";
    if (bestOpenIdx >= 0)
    {
        summary = Rml::String("EVENT • " + m_eventSchedule[bestOpenIdx].shortName + " OPEN");
    }
    else if (bestNextIdx >= 0)
    {
        summary = Rml::String("EVENT • " + m_eventSchedule[bestNextIdx].shortName + " ") + FormatCountdown(bestNextSec);
    }

    Sync(m_EventTimerView.Binder(), &EventScheduleRmlModel::anyOpen, "any_open", anyOpen);
    Sync(m_EventTimerView.Binder(), &EventScheduleRmlModel::summaryText, "summary_text", std::move(summary));
    m_EventTimerView.GetModel().events = std::move(entries);
    m_EventTimerView.MarkDirty("events");
}
