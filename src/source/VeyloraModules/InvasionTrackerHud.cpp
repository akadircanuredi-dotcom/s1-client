// clang-format off
#include "stdafx.h"
#include "VeyloraModules/InvasionTrackerHud.h"

#include "Audio/DSPlaySound.h"
#include "Scenes/SceneCore.h"
#include "UI/Core/WindowCommon.h"
#include "UI/Core/WindowSystem.h"
#include "UI/RmlBridge/RmlDocumentVisibility.h"
#include "UI/RmlBridge/RmlThemedView.h"
#include "VeyloraModules/HudInputGuard.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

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
constexpr float kPanelHeight = 210.f;
constexpr float kDragThreshold = 5.f;

std::mutex g_invMutex;
std::vector<VeyloraModules::InvasionTrackerEntry> g_invEntries;
unsigned long long g_invRevision = 0;

template <typename Model, typename T>
void SyncField(RmlModelBinder<Model>& binder, T Model::* field, const char* name, T value)
{
    Model& model = binder.GetModel();
    if (model.*field == value)
        return;
    model.*field = std::move(value);
    binder.MarkDirty(name);
}

std::string WideToUtf8(const wchar_t* s)
{
    if (s == nullptr)
        return {};
    std::string out;
    for (const wchar_t* p = s; *p != L'\0'; ++p)
    {
        const unsigned int ch = static_cast<unsigned int>(*p);
        if (ch < 0x80u)
            out.push_back(static_cast<char>(ch));
        else
            out.push_back('?');
    }
    return out;
}
} // namespace

