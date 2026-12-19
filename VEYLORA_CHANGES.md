# Veylora MU Client Özelleştirmeleri ve Güncelleme Rehberi

> [!CAUTION]
> **ÖNEMLİ UYARI:** Upstream `sven-n/MuMain` reposundan güncelleme çekerken veya yeni `Main.exe` derlemesini Patch CDN'e (`/home/veyloramu/htdocs/veyloramu.com/patch/`) atarken **ASLA `Data/` klasörünün üzerine topluca yazmayın**. Özel kanatlarımız (Wings), harita yamalarımız, X-Shop scripti ve option JSON dosyaları yalnızca Patch CDN tarafındaki `Data/` klasöründe tutulmaktadır.

---

## 1. Kaynak Kodda (`Main.exe` / CI) Değiştirilen Dosyalar
Bu dosyalar bu private repoda (`hellonullen/veylora-client`, `main` dalı) commitli durumdadır:

| Dosya | Yapılan Değişiklik |
|---|---|
| `src/source/UI/HUD/HotKey.cpp` (satır ~286) | Loren Deep haritasında Castle Siege savaşı dışındayken `Tab` tuşuyla normal mini-map açılmasını sağlar (`InBattleCastle() && battleCastle::IsBattleCastleStart()`). |
| `src/source/MUHelper/MuHelper.cpp` & `src/source/GameLogic/Automation/{Skill,Attack,Pickup,Movement}.cpp` | MU Helper `Start()`'ta eski hedefleri temizler; `ComputeDistanceByRange` `√2` şişirmesini kaldırır; `AddTarget`/`GetNearestAttackingTarget`/`IsWithinHuntingRange` ve `Regroup()`'u `m_posOriginal` menziline kilitler; `CheckWall` + yol sınırı ile duvar arkasına dolanmayı engeller; `WalkTo` için `ArrivalTolerance` geri dönüş yedeği ekler. |
| `src/source/GameLogic/Automation/AttackSkillRotation.cpp` (`IsAutomaticSlot`) | MU Helper Activation Skill 1 ve 2 (`slot == 1, 2`) yalnızca `Delay` veya `Con` tiklerinden biri işaretli ve tetiklendiğinde kullanılır; tik işaretli değilse otomatik rotasyona sokulmaz. |
| `src/source/GameLogic/Items/MixMgr.cpp` (`EvaluateMixItems`) | 380 PvP (pembe opsiyon) Chaos Machine kontrolünü `RequireLevel >= 380` yanında `ItemAddOptioninfo` üzerinden de tanır; böylece eşyaların Level şartı kaldırılsa bile 380 PvP opsiyon basımı çalışır. |
| `src/source/Core/Utilities/VeyloraGuard.{h,cpp}` + `LoginWin.cpp` / `ReconnectManager.cpp` / `Winmain.cpp` / `SceneManager.cpp` | Gömülü VeyloraGuard koruma modülü: donanım HWID parmak izi (Login Serial), 20 sn periyodik imzalı ChecksumResponse heartbeat, kritik `Data/` dosya bütünlük kontrolü, debugger/Cheat Engine/WPE/MU Proxy taraması ve `GetTickCount64` vs sistem saati hız hilesi tespiti. |
| `src/source/App/Platform/Windows/Winmain.cpp` | `MUHELPER_TIMER` `250 ms → 50 ms` yapıldı (hit-stagger sonrası kesintisiz hızlı saldırı). |
| `src/source/UI/Inventory/InventoryActionController.cpp` | Envanterde tekli veya paketli (`+10/+20/+30`) taşlara **`Ctrl + Sağ Tık`** yapıldığında otomatik `/jdeposit <key> <qty>` gönderir (`IsRepeat(VK_CONTROL)`). |
| `src/source/UI/Diagnostics/DiagnosticsOverlay.{h,cpp}` & `GameConfig` | Sağ alt **FPS + EXP** HUD'u: tıklanabilir FPS limiti (`60/120/144/UNL`) + EXP penceresi (`EXP/s..EXP/h`), sol tıkla sürüklenebilir pozisyon (`IsRepeat(VK_LBUTTON) \|\| IsPress(VK_LBUTTON)`, `[UI] FpsHudPosX/Y`). |
| `src/source/UI/Dialogs/JewelBankWindow.{h,cpp}`, `RmlStackingOrder.cpp`, `jewel_bank.{rml,rcss}` | **`[J]` Jewel Bank** RmlUi penceresi (Chat komutları `Shift+J`), Sayfa 1+2 + `Auto: ON/OFF` + `4.2f` katman derinliği (arkadaki yazılar taşmaz). |
| `src/source/UI/HUD/MiniMap.{h,cpp}`, `MiniMapLayout.{h,cpp}`, `mini_map.{rml,rcss}` | **`Tab` Mini-Map** zoom (`%50..%200` / tekerlek) + haritaya tıklayarak otomatik yürüme (`WalkTo`). |
| `src/source/UI/Character/NameWindow.cpp` & `src/source/UI/Combat/VeyloraMonsterStatsTable.h` | Canavar üzerine gelince **`[Lv.<N>] Ad`** ve canlı **`HP: cur / max (%)`** gösterimi. |
| `scripts/ci_build_plan.py` | Private repo (`hellonullen/veylora-client`) üzerinde de `workflow_dispatch` ile Windows `Main.exe` release artifact'ının üretilmesini sağlar. |
| `VEYLORA_CHANGES.md` | Tüm client ve `Data/` özelleştirmelerini takip eden bu doküman. |

