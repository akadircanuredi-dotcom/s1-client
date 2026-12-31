#pragma once

#include <cstdint>

class CHARACTER;

namespace VeyloraModules
{
// Handles 0xC2 .. 0xFA 0x17 packets containing overhead VIP tier, online-time title tier & aura tier per character Key.
void OnOverheadInfoPacket(const BYTE* data, int size);

// Periodically requests 0xFA 0x16 from OpenMU while in the main game scene.
void TickOverheadInfoRequests();

// Draws the centered VIP winged shield emblem (Silver/Gold) and colored online-time title above a character's name.
void RenderOverheadBadgeAndTitle(const CHARACTER* owner, int centerX, int topY);

// Always draws VIP winged shield badges and online-time titles above all visible players on screen.
void RenderAllOverheadBadgesAndTitles();

// Computes the smooth ~4.5s cycling Wing/Dark Horse aura RGB for a character key (returns false when tier == 0).
bool GetCharacterAuraColor(std::uint16_t key, float outRgb[3]);

// Same as above, resolving the owning player character from a mount/part owner OBJECT*.
bool GetCharacterAuraColorByOwner(const OBJECT* ownerObj, float outRgb[3]);
} // namespace VeyloraModules