namespace VeyloraModules
{
void HandleInvasionSyncNotice(const wchar_t* text)
{
    if (text == nullptr)
        return;
    constexpr const wchar_t* kPrefix = L"[INV_SYNC]";
    constexpr std::size_t kPrefixLen = 10;
    if (wcsncmp(text, kPrefix, kPrefixLen) != 0)
        return;

    const std::string raw = WideToUtf8(text + kPrefixLen);
    std::vector<InvasionTrackerEntry> parsed;
    std::size_t pos = 0;
    while (pos < raw.size())
    {
        const std::size_t semi = raw.find(';', pos);
        const std::string token = raw.substr(pos, semi == std::string::npos ? std::string::npos : semi - pos);
        if (semi == std::string::npos)
            pos = raw.size();
        else
            pos = semi + 1;

        const std::size_t colon = token.find(':');
        if (colon == std::string::npos || colon == 0)
            continue;

        const std::string name = token.substr(0, colon);
        const std::string countStr = token.substr(colon + 1);
        int alive = 0;
        int total = 0;
        if (std::sscanf(countStr.c_str(), "%d/%d", &alive, &total) == 2)
        {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%d / %d", alive, total);
            parsed.push_back({Rml::String(name.c_str()), Rml::String(buf), alive > 0});
        }
    }

    std::lock_guard<std::mutex> lock(g_invMutex);
    g_invEntries = std::move(parsed);
    ++g_invRevision;
}

struct InvasionTrackerHud::Impl
{
    using InvasionTrackerView = UI::RmlBridge::ThemedView<InvasionTrackerRmlModel>;
    std::unique_ptr<InvasionTrackerView> view;
};

void InvasionTrackerHud::EnsureView()
{
    if (m_impl == nullptr)
        m_impl = new Impl();
    if (!m_impl->view)
    {
        using InvasionTrackerView = UI::RmlBridge::ThemedView<InvasionTrackerRmlModel>;
        m_impl->view = std::make_unique<InvasionTrackerView>(
            "invasion_tracker_hud",
            [this](Rml::DataModelConstructor& c, InvasionTrackerRmlModel& model) { BindModel(c, model); },
            std::vector<UI::RmlBridge::ThemedDocumentSpec>{{"Data/Interface/RmlUi/invasion_tracker_hud.rml"}});
    }
    m_impl->view->Ensure();
}

void InvasionTrackerHud::Release()
{
    if (m_impl != nullptr)
    {
        if (m_impl->view)
            m_impl->view->Release();
        delete m_impl;
        m_impl = nullptr;
    }
}

void InvasionTrackerHud::BindModel(Rml::DataModelConstructor& c, InvasionTrackerRmlModel& model)
{
    c.Bind("expanded", &model.expanded);
    c.Bind("any_alive", &model.anyAlive);
    c.Bind("left", &model.left);
    c.Bind("top", &model.top);
    c.Bind("pill_text", &model.pillText);

    auto entry = c.RegisterStruct<InvasionTrackerEntry>();
    entry.RegisterMember("name", &InvasionTrackerEntry::name);
    entry.RegisterMember("count_text", &InvasionTrackerEntry::countText);
    entry.RegisterMember("alive", &InvasionTrackerEntry::alive);
    c.RegisterArray<std::vector<InvasionTrackerEntry>>();
    c.Bind("entries", &model.entries);

    c.BindEventCallback("inv_tracker_pill_mousedown",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (!HudInputGuard::IsLeftMouseEvent(event) ||
                                HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kInvasionTrackerHudDepth))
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
    c.BindEventCallback("inv_tracker_drag_start",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (!HudInputGuard::IsLeftMouseEvent(event) ||
                                HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kInvasionTrackerHudDepth))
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
    c.BindEventCallback("inv_tracker_close",
                        [this](Rml::DataModelHandle, Rml::Event& event, const Rml::VariantList&)
                        {
                            if (HudInputGuard::IsPointBlockedForBackgroundHud(
                                    HudInputGuard::EventMousePoint(event, g_fWindowMouseX, g_fWindowMouseY),
                                    HudInputGuard::kInvasionTrackerHudDepth))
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

void InvasionTrackerHud::HandleDragAndToggle()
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
        PlayBuffer(SOUND_CLICK01);
    }
}

void InvasionTrackerHud::Update(bool fullMiniMapVisible)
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

    if (!m_posInitialized && WindowWidth > 0 && WindowHeight > 0)
    {
        m_posInitialized = true;
        m_posX = std::max(0.f, static_cast<float>(WindowWidth) - kPillWidth - 16.f);
        m_posY = std::max(0.f, static_cast<float>(WindowHeight) - 208.f);
    }

    const float boxW = m_expanded ? kPanelWidth : kPillWidth;
    const float boxH = m_expanded ? kPanelHeight : kPillHeight;
    m_posX = std::clamp(m_posX, 0.f, std::max(0.f, static_cast<float>(WindowWidth) - boxW));
    m_posY = std::clamp(m_posY, 0.f, std::max(0.f, static_cast<float>(WindowHeight) - boxH));

    SyncField(m_impl->view->Binder(), &InvasionTrackerRmlModel::expanded, "expanded", m_expanded);
    SyncField(m_impl->view->Binder(), &InvasionTrackerRmlModel::left, "left", m_posX);
    SyncField(m_impl->view->Binder(), &InvasionTrackerRmlModel::top, "top", m_posY);

    const bool pointerBlocked =
        !m_dragActive &&
        HudInputGuard::IsPointBlockedForBackgroundHud({g_fWindowMouseX, g_fWindowMouseY},
                                                      HudInputGuard::kInvasionTrackerHudDepth);
    HudInputGuard::SyncInteractivePointerEvents(
        m_impl->view->Document(), {".inv-pill", ".inv-title", ".inv-close-btn"}, pointerBlocked);

    std::vector<InvasionTrackerEntry> snapshot;
    unsigned long long rev = 0;
    {
        std::lock_guard<std::mutex> lock(g_invMutex);
        rev = g_invRevision;
        if (rev != m_lastRevision)
            snapshot = g_invEntries;
    }

    if (rev != m_lastRevision)
    {
        m_lastRevision = rev;
        int aliveCount = 0;
        for (const auto& e : snapshot)
        {
            if (e.alive)
                ++aliveCount;
        }
        char pillBuf[40];
        if (aliveCount > 0)
            std::snprintf(pillBuf, sizeof(pillBuf), "BOSS LIVE (%d)", aliveCount);
        else
            std::snprintf(pillBuf, sizeof(pillBuf), "GOLDEN / BOSS");

        SyncField(m_impl->view->Binder(), &InvasionTrackerRmlModel::anyAlive, "any_alive", aliveCount > 0);
        SyncField(m_impl->view->Binder(), &InvasionTrackerRmlModel::pillText, "pill_text", Rml::String(pillBuf));
        m_impl->view->Binder().GetModel().entries = std::move(snapshot);
        m_impl->view->Binder().MarkDirty("entries");
    }
}
} // namespace VeyloraModules
// clang-format on