---

## 2. Patch CDN (`Data/`) Özelleştirmeleri — Üzerine Yazılmayacaklar!
Bu dosyalar `Main.exe` GitHub Actions (`no-data` artifact) dışında, doğrudan `/home/veyloramu/htdocs/veyloramu.com/patch/Data/` altında tutulur (ve `MuMain` CTest snapshot testleri bozulmaması için `Option.json`/`Wings.json` git reposuna konmaz):

- **Özel Kanatlar / 3D Modeller / Dokular (`Data/Item/`, `Data/Player/`, vb.):**
  - Sunucuya özel eklenen tüm 4. seviye, 5. seviye ve özel seri kanat görselleri/modelleri (`Data/` içinde).
- **`Data/Items/Options/Option.json` & `Data/Items/Options/Wings.json`:**
  - `+28` / `%7` Jewel of Life (7 kademe) iyileşme ve ek seçenek gösterimi desteği.
- **`Data/InGameShopScript/512.2012.084/IBSPackage.txt`:**
  - X-Shop içinde yalnızca çalışan 22 paketi listeleyen filtrelenmiş script (bozuk paketler ve Summoner/RF Card kaldırıldı).
- **`Data/World31/mini_map.OZT`:**
  - Loren Deep için `Tab` mini-map dosyası.
- **`Data/World7/EncTerrain7.att` & `Data/World7/mini_map.OZT`:**
  - Arena 11 kabininin gerçek 3D kapı direkleri (`type=9`) arasından giriş kapılarının açılmış haritası (tel çitler `type=10` kapalı, sunucu `GameMapDefinition.TerrainData` ile 0-fark senkron) ve doğru `X <-> Y` ekseninde üretilmiş Arena `Tab` mini-map'i.

---

## 3. Upstream (`sven-n/MuMain`) Güncellemesi Nasıl Güvenle Çekilir?
1. Yeni güncellemeyi upstream'den çekip **merge** edin (dosyaları ezmeden):
   ```bash
   cd /games/mu-online/mumain-src
   git fetch upstream
   git merge upstream/main
   ```
2. Eğer `HotKey.cpp`, `MuHelper.cpp` veya `ci_build_plan.py` içinde çakışma çıkarsa yukarıdaki özelleştirmelerimizi koruyarak çözün.
3. GitHub Actions'tan (`workflow_dispatch` veya `main` push) yeni build alıp **yalnızca `Main.exe` (ve gerekirse `MUnique.Client.Library.dll`)** dosyalarını çıkarın, `/home/veyloramu/htdocs/veyloramu.com/patch/` üzerine kopyalayın (**ASLA `Data/` klasörünün üzerine topluca yazmayın** — `Group12_Wing.json` içindeki `200..216` özel kanatlarımız sadece patch CDN'dedir; upstream yeni bir `Maps.json` / `Sphere` eklerse sadece ilgili yeni satırları/dosyaları seçerek ekleyin) ve `/games/mu-online/update-patch.sh` çalıştırın.

---

