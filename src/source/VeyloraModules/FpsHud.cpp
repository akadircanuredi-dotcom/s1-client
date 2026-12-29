#include "stdafx.h"
#include "VeyloraModules/FpsHud.h"

#include "Data/GameConfig/GameConfig.h"
#include "Scenes/SceneCore.h"
#include "UI/Core/WindowCommon.h"
#include "UI/Core/WindowSystem.h"
#include "UI/Diagnostics/DiagnosticsModel.h"

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>

extern float g_fWindowMouseX;
extern float g_fWindowMouseY;
extern unsigned int WindowWidth;
extern unsigned int WindowHeight;

namespace VeyloraModules::FpsHud
{
namespace
{
struct ExpSample
{
    std::chrono::steady_clock::time_point time;
    std::int64_t exp;
};

struct ExpWindowOption
{
    const char* label;
    std::chrono::seconds duration;
    double perSecondsDivisor;
};

constexpr ExpWindowOption kExpWindows[] = {
    {"EXP/s", std::chrono::seconds(10), 10.0},  {"EXP/m", std::chrono::seconds(60), 1.0},
    {"EXP/5m", std::chrono::seconds(300), 1.0}, {"EXP/15m", std::chrono::seconds(900), 1.0},
    {"EXP/h", std::chrono::seconds(3600), 1.0},
};
constexpr int kExpWindowCount = static_cast<int>(sizeof(kExpWindows) / sizeof(kExpWindows[0]));

constexpr int kQuickFpsCaps[] = {60, 120, 144, -1};
constexpr int kQuickFpsCapCount = static_cast<int>(sizeof(kQuickFpsCaps) / sizeof(kQuickFpsCaps[0]));

std::deque<ExpSample> g_expSamples;
int g_expWindowMode = 1;
bool g_expDirty = false;
bool g_fpsCollapsed = false;
bool g_collapsedDirty = false;

bool g_dragActive = false;
bool g_dragMoved = false;
float g_dragStartMouseX = 0.f;
float g_dragStartMouseY = 0.f;
float g_dragStartPanelX = 0.f;
float g_dragStartPanelY = 0.f;
int g_customPosX = -1;
int g_customPosY = -1;
bool g_loadedConfigPos = false;
auto g_suppressClickUntil = std::chrono::steady_clock::time_point{};

UI::Diagnostics::DiagnosticsModel* g_boundModel = nullptr;
Rml::ElementDocument* g_boundDoc = nullptr;

Rml::String FormatFpsCapText(int cap)
{
    if (cap <= 0)
        return "UNL";
    return Rml::String(std::to_string(cap));
}

int NextQuickFpsCap(int currentCap)
{
    for (int i = 0; i < kQuickFpsCapCount; ++i)
    {
        if (kQuickFpsCaps[i] == currentCap)
            return kQuickFpsCaps[(i + 1) % kQuickFpsCapCount];
    }
    return 120;
}

Rml::String FormatExpRate(double value)
{
    if (value <= 0.5)
        return "0";

    char buf[48];
    if (value >= 1'000'000'000.0)
        std::snprintf(buf, sizeof(buf), "%.2fB", value / 1'000'000'000.0);
    else if (value >= 1'000'000.0)
        std::snprintf(buf, sizeof(buf), "%.2fM", value / 1'000'000.0);
    else if (value >= 10'000.0)
        std::snprintf(buf, sizeof(buf), "%.1fK", value / 1'000.0);
    else
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value + 0.5));
    return Rml::String(buf);
}

void ClampPanelCoords(Rml::Element* panel, int& posX, int& posY)
{
    const auto size = panel->GetBox().GetSize(Rml::BoxArea::Border);
    const int boxW = std::max(40, static_cast<int>(std::ceil(size.x)));
    const int boxH = std::max(24, static_cast<int>(std::ceil(size.y)));
    const int maxX = std::max(0, static_cast<int>(WindowWidth) - boxW);
    const int maxY = std::max(0, static_cast<int>(WindowHeight) - boxH);
    posX = std::clamp(posX, 0, maxX);
    posY = std::clamp(posY, 0, maxY);
}
} // namespace

bool ShouldShow(bool rawShown)
{
    if (g_pNewUISystem != nullptr)
    {
        if (g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_INGAMESHOP) ||
            g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_INVENTORY) ||
            g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_CHARACTER))
        {
            return false;
        }
    }
    return rawShown;
}

