# Veylora Season 1 — MuMain Custom Changes Inventory

Branch: `veylora-modularize` (forked from `main` `5815d2efc`, `s1-client` snapshot `8954e4beb` + cherry-picked upstream updates up to `4dd0e0ee4`).  
Purpose: Every Veylora custom module and inline customization is clearly isolated or tagged with `// [VEYLORA-CUSTOM START: ...]` / `// [VEYLORA-CUSTOM END]` (or `// [VEYLORA-CUSTOM: ...]`) so future upstream syncs preserve 100% of custom behavior.

---

## 1. Dedicated Veylora Modules (Already Modular)

| Module Path | Purpose |
|---|---|
| `src/source/VeyloraGuard/` (`VeyloraGuard.{h,cpp}`, `VeyloraSha256.h`, `VeyloraSignatures.h`) | Launcher enforcement, HMAC-SHA256 heartbeat, SHA-256 runtime digest, anti-debug/injection, DACL hardening, C/F/R signatures |
| `src/source/VeyloraModules/RadarMiniMap.{h,cpp}` | Round draggable corner radar minimap + click-to-navigate |
| `src/source/VeyloraModules/EventScheduleHud.{h,cpp}` | Draggable collapsible `EVENT TIME` HUD |
| `src/source/VeyloraModules/InvasionTrackerHud.{h,cpp}` | Draggable collapsible `BOSS LIVE` tracker fed by `[INV_SYNC]` |
| `src/source/VeyloraModules/FpsHud.{h,cpp}` | Minimal transparent `EXP/m/s` HUD |
| `src/source/UI/HUD/VeyloraMiniMapSpots.h` | 613 monster spawn spot coordinates for TAB minimap red dots |
| `src/source/UI/Combat/VeyloraMonsterStatsTable.h` | Synced Golden / Boss HP table (incl. Golden +4/+5 150M/200M) |

---

## 2. Tagged Core `src/source/` Customizations

- `src/source/App/Platform/Windows/Winmain.cpp` `[CONFLICT]` — Early launcher guard check & Season 1 Classic window title.
- `src/source/Data/GameConfig/GameConfigConstants.h` `[CONFLICT]` — Default RmlUi theme `legacy`.
- `src/source/Data/GameConfig/GameConfig.{h,cpp}` `[CONFLICT]` — Preserves `HidePlus15Effect` from `8954e4beb` and upstream settings.
- `src/source/Network/Server/WSclient.cpp` `[CONFLICT]` — `EnsureGuardKeyPushed`, `ResetEquipmentItemLock`, `[INV_SYNC]` notice dispatch, `0xFA` VeyloraGuard nonce/signature packets.
- `src/source/Network/Server/WSclient.h` — `bFollowPartyMember` bit (index 33, bit 4).
- `src/source/UI/HUD/MiniMap.{h,cpp}` `[CONFLICT]` — `RadarMiniMap`, `EventScheduleHud`, `InvasionTrackerHud`, `NavigateToTile`, red spot marker rendering.
- `src/source/UI/HUD/MiniMapRmlModel.h` — `MiniMapMarkerEntry::spot` field.
- `src/source/UI/HUD/ChatInputBox.cpp` — Keep chat log frame open in `classic` theme.
- `src/source/UI/HUD/ChatLogWindow.{h,cpp}` `[CONFLICT]` — Clickable `[ItemTag]` link support from `8954e4beb`.
- `src/source/UI/Party/PartyListWindow.cpp` — Hide party list while MU Helper (`Z`) is open; green buff icon for Greater Defense/Damage.
- `src/source/UI/RmlBridge/RmlStackingOrder.cpp` — Layer order for Veylora HUDs and raised X-Shop / buy dialogs.
- `src/source/MUHelper/MuHelper.cpp` — `Follow Party Leader` regrouping & Bug #31 unchecked `Original Position` anchor fix.
- `src/source/MUHelper/MuHelperData.{h,cpp}` — Serialize/deserialize `bFollowPartyMember`.
- `src/source/UI/MuHelper/MuHelperConfigWindow.{h,cpp}` — `follow_party` toggle binding & label.
- `src/source/UI/Dialogs/JewelBankWindow.cpp` — 3-page VIP Jewel Bank (P1/P2/P3, BC +4..+7, DS +3..+6, Uniria), auto-deposit sync, S1 item filter.
- `src/source/GameLogic/Buffs/BuffShownBonuses.cpp` — Include `greaterDefenseBonus` in C-panel Defense.
- `src/source/GameLogic/Combat/SkillCast.cpp` — Elf auto-drink mana potion at `<=35%` or `<=iMana+15`.
- `src/source/UI/Inventory/InventoryActionController.cpp` — Disabled accidental right-click item drop; 32-bit safe fruit stat array.
- `src/source/Engine/Object/ZzzInventory.cpp` — `EquipmentItem` move lock timeout; 32-bit hero stats; hide DS7/BC8/CC7 Master Level line.
- `src/source/UI/Windows/LoginWin.cpp` — `VeyloraGuard` include path.

---

## 3. Custom Data / UI Files (Preserved Untouched During Upstream Sync)

- `src/bin/Data/Mix/MixRecipes.json` — S1 `+10..+13` mix rates (`70/65/60/55%` base, `80/75/70/65%` max).
- `src/bin/Data/Items/Group12_Wing.json` — S1 wing data.
- `src/bin/Data/Buffs/Buffs.json` — S1 buff definitions.
- `src/bin/Data/InGameShopScript/` — Removed Vault Expansion (Bug #11).
- `src/bin/Data/Interface/RmlUi/{radar_minimap,event_schedule_hud,invasion_tracker_hud}.rml` & theme `.rcss` — Veylora HUD documents.
- `src/bin/Data/Interface/RmlUi/mu_helper_config.rml` & `themes/modern/mu_helper_config.rml` — `Follow Party Leader` checkbox.
- `src/bin/Data/Interface/RmlUi/jewel_bank.rml` & `.rcss` — 3-page Jewel Bank layout.
- `src/bin/Data/Interface/RmlUi/themes/classic/chat_log.rcss` — Anchor chat log above input box (Bug #33).

---

## 4. Upstream Sync Policy (`4dd0e0ee4` → `origin/main` `73b08b3d6`)

- **Included (3-way merge):** `src/source/`, `src/MuEditor/`, `src/CMakeLists.txt` (preserving `VeyloraGuardKeyHeader`), `cmake/`, `tests/`, `docs/`, `src/bin/Data/Effects/*.json` (incl. `Cues.json`), `src/bin/Data/Interface/RmlUi/**`, `src/bin/Data/Items/Models/*.json`, `src/bin/Data/Maps/Files/*.json`, `src/bin/Data/Monsters/*.json`.
- **Intentionally excluded:** `PR #1421` (`7b31ff41f`) 20,470 binary asset conversions (`.ozj`/`.ozt`/`.bmd` → `.jpg`/`.png`). Existing `.ozj`/`.ozt` files remain fully supported by `3c0342e68` + `8a9ca8fe2`.
