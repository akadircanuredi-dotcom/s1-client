# VeyloraGuard (MuMain Client)

Client-side anti-cheat, integrity, hardware fingerprinting, and transport encryption module for Veylora MU Season 1.

## Folder Structure

- `src/source/VeyloraGuard/`
  - `VeyloraGuard.h` / `VeyloraGuard.cpp` — Main client guard lifecycle, launcher token check, 5-signal HWID (`0xFA 0x04`), HMAC-SHA256 heartbeat (`0xFA 0x05`), server-pushed signature DB (`0xFA 0x06/0x07`), memory/thread/hook/RDTSC/VM checks.
  - `VeyloraSha256.h` — Header-only SHA-256 & HMAC-SHA256 implementation.
  - `VeyloraSignatures.h` — Static fallback cheat signature definitions.
- `ClientLibrary/VeyloraGuard/`
  - `VeyloraX25519.cs` — X25519 key agreement for VLP1 transport encryption.
  - `VeyloraClientPacketCryptoSession.cs` — VLP1 X25519 + HKDF-SHA256 + AES-256-GCM session state.
  - `VeyloraClientPacketEncryptor.cs` / `VeyloraClientPacketDecryptor.cs` — Pipelined packet encryption/decryption.
- `cmake/WriteVeyloraGuardKey.cmake` — Generates `${CMAKE_BINARY_DIR}/Generated/VeyloraGuardKey.h` from `VEYLORA_GUARD_KEY` at build time.

## Core MuMain Hook Points

- `src/source/App/Platform/Windows/Winmain.cpp` — Calls `VeyloraGuard::Initialize()` on startup and `VeyloraGuard::Shutdown()` on teardown.
- `src/source/Scenes/SceneManager.cpp` — Calls `VeyloraGuard::Tick()` each frame.
- `src/source/UI/Windows/LoginWin.cpp` & `src/source/Network/Reconnect/ReconnectManager.cpp` — Calls `VeyloraGuard::BuildLoginSerial()` for login serial binding.
- `src/source/Network/Server/WSclient.cpp` — Routes `0xFA` C1/C2 guard packets (`OnServerNoncePacket`, `OnServerSignaturePacket`).
- `src/source/Dotnet/Connection.{h,cpp}` & `ClientLibrary/ConnectionManager.cs` — Registers guard key (`ConnectionManager_SetGuardKey`) and wires VLP1 transport crypto.
- `src/source/Core/Platform/Quit.{h,cpp}` — `ShowNativeWarningAndQuit()` for topmost native `MessageBoxW` alerts.