bool ConsumeCollapsedChanged()
{
    const bool changed = g_collapsedDirty;
    g_collapsedDirty = false;
    return changed;
}

void RecordExperienceGain(std::int64_t gained)
{
    if (gained <= 0)
        return;

    const auto now = std::chrono::steady_clock::now();
    g_expSamples.push_back({now, gained});
    const auto maxAge = std::chrono::seconds(3600);
    while (!g_expSamples.empty() && (now - g_expSamples.front().time) > maxAge)
    {
        g_expSamples.pop_front();
    }
    g_expDirty = true;
}

bool ConsumeDirty()
{
    const bool dirty = g_expDirty;
    g_expDirty = false;
    return dirty;
}

void UpdateMetrics(UI::Diagnostics::DiagnosticsModel& model, std::chrono::steady_clock::time_point now)
{
    model.fpsCollapsed = g_fpsCollapsed;
    model.fpsCapText = FormatFpsCapText(GameConfig::GetInstance().GetFpsCap());

    const auto maxAge = std::chrono::seconds(3600);
    while (!g_expSamples.empty() && (now - g_expSamples.front().time) > maxAge)
    {
        g_expSamples.pop_front();
    }

    const int mode = std::clamp(g_expWindowMode, 0, kExpWindowCount - 1);
    const ExpWindowOption& opt = kExpWindows[mode];
    std::int64_t total = 0;
    for (const auto& sample : g_expSamples)
    {
        if ((now - sample.time) <= opt.duration)
            total += sample.exp;
    }

    model.expWindowLabel = opt.label;
    model.expRateText = FormatExpRate(static_cast<double>(total) / opt.perSecondsDivisor);
}

