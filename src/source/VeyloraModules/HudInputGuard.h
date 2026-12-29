#pragma once

#include "Core/Globals/InterfaceList.h"
#include "UI/Core/WindowManager.h"
#include "UI/Core/WindowSystem.h"
#include "UI/Inventory/InventoryCtrl.h"
#include "UI/RmlBridge/RmlPointer.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Event.h>

#include <initializer_list>

namespace VeyloraModules::HudInputGuard
{
inline constexpr float kRadarHudDepth = 1.1f;
inline constexpr float kEventScheduleHudDepth = 1.15f;
inline constexpr float kInvasionTrackerHudDepth = 1.16f;

inline bool IsLeftMouseEvent(const Rml::Event& event)
{
    return event.GetParameter<int>("button", 0) == 0;
}

inline Rml::Vector2f EventMousePoint(const Rml::Event& event, float fallbackX, float fallbackY)
{
    return {event.GetParameter<float>("mouse_x", fallbackX), event.GetParameter<float>("mouse_y", fallbackY)};
}

// True when a background HUD widget at `hudLayerDepth` must not accept pointer interaction at
// `point`: either an item is currently held on the cursor (e.g. equipping/unequipping wings) or a
// higher-depth visible window panel (including pointer-events:none native item panels such as
// CMyInventory, CInventoryExtension, CStorageInventory, CNPCShop, CMixInventory, CTrade, etc.)
// covers `point`.
inline bool IsPointBlockedForBackgroundHud(Rml::Vector2f point, float hudLayerDepth)
{
    if (mu::ui::window::CInventoryCtrl::GetPickedItem() != nullptr)
        return true;

    if (g_pNewUISystem == nullptr)
        return false;

    mu::ui::window::CManager* mgr = g_pNewUISystem->GetNewUIManager();
    if (mgr == nullptr)
        return false;

    for (DWORD id = static_cast<DWORD>(mu::ui::window::INTERFACE_BEGIN) + 1;
         id < static_cast<DWORD>(mu::ui::window::INTERFACE_END); ++id)
    {
        if (id == static_cast<DWORD>(mu::ui::window::INTERFACE_MINI_MAP))
            continue;

        mu::ui::window::CObject* window = mgr->FindUIObj(id);
        if (window == nullptr || !window->IsVisible() || window->GetLayerDepth() <= hudLayerDepth)
            continue;

        Rml::ElementDocument* doc = window->GetPlacedDocument();
        if (doc == nullptr || !doc->IsVisible())
            continue;

        Rml::Element* root = doc->GetElementById(window->PlacedRootId());
        if (root != nullptr && UI::RmlBridge::IsPointWithin(root, point))
            return true;
    }

    return false;
}

// Toggles inline `pointer-events: none` on a background HUD's interactive elements while blocked so
// RmlUi hit-testing does not intercept hover/mousedown behind open native panels (preserving
// Winmain's RecordPressEdge/HandleMouseButton propagation for fast clicks on equipment slots).
inline void SyncInteractivePointerEvents(Rml::ElementDocument* doc,
                                         std::initializer_list<const char*> selectors,
                                         bool blocked)
{
    if (doc == nullptr)
        return;

    for (const char* selector : selectors)
    {
        Rml::ElementList elements;
        doc->QuerySelectorAll(elements, selector);
        for (Rml::Element* el : elements)
        {
            if (el == nullptr)
                continue;
            const bool hasLocalOverride = el->HasAttribute("data-hud-blocked");
            if (blocked)
            {
                if (!hasLocalOverride)
                {
                    el->SetAttribute("data-hud-blocked", "1");
                    el->SetProperty("pointer-events", "none");
                }
            }
            else if (hasLocalOverride)
            {
                el->RemoveAttribute("data-hud-blocked");
                el->RemoveProperty("pointer-events");
            }
        }
    }
}
} // namespace VeyloraModules::HudInputGuard