## 3.1. CI & Geliştirme Kuralları (Zorunlu Kontrol Listesi)
- **Format (`clang-format 21.1.8`):** Push öncesinde mutlaka `PATH="/usr/local/bin:$PATH" bash scripts/check_format.sh <base_sha>` çalıştırın; Quality Gates aksi halde Windows build'i iptal eder.
- **Ham `GetAsyncKeyState` YASAĞI (`no_raw_getasynckeystate`):** CTest statik analizi `GetAsyncKeyState(...)` kullanımını reddeder. Klavye/fare durumu için mutlaka `mu::ui::window::IsRepeat(...)` / `IsPress(...)` kullanın.
- **`cppcheck` & `no_legacy_text_measurement`:** Yeni kodlarda null kontrolü yapın, kullanılmayan değişken bırakmayın.
- **Son Upstream Merge (`d1c320438`):** `Mutizens/MuMain` (`31f9f752e`) 64 commit'i `HoldForServer`, `RequestRepair`, `Maps.json`, `Sphere 4/5` ile birleştirildi. Yeni build çıkınca `Data/Maps/Maps.json`, `Data/Maps/Files/Shared.json` ve `Group12_Wing.json` içine yalnızca `Sphere (4)` (`73`) / `(5)` (`74`) kayıtları CDN'e eklenecek (17 özel kanat korunarak).

---

## 4. Planlanan / Tamamlanan Sonraki Client İşlemleri (Not)
- **[Tamamlandı] MU Helper Skill Slotu Koşulları (`AttackSkillRotation.cpp`):** Activation Skill 1 ve 2 (`slot == 1, 2`) yanındaki `Delay` veya `Con` kutucuğu işaretli olmadıkça otomatik rotasyona girmeyecek şekilde düzeltildi.

- **`[J]` Jewels Bank System (`JewelBankWindow` / `jewel_bank.rml`)**: Added docked RmlUi Jewels Bank panel (`INTERFACE_JEWEL_BANK`) opening alongside Inventory on `[J]` (Chat Commands moved to `Shift+J`), displaying `Money (kk)` + Page 1 (10 jewels) and Page 2 (Imp, Guardian Angel, Box of Luck, Firecracker, Heart of Love, Silver/Gold Medal, Lucky Coin, Rena, Sign of Lord) with `[+]`/`[-]`/`Deposit All`/`x1/x10/x25`/`Auto: ON|OFF` (`/jbank auto on|off`) controls synced silently via `[JBANK_SYNC]` notices in `WSclient.cpp`.
- **Bottom-Right FPS + EXP Rate HUD (`DiagnosticsOverlay` / `diagnostics.rml` / `RmlThemedView.cpp`)**: Moved `diagnostics.rml` to the interactive UI context (`GetContext()`) with `pointer-events: auto` on `.fps-row` and `.exp-meter` and symmetric flex alignment; clicking `FPS` cycles `60 -> 120 -> 144 -> Unlimited`, clicking `EXP` cycles `EXP/s -> EXP/m -> EXP/5m -> EXP/15m -> EXP/h`.
- **Jewels Bank Polish (`RmlStackingOrder.cpp` / `jewel_bank.rcss`)**: Registered `jewel_bank.rml` at depth `4.2f` (matching `my_inventory.rml`) so ground item labels and monster HP bars no longer bleed through the window; adjusted `.jb-count` `right: 47px` for clean spacing beside `[+]`.
- **#38 Draggable FPS/EXP HUD (`DiagnosticsOverlay.cpp` / `GameConfig`)**: Added left-button drag support (>5px threshold) on `#summary` while preserving click-to-cycle on FPS/EXP; persists coordinates in `[UI] FpsHudPosX/FpsHudPosY`.
- **#37 Monster Hover Level & HP (`NameWindow.cpp` / `VeyloraMonsterStatsTable.h`)**: Displays `[Lv.<N>] <Name>` and `HP: <cur> / <max> (<pct>%)` for all monsters using live OpenMU `MonsterDefinition` stats + server `HealthStatus`.
- **#41 Tab Mini-Map Zoom `+/-` & Click-to-Walk Navigator (`MiniMap.cpp` / `MiniMapLayout.cpp` / `mini_map.rml`)**: Added `50%..200%` zoom buttons + mouse wheel support and click-to-walk map navigation with target pin & cancel badge powered by `GameLogic::Automation::WalkTo`.
