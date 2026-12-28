// CameraUtility.cpp - Camera movement and positioning utilities
// Extracted from ZzzScene.cpp as part of scene refactoring

#include "stdafx.h"
#include "Core/Input/KeyBindings.h"
#include "CameraUtility.h"
#include "CameraManager.h"
#include "Camera/CameraMove.h"
#include "Render/Terrain/ZzzLodTerrain.h"
// [VEYLORA-CUSTOM START: Veylora modification]
#include "Scenes/SceneCore.h"
#include "UI/Core/WindowSystem.h"
// [VEYLORA-CUSTOM END]

// External variable declarations
extern short g_shCameraLevel;
extern float g_fSpecialHeight;

/**
 * @brief Handles the camera keys (next camera mode, reset view, zoom lock; F9, F11 and F10 by default).
 *
 * Lives at this layer so the keys work the same regardless of which camera is active.
 */
static void HandleCameraHotkeys()
{
    if (Core::Input::IsActionPressed(Core::Input::KeyAction::CameraNextMode))
    // [VEYLORA-CUSTOM START: Veylora modification]
    {
        CameraManager::Instance().CycleToNextMode();
        const bool isOrbital = CameraManager::Instance().GetCurrentMode() == CameraMode::Orbital;
        CameraManager::Instance().SetZoomLocked(!isOrbital);
        if (SceneFlag == MAIN_SCENE && g_pSystemLogBox != nullptr)
        {
            g_pSystemLogBox->AddText(
                isOrbital ? L"[Camera] 3D Camera & Zoom ON (Middle-Click = Rotate, Wheel = Zoom, F9 = OFF, F11 = Reset)"
                          : L"[Camera] 3D Camera & Zoom OFF (Default Camera)",
                mu::ui::window::TYPE_SYSTEM_MESSAGE);
        }
    }
    if (Core::Input::IsActionPressed(Core::Input::KeyAction::CameraResetView))
    {
        CameraManager::Instance().ResetActiveView();
        if (SceneFlag == MAIN_SCENE && g_pSystemLogBox != nullptr)
        {
            g_pSystemLogBox->AddText(L"[Camera] View reset.", mu::ui::window::TYPE_SYSTEM_MESSAGE);
        }
    }
    if (Core::Input::IsActionPressed(Core::Input::KeyAction::CameraZoomLock))
    {
        CameraManager::Instance().ToggleZoomLock();
    }
    // [VEYLORA-CUSTOM END]
}

/**
 * @brief Main camera controller - delegates to CameraManager
 * @return True if camera is locked
 */
bool MoveMainCamera()
{
    HandleCameraHotkeys();

    // Update active camera through manager
    bool result = CameraManager::Instance().Update();

    // Cache active camera pointer for TestFrustrum shim
    CacheActiveFrustum();

    return result;
}
