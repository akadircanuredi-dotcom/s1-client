#pragma once

#include <cstdint>

class VeyloraGuard
{
public:
    static bool EnsureLaunchedViaLauncherEarly();
    static void EnsureGuardKeyPushed();
    static void Initialize();
    static void Shutdown();
    static void Tick();
    static void BuildLoginSerial(BYTE outSerial[16]);
    static uint32_t ComputeHeartbeatToken();
    static void OnServerNoncePacket(const BYTE* data, int32_t size);
    static void OnServerSignaturePacket(const BYTE* data, int32_t size);
};