void BindModel(Rml::DataModelConstructor& constructor, UI::Diagnostics::DiagnosticsModel& model)
{
    g_boundModel = &model;
    constructor.Bind("fps_cap_text", &model.fpsCapText);
    constructor.Bind("exp_window_label", &model.expWindowLabel);
    constructor.Bind("exp_rate_text", &model.expRateText);
    constructor.Bind("fps_collapsed", &model.fpsCollapsed);

    constructor.BindEventCallback("diag_drag_start",
                                  [](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                                  {
                                      if (event.GetParameter<int>("button", 0) != 0)
                                          return;
                                      if (!g_boundModel || !g_boundDoc)
                                          return;
                                      if (!g_boundModel->fpsOnly || g_boundModel->details || g_boundModel->counters)
                                          return;
                                      auto* panel = g_boundDoc->GetElementById("panel");
                                      if (panel == nullptr)
                                          return;
                                      g_dragActive = true;
                                      g_dragMoved = false;
                                      g_dragStartMouseX = g_fWindowMouseX;
                                      g_dragStartMouseY = g_fWindowMouseY;
                                      g_dragStartPanelX = panel->GetAbsoluteLeft();
                                      g_dragStartPanelY = panel->GetAbsoluteTop();
                                  });
    constructor.BindEventCallback("diag_cycle_fps_cap",
                                  [](Rml::DataModelHandle handle, Rml::Event&, const Rml::VariantList&)
                                  {
                                      if (std::chrono::steady_clock::now() < g_suppressClickUntil)
                                          return;
                                      auto& cfg = GameConfig::GetInstance();
                                      const int nextCap = NextQuickFpsCap(cfg.GetFpsCap());
                                      SetTargetFps(nextCap);
                                      cfg.SetFpsCap(nextCap);
                                      cfg.Save();
                                      if (g_boundModel)
                                          g_boundModel->fpsCapText = FormatFpsCapText(nextCap);
                                      handle.DirtyVariable("fps_cap_text");
                                      g_expDirty = true;
                                  });
    constructor.BindEventCallback("diag_cycle_exp_window",
                                  [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                                  {
                                      if (std::chrono::steady_clock::now() < g_suppressClickUntil)
                                          return;
                                      g_expWindowMode = (g_expWindowMode + 1) % kExpWindowCount;
                                      g_expDirty = true;
                                  });
    constructor.BindEventCallback("diag_close_fps",
                                  [](Rml::DataModelHandle handle, Rml::Event& event, const Rml::VariantList&)
                                  {
                                      event.StopPropagation();
                                      g_fpsCollapsed = true;
                                      g_collapsedDirty = true;
                                      if (g_boundModel)
                                          g_boundModel->fpsCollapsed = true;
                                      handle.DirtyVariable("fps_collapsed");
                                      g_suppressClickUntil =
                                          std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
                                  });
    constructor.BindEventCallback("diag_open_fps",
                                  [](Rml::DataModelHandle handle, Rml::Event& event, const Rml::VariantList&)
                                  {
                                      event.StopPropagation();
                                      if (std::chrono::steady_clock::now() < g_suppressClickUntil)
                                          return;
                                      g_fpsCollapsed = false;
                                      g_collapsedDirty = true;
                                      if (g_boundModel)
                                          g_boundModel->fpsCollapsed = false;
                                      handle.DirtyVariable("fps_collapsed");
                                  });
}

void ApplyPositionAndDrag(Rml::ElementDocument* doc, const UI::Diagnostics::DiagnosticsModel& model)
{
    g_boundDoc = doc;
    if (doc == nullptr || !model.fpsOnly || model.details || model.counters)
    {
        g_dragActive = false;
        g_dragMoved = false;
        return;
    }

    auto* panel = doc->GetElementById("panel");
    if (panel == nullptr)
        return;

    if (!g_loadedConfigPos)
    {
        auto& cfg = GameConfig::GetInstance();
        g_customPosX = cfg.GetFpsHudPosX();
        g_customPosY = cfg.GetFpsHudPosY();
        g_loadedConfigPos = true;
    }

    const auto now = std::chrono::steady_clock::now();
    if (g_dragActive)
    {
        const bool leftMouseHeld = mu::ui::window::IsRepeat(VK_LBUTTON) || mu::ui::window::IsPress(VK_LBUTTON);
        if (leftMouseHeld)
        {
            const float dx = g_fWindowMouseX - g_dragStartMouseX;
            const float dy = g_fWindowMouseY - g_dragStartMouseY;
            if (std::fabs(dx) > 5.f || std::fabs(dy) > 5.f)
                g_dragMoved = true;
            if (g_dragMoved)
            {
                int nextX = static_cast<int>(std::round(g_dragStartPanelX + dx));
                int nextY = static_cast<int>(std::round(g_dragStartPanelY + dy));
                ClampPanelCoords(panel, nextX, nextY);
                g_customPosX = nextX;
                g_customPosY = nextY;
            }
        }
        else
        {
            g_dragActive = false;
            if (g_dragMoved && g_customPosX >= 0 && g_customPosY >= 0)
            {
                auto& cfg = GameConfig::GetInstance();
                cfg.SetFpsHudPos(g_customPosX, g_customPosY);
                cfg.Save();
                g_suppressClickUntil = now + std::chrono::milliseconds(250);
            }
            g_dragMoved = false;
        }
    }

    if (g_customPosX >= 0 && g_customPosY >= 0)
    {
        int clampedX = g_customPosX;
        int clampedY = g_customPosY;
        ClampPanelCoords(panel, clampedX, clampedY);
        panel->SetProperty(Rml::PropertyId::Left, Rml::Property(static_cast<float>(clampedX), Rml::Unit::PX));
        panel->SetProperty(Rml::PropertyId::Top, Rml::Property(static_cast<float>(clampedY), Rml::Unit::PX));
        doc->UpdateDocument();
    }
    else if (WindowWidth > 0 && WindowHeight > 0)
    {
        constexpr int kRadarSizePx = 144;
        constexpr int kRadarMarginPx = 12;
        constexpr int kRadarTopPx = 32;
        constexpr int kGapBelowRadarPx = 6;
        int defaultX = static_cast<int>(WindowWidth) - kRadarSizePx - kRadarMarginPx;
        int defaultY = kRadarTopPx + kRadarSizePx + kGapBelowRadarPx;
        ClampPanelCoords(panel, defaultX, defaultY);
        panel->SetProperty(Rml::PropertyId::Left, Rml::Property(static_cast<float>(defaultX), Rml::Unit::PX));
        panel->SetProperty(Rml::PropertyId::Top, Rml::Property(static_cast<float>(defaultY), Rml::Unit::PX));
        doc->UpdateDocument();
    }
}

void Reset()
{
    g_expSamples.clear();
    g_expDirty = false;
    g_boundModel = nullptr;
    g_boundDoc = nullptr;
    g_dragActive = false;
    g_dragMoved = false;
    g_loadedConfigPos = false;
}
} // namespace VeyloraModules::FpsHud
