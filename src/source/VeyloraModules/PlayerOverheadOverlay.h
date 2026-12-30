#pragma once

#include <cstdint>

class CHARACTER;

namespace VeyloraModules
{
// Handles 0xC2 .. 0xFA 0x17 packets containing overhead VIP tier & online-time title tier per character Key.
void OnOverheadInfoPacket(const BYTE* data, int size);

// Periodically requests 0xFA 0x16 from OpenMU while in the main game scene.
void TickOverheadInfoRequests();

// Draws the centered VIP winged shield emblem (Silver/Gold) and colored online-time title above a character's name.
void RenderOverheadBadgeAndTitle(const CHARACTER* owner, int centerX, int topY);

// Always draws VIP winged shield badges and online-time titles above all visible players on screen.
void RenderAllOverheadBadgesAndTitles();
} // namespace VeyloraModules
