# Veylora Custom Changes (MuMain)

This repository keeps custom Veylora MU additions modular and clearly marked so upstream `MuMain` updates can be merged cleanly.

- **Standalone modules:** `src/source/VeyloraGuard/`, `src/source/VeyloraModules/`, `ClientLibrary/VeyloraGuard/`, `cmake/WriteVeyloraGuardKey.cmake`.
- **Modified stock files:** Every edit in `src/source/`, `ClientLibrary/ConnectionManager.cs`, and `src/CMakeLists.txt` is wrapped in `// [VEYLORA-CUSTOM START: ...] / // [VEYLORA-CUSTOM END]` (or `#` in CMake).
- **Security note:** No signing secrets are stored in this repository. Session keys are injected at build time via `VEYLORA_GUARD_KEY`, and launch tickets are signed strictly server-side (`Launch Ticket v3`).
- **Excluded upstream assets:** Existing `.ozj`/`.ozt` assets are intentionally kept instead of converting to `.jpg`/`.png` to avoid unnecessary large client patches.
