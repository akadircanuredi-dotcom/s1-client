#include "stdafx.h"
#include "UI/Diagnostics/DiagnosticsOverlay.h"
#include "UI/Diagnostics/DiagnosticsModel.h"

#include "Core/Utilities/FrameProfiler.h"
#include "Data/GameConfig/GameConfig.h"
#include "Render/Renderer/MuRenderer.h"
#include "Scenes/SceneCore.h"
#include "UI/Core/WindowCommon.h"
#include "UI/Core/WindowSystem.h"
#include "UI/Placement/WindowPlacement.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlThemedView.h"
#include "UI/RmlBridge/RmlWorkspaceParticipant.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <memory>

extern float g_fWindowMouseX;
extern float g_fWindowMouseY;
extern unsigned int WindowWidth;
extern unsigned int WindowHeight;

namespace UI::Diagnostics
{
namespace
{
using View = UI::RmlBridge::ThemedView<DiagnosticsModel>;
std::unique_ptr<View> g_view;
constexpr auto RefreshInterval = std::chrono::milliseconds(250);
auto g_nextRefresh = std::chrono::steady_clock::time_point{};
constexpr size_t GraphBars = 60;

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

Rml::String FormatFpsCapText(int cap)
{
    if (cap <= 0)
    {
        return "UNL";
    }
    return Rml::String(std::to_string(cap));
}

int NextQuickFpsCap(int currentCap)
{
    for (int i = 0; i < kQuickFpsCapCount; ++i)
    {
        if (kQuickFpsCaps[i] == currentCap)
        {
            return kQuickFpsCaps[(i + 1) % kQuickFpsCapCount];
        }
    }
    return 120;
}

std::deque<ExpSample> g_expSamples;
int g_expWindowMode = 1; // Default: EXP/m
bool g_expDirty = false;

bool g_dragActive = false;
bool g_dragMoved = false;
float g_dragStartMouseX = 0.f;
float g_dragStartMouseY = 0.f;
float g_dragStartPanelX = 0.f;
float g_dragStartPanelY = 0.f;
int g_customPosX = -1;
int g_customPosY = -1;
bool g_loadedConfigPos = false;
bool g_fpsCollapsed = false;
auto g_suppressClickUntil = std::chrono::steady_clock::time_point{};

void ClampPanelCoords(Rml::Element* panel, int& posX, int& posY)
{
    const auto size = panel->GetBox().GetSize(Rml::BoxArea::Border);
    const int boxW = std::max(80, static_cast<int>(std::ceil(size.x)));
    const int boxH = std::max(30, static_cast<int>(std::ceil(size.y)));
    const int maxX = std::max(0, static_cast<int>(WindowWidth) - boxW);
    const int maxY = std::max(0, static_cast<int>(WindowHeight) - boxH);
    posX = std::clamp(posX, 0, maxX);
    posY = std::clamp(posY, 0, maxY);
}

void ApplyCustomFpsHudPosition(const DiagnosticsModel& model)
{
    if (!g_view || !model.fpsOnly || model.details || model.counters)
    {
        g_dragActive = false;
        g_dragMoved = false;
        return;
    }

    auto* doc = g_view->Document();
    auto* panel = doc != nullptr ? doc->GetElementById("panel") : nullptr;
    if (doc == nullptr || panel == nullptr)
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
            {
                g_dragMoved = true;
            }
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

Rml::String FormatExpRate(double value)
{
    if (value <= 0.5)
    {
        return "0";
    }

    char buf[48];
    if (value >= 1'000'000'000.0)
    {
        std::snprintf(buf, sizeof(buf), "%.2fB", value / 1'000'000'000.0);
    }
    else if (value >= 1'000'000.0)
    {
        std::snprintf(buf, sizeof(buf), "%.2fM", value / 1'000'000.0);
    }
    else if (value >= 10'000.0)
    {
        std::snprintf(buf, sizeof(buf), "%.1fK", value / 1'000.0);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(value + 0.5));
    }
    return Rml::String(buf);
}

void UpdateExpMeter(DiagnosticsModel& model, std::chrono::steady_clock::time_point now)
{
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
        {
            total += sample.exp;
        }
    }

    model.expWindowLabel = opt.label;
    model.expRateText = FormatExpRate(static_cast<double>(total) / opt.perSecondsDivisor);
}

void RegisterModel(Rml::DataModelConstructor& constructor, DiagnosticsModel& model)
{
    constructor.RegisterTransformFunc("fixed",
                                      [](const Rml::VariantList& args) -> Rml::Variant
                                      {
                                          if (args.empty())
                                              return Rml::Variant(Rml::String());
                                          char text[48];
                                          std::snprintf(text, sizeof(text), "%.2f", args.front().Get<double>());
                                          return Rml::Variant(Rml::String(text));
                                      });
    constructor.RegisterTransformFunc("whole",
                                      [](const Rml::VariantList& args) -> Rml::Variant
                                      {
                                          if (args.empty())
                                              return Rml::Variant(Rml::String());
                                          char text[48];
                                          std::snprintf(text, sizeof(text), "%.0f", args.front().Get<double>());
                                          return Rml::Variant(Rml::String(text));
                                      });
    auto columns = constructor.RegisterStruct<DiagnosticsModel::PassColumns>();
    columns.RegisterMember("names", &DiagnosticsModel::PassColumns::names);
    columns.RegisterMember("ms", &DiagnosticsModel::PassColumns::milliseconds);
    columns.RegisterMember("draws", &DiagnosticsModel::PassColumns::draws);
    columns.RegisterMember("merged", &DiagnosticsModel::PassColumns::merged);
    columns.RegisterMember("vertex_kb", &DiagnosticsModel::PassColumns::vertexKB);
    constructor.RegisterArray<Rml::Vector<float>>();
    constructor.RegisterArray<Rml::Vector<Rml::String>>();
    constructor.Bind("details", &model.details);
    constructor.Bind("counters", &model.counters);
    constructor.Bind("fps_only", &model.fpsOnly);
    constructor.Bind("fps", &model.fps);
    constructor.Bind("average_fps", &model.averageFps);
    constructor.Bind("low_fps", &model.lowFps);
    constructor.Bind("slowest_fps", &model.slowestFps);
    constructor.Bind("info", &model.info);
    constructor.Bind("frame_ms", &model.frameMs);
    constructor.Bind("cpu", &model.cpu);
    constructor.Bind("cpu_available", &model.cpuAvailable);
    constructor.Bind("vsync", &model.vsync);
    constructor.Bind("driver", &model.driver);
    constructor.Bind("ui_update", &model.uiUpdate);
    constructor.Bind("ui_render", &model.uiRender);
    constructor.Bind("rml_update", &model.rmlUpdate);
    constructor.Bind("rml_render", &model.rmlRender);
    constructor.Bind("renderer_begin", &model.rendererBegin);
    constructor.Bind("renderer_end", &model.rendererEnd);
    constructor.Bind("submit", &model.submit);
    constructor.Bind("end_offscreen", &model.endOffscreen);
    constructor.Bind("end_stage", &model.endStage);
    constructor.Bind("end_replay", &model.endReplay);
    constructor.Bind("end_post_ui", &model.endPostUi);
    constructor.Bind("requested", &model.requested);
    constructor.Bind("submitted", &model.submitted);
    constructor.Bind("commands", &model.commands);
    constructor.Bind("frame_vertex_kb", &model.frameVertexKB);
    constructor.Bind("textures_uploaded", &model.texturesUploaded);
    constructor.Bind("glyphs_uploaded", &model.glyphsUploaded);
    constructor.Bind("pipeline_binds", &model.pipelineBinds);
    constructor.Bind("sampler_binds", &model.samplerBinds);
    constructor.Bind("vertex_uniforms", &model.vertexUniformPushes);
    constructor.Bind("fragment_uniforms", &model.fragmentUniformPushes);
    constructor.Bind("merged_2d", &model.merged2D);
    constructor.Bind("skin_gpu", &model.skinGpu);
    constructor.Bind("skin_cpu_ineligible", &model.skinCpuIneligible);
    constructor.Bind("skin_failed", &model.skinFailed);
    constructor.Bind("batch_draws", &model.batchDraws);
    constructor.Bind("vertices_per_batch", &model.verticesPerBatch);
    constructor.Bind("passes_left", &model.passesLeft);
    constructor.Bind("passes_right", &model.passesRight);
    constructor.Bind("history", &model.history);
    constructor.Bind("fps_cap_text", &model.fpsCapText);
    constructor.Bind("exp_window_label", &model.expWindowLabel);
    constructor.Bind("exp_rate_text", &model.expRateText);
    constructor.Bind("fps_collapsed", &model.fpsCollapsed);
    constructor.BindEventCallback("diag_drag_start",
                                  [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&)
                                  {
                                      if (!g_view)
                                          return;
                                      const auto& m = g_view->GetModel();
                                      if (!m.fpsOnly || m.details || m.counters)
                                          return;
                                      auto* doc = g_view->Document();
                                      auto* panel = doc != nullptr ? doc->GetElementById("panel") : nullptr;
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
                                      if (g_view)
                                      {
                                          g_view->GetModel().fpsCapText = FormatFpsCapText(nextCap);
                                      }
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
                                      if (g_view)
                                      {
                                          g_view->GetModel().fpsCollapsed = true;
                                      }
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
                                      if (g_view)
                                      {
                                          g_view->GetModel().fpsCollapsed = false;
                                      }
                                      handle.DirtyVariable("fps_collapsed");
                                  });
}

bool EnsureView()
{
    if (!g_view)
    {
        UI::RmlBridge::ThemedViewOptions options;
        options.afterBuild = [] { UI::Placement::Invalidate(); };
        g_view = std::make_unique<View>(
            "diagnostics", RegisterModel,
            std::vector<UI::RmlBridge::ThemedDocumentSpec>{{"Data/Interface/RmlUi/diagnostics.rml"}},
            std::move(options));
    }
    return g_view->Ensure();
}

void UpdateTimings(DiagnosticsModel& model)
{
    using Pass = FrameProfiler::Pass;
    model.uiUpdate = FrameProfiler::CompletedMs(Pass::UIUpdate);
    model.uiRender = FrameProfiler::CompletedMs(Pass::UI);
    model.rmlUpdate = FrameProfiler::CompletedMs(Pass::RmlUiUpdate);
    model.rmlRender = FrameProfiler::CompletedMs(Pass::RmlUiRender);
    model.rendererBegin = FrameProfiler::CompletedMs(Pass::RendererBegin);
    model.rendererEnd = FrameProfiler::CompletedMs(Pass::RendererEnd);
    model.submit = FrameProfiler::CompletedMs(Pass::RendererSubmit);
    model.endOffscreen = FrameProfiler::CompletedMs(Pass::RendererOffscreen);
    model.endStage = FrameProfiler::CompletedMs(Pass::RendererStage);
    model.endReplay = FrameProfiler::CompletedMs(Pass::RendererReplay);
    model.endPostUi = FrameProfiler::CompletedMs(Pass::RendererPostUi);
    const char* driver = mu::GetRenderer().GetGPUDriverName();
    model.driver = driver ? driver : "Unavailable";
}

void UpdateCounters(DiagnosticsModel& model)
{
    using Counter = FrameProfiler::Counter;
    const auto stats = mu::GetRenderer().GetFrameStats();
    model.requested = static_cast<int>(stats.requestedDrawCalls);
    model.submitted = static_cast<int>(stats.submittedDrawCalls);
    model.commands = static_cast<int>(stats.commandCount);
    model.frameVertexKB = static_cast<float>(stats.vertexBytes) / 1024.f;
    model.texturesUploaded = static_cast<int>(stats.textureUploads);
    model.glyphsUploaded = static_cast<int>(FrameProfiler::CompletedCounter(Counter::GlyphUploads));
    model.pipelineBinds = static_cast<int>(stats.pipelineBinds);
    model.samplerBinds = static_cast<int>(stats.samplerBinds);
    model.vertexUniformPushes = static_cast<int>(stats.vertexUniformPushes);
    model.fragmentUniformPushes = static_cast<int>(stats.fragmentUniformPushes);
    model.merged2D = static_cast<int>(stats.merged2DDrawCalls);
    model.skinGpu = static_cast<int>(FrameProfiler::CompletedCounter(Counter::GpuSkinningSubmissions));
    model.skinCpuIneligible = static_cast<int>(FrameProfiler::CompletedCounter(Counter::CpuSkinningIneligible));
    model.skinFailed = static_cast<int>(FrameProfiler::CompletedCounter(Counter::GpuSkinningFailures));
    const auto batchDraws = FrameProfiler::CompletedCounter(Counter::BatchDraws);
    const auto batchVertices = FrameProfiler::CompletedCounter(Counter::BatchVertices);
    model.batchDraws = static_cast<int>(batchDraws);
    model.verticesPerBatch = batchDraws > 0 ? static_cast<float>(batchVertices) / static_cast<float>(batchDraws) : 0.f;
    // The first half of the passes in the left columns, the rest in the right.
    constexpr int PassCount = static_cast<int>(FrameProfiler::Pass::Count_);
    model.passesLeft = {};
    model.passesRight = {};
    for (int index = 0; index < PassCount; ++index)
    {
        const auto pass = static_cast<FrameProfiler::Pass>(index);
        auto& columns = index * 2 < PassCount ? model.passesLeft : model.passesRight;
        const auto addLine = [](Rml::String& column, const char* text)
        {
            if (!column.empty())
                column += '\n';
            column += text;
        };
        char text[32];
        addLine(columns.names, FrameProfiler::kPassNames[index]);
        std::snprintf(text, sizeof(text), "%.2f", FrameProfiler::CompletedMs(pass));
        addLine(columns.milliseconds, text);
        std::snprintf(text, sizeof(text), "%u", FrameProfiler::CompletedCounter(pass, Counter::DrawCalls));
        addLine(columns.draws, text);
        std::snprintf(text, sizeof(text), "%u", FrameProfiler::CompletedCounter(pass, Counter::MergedDraws));
        addLine(columns.merged, text);
        constexpr float BytesPerKilobyte = 1024.f;
        std::snprintf(text, sizeof(text), "%.2f",
                      FrameProfiler::CompletedCounter(pass, Counter::VertexBytes) / BytesPerKilobyte);
        addLine(columns.vertexKB, text);
    }
}

void UpdateSummary(DiagnosticsModel& model, const FrameSummary& summary)
{
    model.fps = summary.fps;
    model.averageFps = summary.averageFps;
    model.lowFps = summary.lowFps;
    model.slowestFps = summary.slowestFps;
    model.info.assign(summary.info.begin(), summary.info.end());
    model.frameMs = summary.frameMs;
    model.cpu = summary.cpu;
    model.cpuAvailable = summary.cpu >= 0;
    model.vsync = summary.vsync;
    // Each bar is the slowest frame of its group, so a spike still shows with a fifth of the bars. The
    // bar count never changes: a shrinking array leaves RmlUi evaluating the bars it is about to remove.
    const size_t samples = summary.history.size();
    model.history.assign(GraphBars, 0.f);
    for (size_t i = 0; i < samples; ++i)
    {
        float& bar = model.history[samples <= GraphBars ? i : i * GraphBars / samples];
        bar = std::max(bar, summary.history[(summary.oldestSample + i) % samples]);
    }
}
} // namespace

void RecordExperienceGain(std::int64_t gained)
{
    if (gained <= 0)
    {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    g_expSamples.push_back({now, gained});
    const auto maxAge = std::chrono::seconds(3600);
    while (!g_expSamples.empty() && (now - g_expSamples.front().time) > maxAge)
    {
        g_expSamples.pop_front();
    }
    g_expDirty = true;
}

void Initialize()
{
    UI::RmlBridge::RegisterWorkspaceDocument(
        "diagnostics", [] { return g_view ? g_view->Document() : nullptr; }, "panel");
}

void Update(const FrameSummary& summary)
{
    const bool rawShown = summary.details || summary.counters || summary.fpsOnly;
    const bool inShop = g_pNewUISystem != nullptr && g_pNewUISystem->IsVisible(mu::ui::window::INTERFACE_INGAMESHOP);
    const bool shown = rawShown && !inShop;
    FrameProfiler::g_TimingForOverlay = shown;
    if (!shown && !g_view)
        return;
    if (!EnsureView())
        return;
    auto& model = g_view->GetModel();
    const bool changed = model.details != summary.details || model.counters != summary.counters ||
                         model.fpsOnly != summary.fpsOnly || model.fpsCollapsed != g_fpsCollapsed;
    model.details = summary.details;
    model.counters = summary.counters;
    model.fpsOnly = summary.fpsOnly;
    model.fpsCollapsed = g_fpsCollapsed;
    UI::RmlBridge::SyncDocumentVisibilityInFront(g_view->Document(), shown);
    const auto now = std::chrono::steady_clock::now();
    if (shown && (changed || g_expDirty || now >= g_nextRefresh))
    {
        UpdateSummary(model, summary);
        UpdateTimings(model);
        model.fpsCapText = FormatFpsCapText(GameConfig::GetInstance().GetFpsCap());
        UpdateExpMeter(model, now);
        g_expDirty = false;
        if (summary.counters)
            UpdateCounters(model);
        static constexpr const char* Fields[] = {"details",
                                                 "counters",
                                                 "fps_only",
                                                 "fps",
                                                 "average_fps",
                                                 "low_fps",
                                                 "slowest_fps",
                                                 "frame_ms",
                                                 "cpu",
                                                 "vsync",
                                                 "driver",
                                                 "ui_update",
                                                 "ui_render",
                                                 "rml_update",
                                                 "rml_render",
                                                 "renderer_begin",
                                                 "renderer_end",
                                                 "submit",
                                                 "end_offscreen",
                                                 "end_stage",
                                                 "end_replay",
                                                 "end_post_ui",
                                                 "requested",
                                                 "submitted",
                                                 "commands",
                                                 "frame_vertex_kb",
                                                 "textures_uploaded",
                                                 "glyphs_uploaded",
                                                 "pipeline_binds",
                                                 "sampler_binds",
                                                 "vertex_uniforms",
                                                 "fragment_uniforms",
                                                 "merged_2d",
                                                 "skin_gpu",
                                                 "skin_cpu_ineligible",
                                                 "skin_failed",
                                                 "batch_draws",
                                                 "vertices_per_batch",
                                                 "passes_left",
                                                 "passes_right",
                                                 "history",
                                                 "info",
                                                 "fps_cap_text",
                                                 "exp_window_label",
                                                 "exp_rate_text",
                                                 "fps_collapsed"};
        for (const char* field : Fields)
            g_view->MarkDirty(field);
        g_view->MarkDirty("cpu_available");
        g_nextRefresh = now + RefreshInterval;
    }
    if (changed)
        UI::Placement::Invalidate();
    // Also works in the login scene, where CSystem::Update does not run.
    if (shown || changed)
        UI::Placement::Update();
    if (shown)
        ApplyCustomFpsHudPosition(model);
}

void Release()
{
    UI::Placement::UnregisterParticipant("diagnostics");
    g_view.reset();
    g_nextRefresh = {};
    g_expSamples.clear();
    g_expDirty = false;
    g_dragActive = false;
    g_dragMoved = false;
    g_loadedConfigPos = false;
}
} // namespace UI::Diagnostics
