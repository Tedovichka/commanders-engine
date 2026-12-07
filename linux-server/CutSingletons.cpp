// The singletons of what the Linux server cuts out of its build: the shell, the input methods, the
// lockstep network and its screen of disconnections, the game infos of the skirmish and challenge
// menus. They stay empty, as the code that uses them allows: the Windows server runs without a
// network and without these menus too.
#include "PreRTS.h"

#include "Common/CRCDebug.h"
#include "GameClient/DisconnectMenu.h"
#include "GameClient/IMEManager.h"
#include "GameClient/Shell.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/NetworkDefs.h"
#include "GameNetwork/LobbyFrontend.h"

Shell *TheShell = nullptr;
IMEManagerInterface *TheIMEManager = nullptr;
NetworkInterface *TheNetwork = nullptr;
DisconnectMenu *TheDisconnectMenu = nullptr;
SkirmishGameInfo *TheSkirmishGameInfo = nullptr;
SkirmishGameInfo *TheChallengeGameInfo = nullptr;

// The interval of the checks of the network, with the value of Network.cpp, which GameInfo takes.
Int NET_CRC_INTERVAL = 100;

// The window of the lobby, which only a client has: the client code of the server asks for it and finds none.
Bool LobbyFrontend::isActive()
{
	return FALSE;
}

void LobbyFrontend::showWaiting(const AsciiString&)
{
}
