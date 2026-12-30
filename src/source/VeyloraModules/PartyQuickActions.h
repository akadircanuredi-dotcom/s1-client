#pragma once

#include "Core/Utilities/StringUtils.h"
#include "Engine/Object/ZzzCharacter.h"
#include "Network/Server/WSclient.h"

namespace VeyloraModules
{
// Sends a server chat command (e.g. /partysearch, /setparty) from UI menu actions.
inline void SendPartyQuickCommand(const wchar_t* cmd)
{
    if (cmd == nullptr || Hero == nullptr || SocketClient == nullptr)
        return;

    if (auto* gameServer = SocketClient->ToGameServer(); gameServer != nullptr)
        gameServer->SendPublicChatMessage(MU_C16(Hero->ID), MU_C16(cmd));
}
} // namespace VeyloraModules
