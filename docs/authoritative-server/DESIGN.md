# An authoritative server for Generals / Zero Hour

Branch `feature/authoritative-server`. This document describes the goal, the architecture, what is already done, and the plan for the remaining stages, with references to the code.

## Goal

Players connect to a server, not to each other. The server runs the game itself and solves two problems.

1. **Forbidden actions.** The server does not execute commands that an honest client could not have sent. Example: evacuating a tunnel network through a tunnel that is still under construction.
2. **Fog of war.** Each player receives only what they see. A map hack becomes useless, because the client's memory holds no hidden units.

The second problem cannot be solved in the current lockstep scheme. Every client computes the whole simulation and therefore must know the full state. So the clients must stop computing the game and become "puppets" that show the state the server sends.

A side benefit: clients no longer have to match the server bit for bit. The constraints of retail compatibility, VC6 and x87 go away for the online mode.

## Architecture

```
Client A ──commands (reliable)──► ┌────────────────────────────────────────┐ ◄── commands ── Client B
         ◄─visible snapshots────  │ GameLogic 30 Hz, headless              │ ── snapshots ─►
         ◄─visible events───────  │ CommandValidation (logic, stage 1)     │ ── events ──►
                                  │ InterestManager: fog, ghosts           │
                                  │ SnapshotSender for each client         │
                                  └────────────────────────────────────────┘
```

| Stream | Direction | Delivery | Contents |
|---|---|---|---|
| Commands | client → server | reliable, in order | existing `GameMessage`s with arguments |
| Snapshots | server → client | unreliable, UDP | `EntityState` of visible objects, delta to the acknowledged snapshot |
| Events | server → client | reliable | effects, sounds, EVA, radar, messages, filtered by visibility |
| Private | server → owner | reliable, on change | production queue, passengers, cooldowns, money |

A command carries at most `MAX_ARGUMENTS_PER_COMMAND` (2000) arguments: a selection or a group of Ctrl and a number
of 2000 units in one command of about 8 KB. It was 32 until 5 November 2026. A datagram of commands carries those that
fit into `MAX_COMMANDS_DATAGRAM` (9000 bytes), the first always: commands are the one exception to the datagrams of
`MAX_DATAGRAM_PAYLOAD`, and the tunnels of the lobby carry them. The count of a `GameMessage`'s arguments is an `Int`
(it was a byte, which kept 44 of a selection of 300), and the replay writes runs of 255 arguments of one type at most;
the server refuses a command of more than 255 such runs, which no client sends.

A longer selection or group goes in parts: a selection's later parts add to the selection, a group's start with FALSE
and add to the group (`Player::processCreateTeamGameMessage`). The text of a beacon keeps what fits, and no other
longer command leaves the client. The server refuses a longer command but takes its sequence number, so that the
commands after it arrive: one in a packet made the whole packet malformed, and its client repeated it in every packet,
never acknowledged, until no order of the player came through any more (`rejectedTooLarge` of the statistics,
"too large" in the log).

## What is done

| Commit | What | Verification |
|---|---|---|
| `fix(logic): Reject commands for objects under construction or being sold` | Stage 1: checks in `Core/GameEngine/Source/GameLogic/System/GameLogicDispatch.cpp` and `AIGroup::removeAnyObjectsUnderConstructionOrSold` in both trees | Builds with llvm-mingw with `RETAIL_COMPATIBLE_CRC=0`. Not tested in the game |
| `feat(netauthority): Add replication core ...` | The library `Core/Libraries/Source/NetAuthority` and the tests `Tests/Google/Core/Libraries/NetAuthority` | 21 tests, clang 17, C++17 and C++20, strict warnings, UBSan |
| `feat(netauthority): Add the connection layer ...` | Protocol, `GameServer`, `ClientConnection`, `UdpSocket`, `FrameClock` | 35 tests in total, a bad network and real UDP. The library's syntax is checked for i686 and x86_64 Windows with llvm-mingw |
| `feat(server): Run the game on an authoritative server` | The `-authoritativeServer` mode, the `NetAuthorityEngine` adapter, a live command source in `RecorderClass` of both trees | Builds with llvm-mingw for both games, with and without retail compatibility. Not run: no Windows or Wine and no game data |

### Stage 1: the rules of the stage

All rules are under `#if !RETAIL_COMPATIBLE_CRC`, like the existing owner checks. They already work in lockstep: every client rejects such a command the same way, and no server is needed for this.

- Objects under construction and objects being sold are removed from a command's selection. Exception: cancelling construction.
- A special power cannot be used from an object under construction or being sold.
- A unit cannot enter, get repaired at or get healed at an object under construction or being sold. This repeats `ActionManager::canEnterObject`, `canGetRepairedAt`, `canGetHealedAt`.
- Construction is checked for forbidden terrain and for fog the player has never revealed.

Only conditions that cannot change while the command waits for its frame (run-ahead) are repeated. So building in fog that is "scouted, but not visible now" is allowed, although the UI requires a visible area.

Candidates for the next pass: `MSG_DO_ATTACK_OBJECT` on a target the player does not see, capture and hacking through `ActionManager::can*`, a command rate limit.

## Plan for the remaining stages

### Stage 2. Server mode — done, not compiled

Launch:

```bash
generalszh.exe -headless -authoritativeServer server.example.cfg
```

An example config that describes the `gameOptions` string is next to this file: `docs/authoritative-server/server.example.cfg`.

How it works:

- `AuthoritativeServer::run` in `Core/GameEngine/Source/GameNetwork/AuthoritativeServer.cpp` waits for the players, then starts the match through `RecorderClass::startLiveGame`.
- The match runs as the playback of a multiplayer replay without graphics, that is, along the path that CI already checks on every build.
- In playback mode the recorder removes all network commands from the queue before each tick. So the players' commands are fed by `RecorderLiveCommandSource` inside `RecorderClass::updatePlayback`, after this cleanup.
- A disconnected player gets `MSG_SELF_DESTRUCT` with transfer of assets, as in `Network::processDestroyPlayerCommand`.
- After each tick the server collects the state of the objects, computes visibility and sends each slot its snapshot.

What remains in this stage: build it, run it on a real map and check that the same match on the server matches the replay.

The original plan of the stage:

- A new launch mode `-headless -server <port>`. The loop comes from `Core/GameEngine/Source/Common/ReplaySimulation.cpp`, where `TheGameLogic->UPDATE()` already runs without a client.
- Commands from the clients are fed into `TheCommandList` the same way replay playback does it in `RecorderClass` (`Core/GameEngine/Source/Common/Recorder.cpp`).
- The server loads W3D models. The logic reads model bones when firing and when exiting a transport: 31 calls in 18 files, for example `Weapon.cpp` and `TransportContain.cpp`. Headless mode already loads them.
- As a first step the clients can stay on lockstep, and the server can become a permanent packet router. Then stage 1 also works as a filter before forwarding.

### Stage 3. Events — works, tested under Proton on Linux

Done:

- Sounds. On the server, `RecordingAudioManager` in `Core/GameEngineDevice/Include/Win32Device/Common/Win32GameEngine.h` replaces the headless stub and hands every logic sound to the server.
- The server decides who can hear a sound. A sound with a position is heard by those who see the place. A sound addressed to one player goes only to that player. A sound without a position is heard by everyone.
- A player's money goes to that player as a separate event on every change.
- The table "player index on the server → player name" is sent on every connection. The client starts as a skirmish and the server as a replay, and their player order can differ, so the mapping is by name.

Added later:

- `FXList` effects: explosions, muzzle flashes, debris. The server records them through `TheFXListRecorder` and sends them to those who see the place.
- Radar: the server reports whether the player has one, and the client adjusts its counter.
- The scope of a sound comes from the sound's INI restrictions: own player, allies, enemies, everyone.
- Private state of own objects and of the player, see stage 6.

Not done: EVA, on-screen messages. Sounds that the logic plays only to the "local player" are not recorded on the server: the server's local player is an observer.

The original plan of the stage:

The logic calls client subsystems itself:

| Call from GameLogic | Sites |
|---|---|
| `TheAudio->addAudioEvent` | 131 |
| `TheParticleSystemManager->` | 96 |
| `FXList::doFXPos / doFXObj` | 60 |
| `TheRadar->` | 57 |
| `TheEva->` | 36 |
| `TheInGameUI->message / militarySubtitle` | 19 |

There is no need to edit these 400 sites. Headless mode already has stubs: `MilesAudioManagerDummy`, `ParticleSystemManagerDummy`, `RadarDummy`, `GhostObjectManagerDummy`. On the server they are replaced by "recording" versions. These turn a call into a `NetAuthority::GameEventInfo` with a position and a visibility scope, and `shouldReceiveEvent` decides whom to send the event to.

### Stage 4. Visibility adapter — done in `NetAuthorityEngine`, not compiled

The original plan of the stage:

An implementation of `NetAuthority::VisibilityOracle` on top of data the logic already computes for each player:

| Method | Source in the engine |
|---|---|
| `canSeeEntity` | `PartitionData::getShroudedStatus(playerIndex)` in `GameLogic/PartitionManager.h` |
| `canSeeLocation` | `ThePartitionManager->getShroudStatusForPlayer(player, loc) == CELLSHROUD_CLEAR` |
| `areAllies` | `Player::getRelationship` |

Collecting `EntityInfo` from `Object`:

| Field | Source |
|---|---|
| `templateId` | `ThingTemplate::getTemplateID` |
| position, rotation | `Object::getPosition`, `getOrientation` |
| turret | turret angle from the AI module |
| health | `BodyModule`, through `quantizeHealth` |
| model flags | `Drawable::getModelConditionFlags`; the Drawable exists on the server |
| stealth | `OBJECT_STATUS_STEALTHED`, `OBJECT_STATUS_DETECTED` and detector players |
| `isStructure` | `KINDOF_STRUCTURE` |

### Stage 5. Protocol — done in the library and covered by tests

A custom protocol over UDP instead of ENet: a session token in every packet, resending of unacknowledged commands and events, a rate limit, timeouts. There is no encryption yet.

Packet size (protocol version 2). No server packet is larger than ~1.2 KB: this way routers do not
fragment it, and systems with a small UDP limit send it (macOS does not send more than 9216 bytes; because of
this, on the ×4 map the client did not receive the world at all). A snapshot larger than 1100 bytes goes out in
`SNAPSHOT_PART` pieces, and the client reassembles them; losing a piece loses the snapshot, like losing a packet.
A snapshot is limited to 16 KB (`maxSnapshotBytes`): the remaining differences go in the next snapshots, in
rotation, so that nobody waits forever. Differences that an unacknowledged snapshot carried are repeated in
every following snapshot until the client acknowledges one of them, so the client never rolls back. The
`SNAPSHOT_COMPLETE` flag says that the snapshot carried everything; until it is set, the client does not delete
map objects that are still in transit. Events go in up to 8 packets per frame, each with the number of the
oldest event in the server's queue, so a gap can be told apart from dropped events.

Sync check. Every 5 seconds the client compares its world with the server's last view
(missing and extra objects, template, owner, position, health) and sends a `CLIENT_SYNC_REPORT` with
a hash of the view (`hashView`). The server compares the hash with what it sent and writes `SYNC`
lines to `server.cfg.log` with sample objects: what the client has and what the server has.
Every 10 seconds, for each slot: a summary of the reports and the snapshot sizes.

The original plan of the stage:

- Snapshots: `SnapshotSender` and `SnapshotReceiver` are ready. Transport, acknowledgements and encryption are needed. Recommendation: ENet or Valve GameNetworkingSockets.
- Commands: the same `GameMessage` encoding as in `Core/GameEngine/Source/GameNetwork/NetCommandMsg.cpp`. The server takes the player number from the connection, not from the packet.
- Expected peak traffic: ~360 kbit/s per client, ~3 Mbit/s per match of 8 players.

### Stage 6. Puppet client — works, tested under Proton on Linux

Launch; an example config is in `docs/authoritative-server/client.example.cfg`:

```bash
generalszh.exe -authoritativeClient client.cfg
```

How it works:

- `AuthoritativeClient::startGame` parses the same `gameOptions` string as the server into `TheSkirmishGameInfo`. Humans in the slots get service addresses, and the client's own slot becomes the local player with the normal UI. Then the map loads as in a skirmish.
- After the map loads, the client connects to the server. The server waits for players that have already loaded, so loading does not cause a timeout.
- In `GameLogic::update` of both trees the client does not simulate the game. Every frame it:
  - takes the player's commands of the network range from `TheCommandList` and sends them to the server, removing them from the local queue;
  - applies the events and the snapshot;
  - executes local commands;
  - updates `PartitionManager`, on which the fog of own units depends, and deletes objects.
- The local world is brought into exact agreement with the view from the server. Objects not in the view are deleted; missing ones are created with IDs from the server through the counter `GameLogic::setObjectIDCounter`. Own local objects get IDs from `0x40000000`.
- All client objects get `OBJECT_STATUS_NO_COLLISIONS`, because collisions trigger game logic: crushing infantry, picking up crates.
- Position, rotation, owner, health through `setInitialHealth`, veterancy, model flags and public statuses are applied.
- When the server closes the connection, the client leaves the match through `MSG_CLEAR_GAME_DATA`.

Limitations of the first version:

- The server and two clients were tested under Proton on Linux: 30 frames per second, fog, commands, radar.
- A lost connection pauses the game. After 3 seconds of silence the player counts as lost, and the world freezes. After 10 seconds the connection is closed, but the slot waits: the player can rejoin with the same token, and the server sends them everything again. Each player has a waiting allowance for the whole match, `rejoinWindowSeconds`. When it runs out, the player's base blows up, as when leaving. Orders are not executed during the pause. Leaving through the menu counts as surrender and is not waited for: the client sends the server "leaving" three times. A packet of a session that the server has already closed gets `SERVER_DISCONNECT` in reply, with the reason for closing; a packet of a session the server never had gets `DISCONNECT_UNKNOWN_SESSION`. A reply goes out no more than 4 times a second per address and is no larger than the packet itself. A client whose network was gone longer than the timeout learns of it with the first packet, even if the server's goodbye was lost, and does not wait for 20 seconds of silence. A packet of a live session from another address gets no reply while the old address is talking. The page can reconnect the client without leaving the match: `AuthoritativeClient::reconnect` with the config of a new ticket for the same slot, for example when the lobby restarted and the browser's tunnel died with it. The old connection goes away without a goodbye (the server would take a goodbye as leaving the match); the world stands still until the view of the new connection is whole (no longer than 10 seconds), and then catches up. The server sends the new connection the whole state again, as to a rejoining player.
- The server sends each client a snapshot every frame. If no packet comes from the server for 5 seconds, the client
  says so in the game, and after 20 seconds it leaves the match. The lobby watches the match server through
  `server.status.json` (logic rate `logicFramesPerSecond`; `pauseSecondsLeft` is how much remains of
  the longest pause, a wait for a player or an agreed pause): if the process ended without a result or the file was not updated for 30 seconds
  (`StatusTimeoutSeconds`), the match is closed without a result, the players see "the match server crashed",
  and the game in the lobby window leaves the match at once.
- Lobby spectators watch the broadcast through its relay (`Broadcast.h`). The game server sends one stream without fog while the game runs: every frame, the difference to the previous snapshot with the frame's events; every `broadcastKeyframeSeconds`, a full snapshot with the state that is needed at once (player table, result, pause, superweapon timers). The stream goes as the body of one HTTP request `POST /relay/<match>` to the lobby service, over TCP, so nothing is acknowledged or resent. The relay holds the stream back by the spectator delay and serves it to everyone at `GET /relay/<match>/watch/<user>`; a new spectator starts from the last full snapshot released. The game server's work does not depend on the number of spectators: 0.2 ms per frame in 1 vs 1, about 7 KB/s. The spectator client (`watch=` in the config) keeps 3 frames in reserve against network jitter, catches up two frames at a time, and when it falls more than 3 seconds behind, plays the excess at once without sounds and effects. Verification: the world of four spectators, including ones who joined mid-match, matched the server's world by hash at all 53 points.
- Without the lobby, spectators can also connect directly with their own `spectatorN` tokens, to separate slots after the playing ones. They see the whole map without fog with a delay of `spectatorDelaySeconds`, so as not to tip off the players. With the same delay they receive public sounds, effects, beams and the match result. The server rejects spectators' orders. The spectator client starts with `spectator=1` and its own observer slot in `gameOptions` (army template −2), reveals the map for itself and sends no orders.
- The server rewrites the status file `statusFile` once a second: waiting, playing, paused, ended, who is connected, who is defeated. The lobby service reads it.
- Only the server sets the logic rate: its own clock, 30 frames per second. The command that sets the rate in a normal game (`MSG_NEW_GAME`) is a system command, and the server rejects it from players.
- The client draws with no frame cap or up to `maxFps` from the config, and its logic returns to 30 frames per second every frame. The engine's smoothing between logic frames affects only vehicle tilts; unit positions change 30 times a second.

Private state goes only to the owner, every three frames and only on change:

- Object: the production queue with the server's order numbers, the object's completed upgrades, the ready frames of special powers. New orders go out at once; percentage growth no more than five times a second. The client builds the queue through `ProductionUpdate::friend_setReplicatedQueue`, without spending and without side effects, so the cancel button cancels the right order on the server.
- Player: power, rank, experience and general's points, sciences, player upgrades, completed and in progress.
- Airfield: the number of free spots; otherwise the client considers the airfield full. The rally point of a factory and the remaining waypoint path of a unit.
- Dozer or worker: the task it attends to and the target of each of its tasks (build, repair, fortify), protocol 17. The control bar grays the buttons of the structures while the dozer has a building to build (`isTaskPending(DOZER_TASK_BUILD)`), until the building stands or the dozer gets another order; the client's dozer AI does not run and gets them through `DozerAIInterface::friend_setReplicatedTasks`.
- Construction progress, turret angle, the object's container and the "dying" flag go in the common snapshot; everyone who sees the object sees them.
- Passengers of a closed transport, building or tunnel are seen only by the owner and allies. The engine considers an object without a place on the map visible to everyone, so the server checks this itself.
- The client puts a passenger into a container the same way as the server, so the transport panel shows the passengers and unloading.
- A dying object on the client is marked dead and removed from the selection, as the death logic on the server does.
- Laser beams: the ends of a beam live only in the client module `LaserUpdate`, so the server intercepts them through `TheLaserRecorder` and sends them to those who see the start or the end of the beam.
- The server computes the match result. The client receives who is defeated and who won, and shows the same windows as the multiplayer scripts: player defeat, victory, defeat. The timers of these windows end the game.
- The border of the map that the scripts switched to (`MAP_SWITCH_BORDER`) goes to every player when it changes and to one who connects, and through the feed to the spectators: the `MAP_BOUNDARY` event (28). The client loads the first border of the map file and runs no scripts; on a map whose first border is a strip of nothing, as AOD - General & his army Final Remade, the camera stayed in that strip and the screen was black. The client switches as `ScriptActions::doBorderSwitch` does, revealing the map again for a spectator or a defeated player, and looks at the base again when the old border held the camera away from it.
- The client applies the status and the construction progress before health. Otherwise a building under construction with low health catches fire, like a heavily damaged one, and keeps burning forever.
- The client never pauses the game and does not stop in a minimized window. Otherwise it stops answering the server, and after 15 seconds the server considers the player gone. The restart button in the menu is disabled.
- An object upgrade whose own module takes it away as it runs never reaches the client: the owner's list of object upgrades only lacks what that module removed. Before the client takes an upgrade away, it gives the object the upgrade on which a `CommandSetUpgrade` of the object removes it, so that the module runs as it ran on the server (`NetAuthority/UpgradeSync.h`). Without this the GLA Worker kept its fake buildings after the button back to the real ones.

Limitations:

- Object upgrades are seen only by the owner. Another player's vehicle with an upgrade looks as if it had none, unless the upgrade changes model flags.
- Death animations are not replicated: killed objects disappear, and only `FXList` effects remain.
- The client starts as a skirmish, so there is no multiplayer chat or diplomacy. Pause stops only the client's own picture.
- Objects that creation modules spawn on the client live one frame, until the next snapshot.
- Bridges and other special map objects recreated by the client can behave incorrectly.
- The first full snapshot is larger than the MTU and relies on IP fragmentation. There is no encryption; the tokens are in the configs.

The original plan of the stage:

- A GameLogic mode without simulation: `GameLogic::update` does not move the world but applies `SnapshotReceiver::getCreated/getUpdated/getRemoved`.
- Objects are created through `TheThingFactory->newObject` with IDs from the server. ID allocation must learn to accept an external ID: now IDs are issued by `GameLogic::allocateObjectID`.
- The UI keeps reading `Object`: the client code has about 270 calls to `getObject()`. Private data of own objects comes in a separate stream. An option to speed this up: the `Xfer` save serialization, which every module already has.
- The long tail: every place where graphics or the UI read the internal state of modules becomes a new replica field. It cannot be counted in advance.
- Single player and skirmish do not change. For LAN, the host runs the server on their own machine.

### The lobby in the game window — first step done, being tested under Proton on Linux

The lobby client (Avalonia) starts the game with `-lobbyFrontend <port>` and draws its screens without
a window, in memory. The game connects to it over TCP on 127.0.0.1, shows the lobby image instead of the
main menu through the same texture as the videos (`VideoBuffer`), and passes the mouse and keyboard
back. The lobby sends only changed rows, and nothing when idle. A match loads in the same
window on a "start match" message with the path to the client config; after the match the game shows the
lobby again. The protocol is described in `LobbyFrontend.h`, the lobby side in `GameFrontend.cs`.

The menu in a server match: "Options", "Surrender", "Resume". Surrender ends the match at once
without the score screen; the server writes the statistics (score, money, units and buildings) to the status file,
and the lobby shows them on the results screen, for bots too.

"Options" in the menu and the player list button on the panel open lobby pages over the match:
the game asks for a page, the lobby draws it and tells the game to show it until the player comes back
(a button or Esc). The world goes on, and the game gets no keyboard and mouse during this time. The
options page (volume, brightness, scrolling, mouse control) changes the game settings at once, like the game's
menu, and saves them to Options.ini; it is also in the lobby's top bar. The players page takes from the
lobby service every 2 seconds who is in the game, defeated, has left or has lost connection. At startup,
instead of the publisher's splash screen, the window shows "Loading lobby…".

"Units retaliate when attacked" (Retaliation) is a setting that the game logic receives in the message
`MSG_ENABLE_RETALIATION_MODE` from `Player::update` of its own player, and the server's client does not run that: the server
kept the default value. The client sends the setting when the match appears, and again when the player
changes it, as one boolean argument: whose setting it is, the server knows itself. The server accepts this command only in
this form (`EngineCommandPolicy`), and for a build with `RETAIL_COMPATIBLE_CRC`, where the logic also reads the player
number, it adds the number itself (`CreateGameMessage`).

The match menu (Esc and the menu button) is in the lobby too: "Resume", "Options", "Players", "Chat",
"Surrender" with confirmation ("Stop watching" for a spectator); the lobby passes surrender to the game.
Match chat goes through the lobby service: the game's chat keys open the chat page, and a message goes to
everyone or to allies (channel `match:` or `team:`); spectators write only to spectators. The lobby passes
incoming lines to the game, which shows them in the message area in the player's color.

The match loads under the lobby screen: instead of its own loading screen with the players, the game (in the lobby window)
takes `LobbyLoadScreen`, which draws nothing and, while the map loads, serves the connection to the
lobby and sends it the percentage (message 11). The lobby keeps its own "Match starting" page on screen
— map, players (up to 32 as small cards), loading bar — and sends frames until the
match appears. Leaving and surrender that arrive during loading the game executes after it.

The "16 vs 16 battle" button on the games page creates a room on a map that has two halves listed in `maps.json`
(`sides`, start numbers), fills it with hard bots — two teams, each on its own half, the host in the
first — and starts the match at once.

### Matches of up to 32 players — started

Goal: matches of up to 32 players, humans and bots, on the authoritative server. What keeps the game at 8:

- `MAX_SLOTS` = 8 (`NetworkDefs.h`): match slots and the options string. 604 sites, most of them in the
  old P2P network, in LAN and in the online menus, which this build does not run.
- `MAX_PLAYER_COUNT` = 16 and the 16-bit `PlayerMaskType`: `Player` objects (neutral, players,
  map players), fog of war, visibility, espionage.
- 8 colors from `Multiplayer.ini`, the color check when parsing the options.
- Map start points `Player_N_Start`: Zero Hour maps have no more than 8.
- Game windows with 8 rows: loading screen, diplomacy, observer panel.
- Server and protocol: 32-bit result masks; a lobby for 8 slots and 8 colors.
- Load: 8 players, about 690 objects, 7 ms per frame under Wine on the test machine. 32 players will give
  roughly four times as many objects, and pathfinding grows faster than the number of units.

Stages:

1. Engine limits in this build: `MAX_SLOTS` 40 (32 players and room for an observer),
   `MAX_PLAYER_COUNT` 64, a 64-bit player mask, 32 colors; the game windows show the first 8 players
   and do not crash on the rest. The normal game build does not change.
2. Server, protocol and lobby: 64-bit result masks, a lobby of up to 32 slots and 32 colors.
3. Maps with 32 starts: `Lobby/tools/maps` glues an 8-player map 2×2 into a 32-player map
   (Destruction Station ×4). Clients download such maps from the lobby; for match servers the lobby
   puts them into the game folder.
4. Server load: 32 bots under Wine on the test machine — up to 4700 objects in 10 minutes, an average frame of
   18 ms out of 33, the worst 10 seconds 34 ms, peaks up to 190 ms; almost all the time goes to the logic.
   Next: analysis of the hot spots (pathfinding, visibility, snapshots), a Linux server build without
   Wine, if needed.

   Visibility is computed only for players with clients. The server turns it on when the logic
   has created the players: the map loads a frame after the start, and before that there are no players.

   Pathfinding. The engine's queue is 512 requests, the budget is 5000 cells per frame. With thousands of
   units and 31 bots on a big map the queue was always full, new requests were dropped, and
   units waited for a path forever: orders, their own and the bots', led nowhere (this also happens in a normal
   game). On the server (`Pathfinder::setAuthoritativeServer`) requests are not lost but wait in a
   backup queue, human requests go first, and more paths are searched per frame, as long as this
   takes no more than 6 ms. With 32 bots over 5 minutes: 800–1500 paths per 10 seconds, the queue is empty.

   Pathfinding cell pool. Each ground unit holds pathfinding cells (`PathfindCellInfo`) under the
   cells it stands on and under its goal, about 4 per object; a search takes the rest from a
   shared pool of 30000. With thousands of units the pool ran out, every search failed, and nobody
   could move, not even a new unit at the factory gate — this is the game's known "too many units".
   On the server the pool grows in chunks of 30000 up to a million cells; cells do not move, so
   they can be added even in the middle of a search. Every 10 seconds the server log shows how many cells are in use and
   how many searches hit the limit. A single search takes no more than 40000 cells beyond
   those the units hold at the start of the frame: without this, a hopeless search went over the whole map, and a
   server frame lasted 6.5 seconds.
5. In-game UI of big matches: diplomacy, observer, loading as lobby screens in the game
   window instead of 8-row windows.
6. Client: rendering and traffic with thousands of units on screen.

### Superweapons, tilts, missile exhaust, stealth units for spectators

- Superweapons. Every half second the server collects buildings with a public timer (`hasPublicTimer`;
  command center powers only when the owner has the required science) and sends everyone the
  changes in a `SUPERWEAPON` event: owner, ready time, "just built", "removed".
  From it the client keeps the timer list on the left, draws the time for buildings in fog from the server's data
  without revealing the building itself, and has EVA say "detected". The launch is caught by `aboutToDoSpecialPower`
  (`TheSpecialPowerLaunchRecorder`); the `SPECIAL_POWER_LAUNCH` event plays EVA "launch" for everyone.
- Hull and barrel tilt (protocol 3). Besides rotation, the server sends the nose pitch and the hull roll
  (missiles, aircraft; not objects that stick to slopes, and not buildings) and the pitch of the turret barrel.
- Missile exhaust. The headless server set up a dummy particle manager without system templates, and
  weapons had empty exhaust — missiles smoked only on clients that would have launched them themselves. Now
  the server loads the templates but creates no particle systems.
- A spectator sees stealth units semi-transparent, as owners see their own.

### Server load: profiler, hangs, target search

- Main thread watchdog (`MainThreadWatch` in `AuthoritativeServer.cpp`). A frame that runs
  longer than 10 seconds is a hang: a separate thread stops the main one, copies its stack and writes
  the call addresses to the log (`hang:`), twice, 10 seconds apart. The lobby service stops a
  server without status after 30 seconds, so the stack has time to reach the log.
- Profiler. `profileHz=100` in the server config: the same thread writes the stack 100 times a second to
  `<config>.profile.txt`. Under Wine and Rosetta the macOS profilers do not see the game's functions, but this one does.
  A build with `-fno-omit-frame-pointer` (directory `build/llvm-mingw-i686-prof`) gives exact stacks
  along the EBP chain; a normal build gives stacks by scanning the stack, with extra stale addresses.
  `tools/profile-report.py` in the working folder translates addresses to functions with the build's `.debug` file
  (`make-test-kit.sh` puts it next to the server exe), computes self and total time and the longest
  frames; for a log with `hang:` it prints the stack.
- Accelerated test. `testSpeed=4` in a bots-only match (`testFrames`) runs the game 4 times faster than
  real time, `testSpeed=0` as fast as the server can. Frame time is measured as
  usual, and the share of a frame in the log is of the real 33 ms: a late 16 vs 16 game shows up in a couple of minutes,
  and a profile with `profileHz` builds up just as fast. A match with players always runs in real time.
- Target search. Profile of a battle of 32 bots: 40% of the logic went to `AIHuntState` →
  `AI::findClosestEnemy` with attack priorities. A hunting unit collected and sorted
  all enemies on the map once a second (radius 9999). Now `PartitionManager::visitObjectsOutwards` walks the
  cells in rings outward from the unit, and `PriorityTargetChooser` stops the walk when nobody further out
  can win: priority minus one for every `AttackPriorityDistanceModifier` feet cannot
  exceed the one found. The choice is the same as with the full search (the best with distance taken into account; on a
  tie, the one with the higher own priority, then the nearest). `prioritySearch=check` in the config
  computes both and logs how many times they differed; `full` is the old search.
  The stop rule also accounts for ties: an outer ring can hold a target with the same priority
  but closer than the one found (cells are square, rings are approximate) — the walk goes on while that is possible.
- Cell owner masks. Each partition cell knows which players' objects are in it
  (a counter per player, `PartitionCell::getOwnerMask`) and keeps this up to date on every entry and exit
  of an object, on a change of its team and of the team's owner. The enemy search (`findClosestEnemy`, both with
  priorities and the nearest) skips cells that hold no objects of any player hostile to the
  searcher — in the late game this is most of the way through own and allied units. If the searcher's team or
  player has a relationship to a specific team, the mask is all players. `prioritySearch=check`
  also compares the search with masks against the same search over all cells: over a million searches, not one
  difference.
- Stealth reveals. Soldiers of GLA Stealth stinger sites, while not all are hidden, are revealed every
  frame, and each reveal woke the idle enemies that see the unit, by iterating over all
  objects of all enemies (in the late game of 32 bots, 4.7 ms of a frame). Now objects with AI are kept in a
  200×200 grid by their position (`Object::visitAIObjectsAround`, updated on every
  move; units sitting inside buildings are there too), and a reveal looks at the cells within 800 around it and a short
  list of those that see further (the Chinese artillery barrage shell with a sight range of 99999). Exactly the same units are woken: order
  does not matter, waking only marks a unit. `stealthWake=check` compares with the full iteration:
  830 thousand reveals without differences; 4.7 → 1.5 ms.
- Exact speedups: the game computes the same thing, bit for bit, only faster.
  - Square root. The deterministic math (`gm_sqrtf`, `gm_sqrt`) computed it one bit at a time in a
    loop; IEEE 754 requires correct rounding of the square root, so the SSE instruction gives the same bits
    (checked on all 2^31 non-negative floats and 200 million random doubles). Absolute value is
    clearing the sign bit without a call; `Pow(d, 2)` in threat maps is `d * d` in float, which is what
    `gm_powf` computes for y = 2.
  - The queue of "sleeping" updates: the priorities are kept in an array next to the heap, and sifting compares them
    without touching the modules scattered across memory.
  - A destroyed object: its modules are found by their indices in the heap, not by iterating over the whole heap, and
    are removed in the same order.
  - The A* open list: the same sorted list, but the place of a new cell (after the last
    cell with a cost no higher) is taken from an index of "the last cell of each cost" and three
    levels of bits, not by walking the list.
  - The CRC of the whole world, which the logic computed every 100 frames to compare with other machines and
    replays, is not needed on the server and is not computed.
  - The height of the parent cell in A* is read only when needed ("downhill only" vehicles, cliffs), not
    when expanding every cell.
  - `fast_float2long_round` (which `REAL_TO_INT_FLOOR` of all grids and paths uses) is truncation with a correction
    instead of a call to `lroundf`: the same "half away from zero" for each of the 2^32 floats in the range of long.
  - While a path search or path smoothing (`Path::optimize`) runs, nothing in the world moves:
    `checkForMovement` gives the same answer for a cell, and the answer is kept until the end of the session (the search);
    lines to the goal from neighboring cells and the bundle of smoothing lines from one point pass through the same
    cells. The square of cells around a ground unit is taken directly from the grid columns.
  - The cosine and sine of the angle in the collision check of rotated rectangles are cached for
    recent angles (a table keyed by the bits of the angle).
  - Bot scripts looked up a flag by name by iterating over up to 256 flags many times per frame; with 32 bots
    the flags run out, and a name without a slot was looked up again every time, while `clearFlag` iterated over them for
    each of 64 players. Now there is a hash index by name (the same flag that the iteration would have found; with
    duplicate names, the old iteration). `ObjectTypes::isInSet` remembers the answer for a template until the
    list changes. An AI group knows its place in the group list. An object remembers its collision
    modules (an object's behaviors do not change after creation) instead of querying all of them.
- Threads for player views, client snapshots and object reads are used only when there is enough work
  (from 4096 entities; reads from 2048 objects): in 1 vs 1, waking threads costs more than the work itself.
- Measurements under Wine vary up to twofold from run to run; builds are compared simultaneously on
  the same deterministic match, not against earlier numbers.
  Verification: `deterministic=1`, the same match of 32 bots on the old and new exe — the world CRCs
  match at all checkpoints (a live 16 vs 16 match: 51 points up to frame 15000).
- Collecting the state of objects for sending (every object every frame) runs in chunks of 256 objects on
  `WorkerPool` threads: reading an object changes nothing in it. Model states are taken
  in 64-bit words, not with 117 checks; rounding in quantization is truncation with a correction
  instead of a call to `floor` (the same value over the whole int32 range); the tilt of objects standing level is
  0 without `atan2f`.
- Player views. `EntityMap` is a sorted vector instead of `std::map`: every frame the server
  built the view of each player in three `std::map`s (entities, "structure", "ghost") and copied it into the
  snapshot history — thousands of memory allocations per player per frame. Now the entities are collected in
  id order, a player's view is built in one merge pass with the previous one (with the flags in an array alongside), the snapshot with
  deferred changes and the reception of a snapshot are also merges, and the history memory is reused. With
  8 clients, visibility 6.6 → 2.0 ms, snapshots 3.2 → 0.8 ms per frame; 16 clients: 3.5 and 1.2 ms.
  Verified: the old and new `InterestManager` on 3000 random frames (18000 views) and the old and
  new snapshot codec (16000 snapshots, half with a byte limit) give the same result, byte for byte.
- Threads (`WorkerPool`, `workerThreads=3`): player views and client snapshots are computed on
  several threads at once, while the main thread waits and the game stands still. Visibility queries to the game for different players
  write only to their own player's cells (the fog cache in `PartitionData`); a headless server has no structure
  "ghosts". 16 clients: visibility 3.3 → 1.7 ms; no sync differences.
- Long path searches. For each expanded cell the game's A* also traces a line to the goal. A search whose
  goal is in fact unreachable goes through up to 40000 cells with such a line at each — on a 32-player
  map that is seconds, and everyone waits. On the server (not in deterministic mode) there are three measures:
  - Line budget: a search that has traced lines to the goal through 200000 cells traces no more and goes on
    as plain A*. The count is by work, not by time: under load short searches do not suffer (the first
    version counted time and on a loaded machine cut dozer paths at 5 cells).
  - Counter-wave, as in map routers: a search that has expanded 1500 cells without arriving sends
    a wave from the goal over all cells where the unit can stand, by rules no stricter than its own (diagonals
    freely, the zone corridor is not taken into account; the same `checkForMovement`). A wave that dies out before meeting the
    start (no more than 4000 cells) means the goal is enclosed by buildings or enemies: `findPath` at once
    answers "no path", as it would after 40000 cells, and `findClosestPath` expands 1500 more
    cells without lines and leads to the nearest one found. The wave does not judge bridges, a start inside a building or "downhill only".
    Pathfinding for an attack is left as it is: its goal is the victim itself.
  - Failure memory: a unit whose `findPath` found no path asks again at once and many times. The same
    question from the same unit (start within 2 cells, the same goal cell) within 2 seconds gets "no"
    without a search.
  The log shows how many searches exhausted the lines, found the goal enclosed, repeated a failure; descriptions of long
  searches (`long search:`) and enclosed goals (`enclosed goal:`), no more than 20 and 10 per 10 seconds.
- The map's connectivity zones (`PathfindZoneManager::calculateZones`) are recomputed in full after every
  construction and demolition: 70–110 ms on a 32-player map, the longest frames of the match. 75% is zone merges,
  each of which rewrites the whole equivalence table; now SSE2 rewrites 8 entries at a time, the
  same ones (the world CRC is unchanged).
- The server config accepted tokens only for `slot0`–`slot9`: live players in slots 10–31 of a
  32-player match could not join. Fixed.

### Server load: profile of the native Linux server, late game of 32 players

The profile was taken with `perf` on the Linux build machine from the native x86_64 server, a match of 32 bots on
Destruction Station 32, frames 12000–21000 (4700 → 6000 objects). Build with frame pointers:
`SERVER_PROFILE=1 linux-server/sync-and-build.sh`; on that machine's kernel only
`perf record -e cycles:u --call-graph fp --user-callchains` works, with the server as a child process of `perf`.

- Logic time is flat, with no single hot function: target search ~15% (ring search over 936-byte
  partition cells, cache misses), pathfinding ~20%, bot scripts and AI ~13%, map partition and
  collisions ~9%, the own loop of `GameLogic::update` ~5%.
- Player views. The test key `testViews=1` (with `testFrames`) turns on the views of all players, as if
  each had a client: a bot test then shows the visibility cost of a 16 vs 16 match of live humans. It was 13–14 ms
  per frame on one core — as much as the logic; 13 of the 36% of samples went to `IsBeacon`: a copy of the
  beacon template name (`AsciiString`) for every "player × object" pair takes the shared mutex of all strings,
  which the view threads fought over.
- The deterministic test writes, next to the world CRC, a hash of the views of all active players
  (`views of logic frame N`): changes to views are verified the same way as changes to the logic.
- Late-game peaks in the deterministic test (110–175 ms) are pathfinding: there the budget is 40000 cells
  per frame with no time limit; in a normal game pathfinding is limited to 6 ms per frame.

Exact speedups (each was proposed from the profile, checked by a skeptic, implemented and verified with a match of
32 bots up to frame 21000 — the world CRC and the view hash matched at all 71 points; the comparison modes
`prioritySearch=check`, `census=check`, `scriptIndex=check`, `viewsCheck=1` and the build
`PATHFIND_SWEEP_CHECK` run the new and the old path side by side and count the differences — there are 0):
- Views: the "beacon" flag and the object are computed once when the entity is read, alliances as a table per frame, the fog
  of each object is queried for all players at once (one pass over the objects on threads), the cell
  of a structure "ghost" is remembered, the visibility of a cell is computed once per frame. The calls to
  `PartitionData::getShroudedStatus` are the same (object, player) pairs as before.
- Target search: the owner mask and the head of the object list of each cell are kept in a dense array of 16
  bytes each; rings are walked in rows only within the map; owner masks are also used in the guard, hunt,
  point defense and detector searches; attack priorities are cached; candidates that cannot win
  do not go through the expensive filters.
- Pathfinding: during movement only the cells that fall into the unit's square at a line step are checked;
  the line walk is a template without a call through a pointer; free pathfinding cells are a stack with prefetch, a cell
  is one cache line; zone passability flags are bytes.
- Accounting: a player keeps a census of its objects by template (`countObjectsByThingTemplate` no longer
  walks all objects), scripts and groups are looked up by name in an index, `calcTimeToBuild` does not count the
  factory a second time, `AI::destroyGroup` does not search by iteration, the final template is stored in `Thing`.
- Frame: outside the pool threads' work the engine takes no locks (the Linux server has no other threads);
  the scheduler prefetches the next modules ahead of time; the check of disabled objects runs only when
  someone's disable expires; collision contacts are an array with a hash table; triggers are a grid.
- Modules: `SparseMatchFinder` compares in 64-bit words, armor is not looked up again for the same
  flags, the locomotor by surface is a table, the shot for sending is stored in the object.

The result on one core of the build PC's CPU, the same deterministic match, frames 12000–21000, two pairs
of simultaneous runs with the cores swapped:

| | before | after |
|---|---|---|
| bot logic without views, ms per frame | 20.5 | 14.0 (1.46×) |
| with views of 32 players, ms per frame | 28.7 | 17.7 (1.62×) |
| of which views | 12.8 | 3.7 (3.5×) |
| mid-game (frames 6000–12000) with views | 22.0 | 10.1 |
| normal mode (pathfinding up to 6 ms), with views: average frame | 27.8 | 14.6 (1.9×) |
| the same: worst frame over 10 seconds, average / maximum | 55.5 / 65.6 | 44.1 / 51.4 |

What this does not solve. The GCP e2-small is a shared-core machine (roughly half a core is guaranteed),
10–15 times slower than this core: 17.7 ms here is 180–260 ms there, and a late 16 vs 16 does not run in real time
on it. A machine with dedicated cores is needed. Not measured: the snapshots of 32 clients (encoding
differences, linear in the number of clients) and memory — `SnapshotSender` keeps 64 views per client (on the order of 20 MB
per client at 6000 objects), spectators — 30 seconds of the full world; on the 2 GB of an e2-small this is a risk.

### Server load at 60 Hz: frame peaks

At 60 Hz the frame budget is 16.7 ms, and a peak above it is a late frame. The server writes every slow
frame to the log (`slow frame N: logic X ms: ...`): the time of the parts of `GameLogic::update`, the number of
module updates, the work of the pathfinding queue (paths, cells, zone recomputation); `slowFrameMs` changes the threshold,
`slowFrameModules=1` names the three longest module updates (the logic is then ~10% slower).
Every 10 seconds: how many slow frames there were in total.

A match of 32 bots on Destruction Station 32, 43200 frames (12 minutes of play), the build PC's CPU:
- The main source of peaks in normal mode is the full recomputation of the map's connectivity zones (no more often than once per 300
  frames, while something is being built or demolished): 25–36 ms, up to 74 in mid-game. Each merge of two zones
  rewrote the whole zone table of the map. Now the first pass rewrites only the zones of its own block,
  the common pass and the smoothing keep the tables as a forest of values, and the passes go by columns, the way the cells
  lie in memory: 8–11 ms, the world CRC is unchanged at all 145 points.
- Side by side, normal mode: frames longer than 16.7 ms 755 → 321, the worst frame over 10 seconds 53 → 29 ms.
  Deterministic test: 759 → 500; its worst frames (~150 ms) are single path searches of up to 80–107
  thousand cells, which are not limited by time in test mode.
- Remaining: pathfinding (the server's limit is 6 ms per frame beyond the usual 5000 cells, which at 60 Hz is a third of the
  frame, plus the last search in full) and the heavy frames of the late game, when many
  modules update at once (18–30 ms).
- An engine bug, fixed: a cell stored its zone in 14 bits (`PathfindCell::m_zone`), and a 32-player
  map has ~17000 zones. Zones numbered above 16383 were truncated, and cells of the last blocks of the map got
  the zones of the first ones: connectivity there was computed wrongly, and path searches went through connections that did not exist. Now a cell's zone
  is 16 bits (the cell is still 24 bytes), and the zone tables have 65536 entries on the heap instead of 24000 on the stack without
  a check; retail-compatible builds are untouched. Behavior on big maps changes on purpose:
  the CRC of the same match diverges from the old one from the first zone recomputation with more than 16384 zones (frame 7200);
  the new build is deterministic (two runs matched at all 145 points). In the same match, the number of cells
  refused to searches at the limit became 152 thousand instead of 333 thousand, frames longer than 16.7 ms 209 instead of
  357, the worst frame of the deterministic test 110 ms instead of 139.

### Snapshot traffic: 30 per second, motion tracks, snapshots without repeats (protocols 12 and 13)

How much it was. A real 1 vs 1 match on the node, 23 minutes, ~2000 objects: by the end, a snapshot of ~11 KB
60 times a second, ~660 KB/s per player; the spectator broadcast ~450 KB/s. Dota 2 has 15–20 KB/s.

Protocol 12 (done). A snapshot goes out every `snapshotInterval` frames (`snapshotsPerSecond=30` in
`server.cfg`), and player views are computed only then. The client plays the server's frames by the clock: as many
as the time that has passed since the client's previous frame — one at a time while the client keeps the server's pace, although frames
arrive now a millisecond early, now late; two at a time if the browser falls behind (`PlayClock`). A frame without
a snapshot is drawn between its neighbors (`SnapshotPlayout`): positions and angles go part of the way; jumps of more than 100
units per frame and a change of transport do not. The wait for the next snapshot is the spare frame of the playout. The sync
check waits for the frame of a real snapshot.

The logic runs at 30 frames per second by default, as in the original game (from protocol 8 to 13 it was 60), so that
the server keeps real time in big battles; a snapshot goes out every frame. The logic rate is a setting of the process, not
of the code (protocol 15): the key `logicFramesPerSecond` in `server.cfg` (10–60), the flag `-logicFramesPerSecond N`,
the environment variable `COMMANDERS_LOGIC_FPS`; the browser passes it to the engine before loading (`SetLogicFramesPerSecond`
or the same flag). It is set before the INIs load, which convert their durations, speeds and
accelerations to frames, and it does not change after loading. A host that loads the game for its forks loads it
at its own rate; a fork whose `server.cfg` asks for another rate does not start (`"state":"refused"` in the status file).
`snapshotsPerSecond` is separate, no higher than the logic rate, and snapshots fall evenly on the frames even if
the rate is not divisible by it. The client's hello carries the rate of its engine: a server with another rate refuses
(`REJECT_FRAME_RATE` with its own rate), and the page restarts the engine at that rate; the welcome carries the server's rate,
by which the playout converts frames to time. The client draws at the screen rate at any logic rate. The client draws at the screen rate:
between two logic frames an object goes from where it was drawn last time to where its track
will be in the next frame (`recordMotion`/`smoothDrawables`) — without lagging a frame behind, and a new track,
which the server starts within the tolerance, bends the path smoothly. Order markers, unit voices, selection and
the construction ghost are on the client at once (`HintSpy`, `CommandXlat`, `InGameUI`); nothing waits for the server.
A deterministic match of 32 bots at 30 frames repeats itself (a new reference CRC), and the number of objects by
seconds of play is the same as at 60: durations, speeds and build times from INI go through
`LOGICFRAMES_PER_SECOND`. The 8×500 battle (`tools/battle-test`) on a performance core of the test machine at 30 frames keeps real
time for the whole battle: 30.0 logic frames per second on average, 28.5 in the worst 10 s, the work of a frame is 43% of its time;
at 60 frames it was 50 of 60 on average and 18.7 in the worst. On an efficiency core at the height of the battle (3200 units): 15 of 30.

Measurements. A test bot match writes the player views (`testViews=1`, `testTrace=<path>`,
`testTraceFrom=<frame>`), and `tools/snaplab/lab.cpp` runs them through the encoder as a client with a given
acknowledgement delay. 8 strong bots, Twilight Flame, frames 56000–80000, ~1100 objects in view,
30 snapshots per second, 200 ms delay:

| scheme | KB/s per player |
|---|---|
| protocol 12: difference to the acknowledged view | 46 |
| only changed fields, without repeats (estimate) | 37 |
| motion tracks on top of the difference to the acknowledged view | 56 |
| protocol 13, differences to the acknowledged object state | 29.5 |
| protocol 13, differences to the last sent state ("on trust") | 23.4 |
| protocol 13 final: + angles and tilts 2.8°, wider debris tolerance | 19.0 |

The final result was verified by running the real `ViewSender`/`ViewReceiver` over the traces (`tools/snaplab`): the client arrives at
the exact view; at 3% loss the traffic is the same, and it hardly depends on a delay of 100 or 200 ms. A view of 780 objects:
34 → 16.8 KB/s. The spectator broadcast (60 Hz, lossless) with tracks over the same minutes of the match is 8–23 KB/s
against ~74 for the previous one. What else would help: deflate of snapshots ×1.25; debris (`GenericDebris`) is still ~40% of the bytes
of changes and needs an arc in height or no movement at all; aircraft turns need a track along an arc.

Why the difference to the acknowledged view (the Quake 3 scheme) costs so much: everything that changed after the
acknowledged snapshot is repeated in every snapshot until the client acknowledges one of the new ones —
a 200 ms delay means six copies of every change. A moving unit changes every frame and is in
every snapshot anyway. So updating what is off screen less often gives nothing, deflate compression
gives ×1.25, coarser coordinates 5%.

Protocol 13. Two parts, both are needed: tracks without delivery without repeats cost more than now.

1. Motion tracks. The state of an object holds the position and the angles of the hull and turret at frame `motionFrame`
   and their rate of change: sixteenths of a step per frame. The client computes the position at any frame
   in integers, the same way as the server. The server's `MotionTracker` keeps a track of each object and starts
   a new one only when the object departs from the straight line by more than the tolerance (1 unit, 2.8°), or changes template or
   transport. The velocities of a new track are the best of three estimates: over 4 frames, over 8 and from the start of the old
   track. A unit on a straight section of its path and a uniformly rotating turret do not change state from frame to
   frame. Hull tilts and turret elevation are sent only when they have changed by more than the tolerance.
   The debris of something blown up (`GenericDebris`, visual only) keeps a wider track: 4 units, 11°.
   The tracks are shared by everyone: player views, spectators and the broadcast take the same states. The frame of a track is a
   server frame, as in player snapshots, which the client plays by server frames; for the broadcast,
   which has game frames, it is converted to a game frame. The game frame is smaller by the frames of player waits and
   pauses: with it, the client drew everything that moves that far ahead along the track. Spectators who connect to the
   server (`spectatorN`, the benchmark's) get snapshots of server frames too, and their view is behind by the spectator delay:
   its tracks begin as many frames later as the view was seen before (`DelayedView`). With game frames, the spectator of a
   benchmark, which connects before the start, drew every moving unit the whole wait ahead, in the air on slopes, and
   jumped back at every new track. During a pause, server frames
   go on, and the server looks at the standing world every frame, as in the game: the tracks of what was moving come
   to rest within the tolerance; otherwise the client would move everything along the old tracks until the end of the pause and then
   jerk it back. The server checks the track every frame, so at any snapshot frame the client shows an object no further than the tolerance from
   its true place; between snapshots the track of the new snapshot is used from its frame, and before that the track of the old one.
2. Snapshots without repeats. For each client the server remembers what the client definitely has (the acknowledged
   state of each object and the snapshot it came in) and what has already been sent to it. An object goes into a snapshot
   only when its state differs from the one sent; the difference is to the last sent
   state while that is in transit ("on trust": the client will almost always receive it, and the step from it is the smallest),
   otherwise to the acknowledged one; the number of the base snapshot is given in the record. A client that does not have the
   on-trust base reads past the record and does not acknowledge this snapshot; the server does not count such a record and
   sends the object again relative to the acknowledged state. The client acknowledges the last snapshot and a
   mask of the 32 previous ones; a snapshot missing from the mask while a newer one is acknowledged is lost — those of its
   objects whose sent state came from it differ again and go out in the next
   snapshot. The client keeps the states of an object by snapshot until the server starts using a
   newer one as the base, and does not roll back: a record older than the one already applied goes only to the history. A snapshot is marked
   complete when it contains everything that differed, and its header carries the number up to which the server has had everything acknowledged:
   the client considers its view complete only if it has received all snapshots after it. The sync check
   compares the hash of the client's raw states (tracks) with the server's view, and object positions along the track.

The cost for the server. For each client the server keeps the states of the objects known to the client in id order, the way
the views are laid out, and finds the changes in one pass over both; states are compared byte by byte (`EntityState`
has no gaps between fields). Objects that are new to the client but do not have the largest ids, such as an enemy that entered sight, wait in a
short second list and merge into the main one only when there are many of them: merging the whole list on every snapshot
cost megabytes per client in battle. The tracker keeps the tracks contiguously in a vector with an open-addressing hash table of ids,
prefetches object memory eight ahead and, in games with a thread pool, computes the tracks on the pool's threads.
The 8×500 battle (`tools/battle-test`, one efficiency core for logic and snapshots, the thread pool off in a game of up to 8 players):
snapshots 1.1–1.2 ms per frame against 3.7 for protocol 11 and 5.5 for the first version of protocol 13; collecting objects with
tracks 1.9 ms against 1.35 without tracks for protocol 11 and 2.75 for the first version; snapshot traffic 1.7–3.6 KB per
frame against 6.9–11.5. What the snapshots of this battle carry (`tools/snaplab/snapparts.cpp`, 3.8 KB per
snapshot): tracks 35%, positions 14%, field masks 11%, tilts 9%, ids and bases 15%, model 6%; by object
type, `GenericDebris` debris is 37%, missiles ~15%; health and shots less than 1%.

The spectator broadcast is a lossless stream, a difference to the previous frame: tracks reduce it by themselves.

### Playback of the replay of a match for spectators

A game server plays the replay of a match as a match without players, which spectators watch through the relay of the
lobby like a live one: `playReplay=<file>` in its config (`Core/GameEngine/Source/GameNetwork/ServerReplay.cpp`).

- The orders come from the replay: `RecorderClass::simulateReplay` instead of `startLiveGame`, so the logic runs the same
  path as for the live match, the playback of a multiplayer replay. No player connects, and the game runs at its own speed.
- The server holds the game at its start, after the first update loaded the map, so that the broadcast has the world of
  the start: the relay gives it to the spectator who comes. The lobby, or its game node, writes `<config>.watched` once
  the relay has a spectator; then the replay plays. A server that held it for `waitForPlayersSeconds` ends.
- The game ends with the replay: with the command that ended the match, or, in the replay of a server that was killed,
  when its orders ran out and the logic reached the length of its header, written every 30 seconds.
- A playback writes no replay of its own.

The game is that of the match only on the same build, with the same data and settings of the logic. The live server
pathfinds past its budget of cells while its frame has time: how far the queue of path searches got in a frame depends on
how fast the machine was. So the server that writes the replay of a match (`replay=1`) writes `<replay>.notes` beside it
(`Core/Libraries/Source/NetAuthority/ReplayNotes.h`): its build, the settings of the logic it ran with, and each frame where
its time stopped the queue, with the requests taken. The playback refuses another build, other data (the checksum of the
INIs in the header of the replay) or other settings of the logic in its config, and stops the queue at the same requests
instead of by its own time. The config of a playback takes the setting lines of the notes, after its own.
The orders of the replay name an upgrade or a science by its place in the INI files, not by the name key of the server
that wrote it (`PortableOrderArgument`); every reader turns the place into its own key (`LocalOrderArgument`), the
playback on a server as much as a client that plays the replay.

`crcLog=1` writes the CRC of the world every `crcEvery` logic frames without the deterministic paths of `deterministic=1`:
a match and the playback of its replay, both with it, must log the same lines.

The spectator pauses a playback, plays it 2, 4 or 8 times as fast, and goes to any moment of it, from the bar of the
playback over the control bar of his client (`Core/GameEngine/Source/GameClient/PlaybackBar.cpp`).

- The broadcast tells the client that it is a playback: `ENGINE_EVENT_PLAYBACK`, with the length, the speed, the pause,
  the end, a seek under way and whether it goes back, in each keyframe and whenever it changes.
- The client asks the relay beside the broadcast, `GET /relay/<match>/control/<user>?paused=0&speed=2[&seek=<frame>]` with
  the ticket of the broadcast, one request at a time, each with the whole state it wants
  (`Core/Libraries/Source/NetAuthority/PlaybackControl.h`). The browser fetches it, the desktop app's engine asks over plain
  HTTP as for the broadcast, and the shell passes it on. The lobby writes the whole state into `<config>.control`, here or
  on the game node, and the server reads it ten times a second.
- Faster: each frame of the server steps the logic that many times; the broadcast shows the last step, with the events of
  the state of every step (`IsStateEvent`) and the sounds and effects of the last one.
- The tracks of the motion see every step, shown or not: a track goes on from the frames it saw, and with every frame
  the view of the broadcast is the match's at every frame, as its hash in the log shows, also after a seek.
- Ahead: the server steps the logic alone, 40 ms of each frame of the server, with no event; the broadcast
  stands without keyframes, then goes on with one at the moment; the frame of that moment carries the whole state of the
  keyframe too (the players, the result, the pause, the superweapons, the upgrades, the timers of the scripts), since a
  spectator who watches already gets no keyframe from the relay but the one he started from. Further ahead than one snapshot from a snapshot of an
  earlier pass, it goes on from that one as it goes back.
- Back, on the Linux server: every `playbackSnapshotSeconds` (30) of the game a fork of the server stops at that moment and
  waits on a FIFO in `<replay>.snapshots/`, its memory shared with the server until either changes it; at most
  `playbackSnapshots` (24) beside the one of the start, the one that leaves the smallest gap going first. The server that
  plays sends the snapshot at or before the moment the order to go on, the sequence of its broadcast and the state of the
  spectator, and ends. The snapshot forks a server that opens the replay again where the snapshot read it, connects to the
  relay again, sends a keyframe of a later sequence, which replaces the view of the spectator, after it ran the logic
  ahead to the moment. The first process of the game, which the node or the lobby watches, is the snapshot of the start:
  it reaps the others, ends when the server that plays ends, with its code, and takes every snapshot with it; when it is
  killed, the others see the end of a pipe and end too. The forks have one thread: a playback runs no worker threads.
- A playback that goes back stands at its end, and the client shows no window of the result there, whose timer would end
  the game; the bar stands at the end of its line, where play goes back to the start, and above it the bar shows the end of
  the game as it ended, each player who won and each who lost, while the world shown is over. The lobby ends it when its
  spectator is gone. Elsewhere a playback goes ahead only, and ends at its end as before.
- `crcLog=1` with `crcObjectsFrame` logs the CRC of every object on that frame, in a match and in every step of a playback:
  where two runs part between two CRCs of the world, the first object that differs. `crcObjectsEvery` logs the hash of the
  whole state of every object every so many frames, for a match, which cannot be played again as it went:
  `tools/client-trace/replay-match-check.sh` plays a match with a player who gives orders and the playback of its replay on
  the same Linux server, with the settings of a node, and `compare-replay-crc.py` reports where they part.

### What the client does not show yet

The client does not run the logic, so everything that the game does only in the logic must be sent over or
derived on the client from what has already arrived. Done: the "under attack" and "lost" warnings,
"construction complete", "upgrade complete", veteran promotion, the repair icon, missile trails,
the look of own stealth units, darkening of disabled units, speed for treads, wheels and legs, stopping
looping sounds, power only from the server. Remaining, in order of visibility:

1. Superweapon timers for all players and EVA "superweapon detected" and "launched".
2. ~~Muzzle flashes on barrels and recoil~~ (done, protocol 4: the `shot` field of the state — a shot counter,
   slot, barrel; the client calls `handleWeaponFireFX` without FXList), flashes in garrison windows.
3. Flamethrower and toxin streams (`ProjectileStreamUpdate`).
4. The ion cannon beam (its own `LaserUpdate`s, which the laser event does not cover).
5. Falling trees and buildings, sinking on collapse: a tilt is needed, not just rotation.
6. ~~Floating "+$" text (bounty, supply depots, hackers, derricks).~~ Done: `InGameUI::addFloatingText` on
   the server records the text; the `FLOATING_TEXT` event (14) goes to those who see the place, and to spectators.
   The 2D animations of the logic over a place, like the dollar of a picked up crate of money (a supply drop zone)
   and the icon over the vehicles that an Emergency Repair heals, go the same way: `InGameUI::addWorldAnimation` on
   the server records them, the `WORLD_ANIMATION` event (27). The promotion animation stays the client's own, from the
   veterancy of the snapshots.
7. Warnings to the victim: sabotage, theft of a building or money, vehicle hijacking, infiltration.
8. Module particles: self-healing, GPS scrambler, smoke of a falling helicopter, drone welding,
   the Chinook rotor, the carrier catapult, firestorm.
9. Sight changes: spy drone, scans, the sight bonus of the "Search and Destroy" battle plan.
10. The idle workers button: on the client it does not exclude busy workers.
11. Object upgrades are visible only to the owner: subobjects and decals for allies and enemies.
12. ~~Disguise as another player's vehicles.~~ Done: the `detail` of its state (`ReadEntityDetail`)
    carries what a disguiser, like a bomb truck, poses as from the order on (`StealthUpdate::disguiseAsObject`). The client
    runs the transition of `StealthUpdate::update` itself: the drawable fades out, turns into the disguise at the half,
    and fades in, in the disguise player's color for enemies and its own for allies; the sound and the effect come from
    the server. The server no longer hides a stealthed disguiser from enemies, as `Object::isLogicallyVisible` has it.

### Stage 7. Tests (2–4 person-months)

- A loopback rig "server plus two clients" in one process. Right now there are no network tests at all.
- Replay runs: the picture of the puppet client is compared with a local simulation.
- Load: how many matches one core holds. An estimate can be had right now by timing `-headless -replay`.

## Risks

- There will be no compatibility with retail clients online. This is unavoidable for any variant that hides the fog.
- The TheSuperHackers upstream holds on to retail compatibility. Its AI_POLICY forbids PRs from autonomous agents and requires a human to understand every line and to disclose the use of AI. Any PR needs an issue or a Discord discussion first.
- Hosting costs more than lockstep: every match means a simulation on the server.

## How to build and test

The game builds only for Windows, with MSVC or MinGW-w64 i686:

```bash
cmake --preset win32 -DRTS_BUILD_OPTION_TESTS=ON
cmake --build --preset win32
ctest --preset win32
```

The replication core tests run with the GoogleTest filter `--gtest_filter=NetAuthority*` in the `z_googletest` executable.

### Building on macOS with llvm-mingw

This is how the branch was built on 31.10.2026: both games and both test suites, with and without retail compatibility, without errors. You need llvm-mingw, CMake and Ninja.

Two workarounds, both only for this environment:

- The source path must not contain `&`. The git info step in `resources` calls the shell without quotes. A symlink without special characters to the repository folder is enough.
- `-D_INTEGRAL_MAX_BITS=64` is needed by the GameSpy SDK. The Clang of llvm-mingw defines `_M_IX86`, and without this flag `gsplatform.h` does not declare 64-bit types.

```bash
cmake -S <path without &>/GeneralsGameCode -B build/llvm-mingw-i686-modern -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/mingw-w64-i686.cmake -DCMAKE_BUILD_TYPE=Release \
  -DRTS_BUILD_OPTION_TESTS=ON -DRTS_BUILD_OPTION_RETAIL_COMPATIBLE_GAME=OFF \
  -DWIDL_EXECUTABLE=<llvm-mingw>/bin/i686-w64-mingw32-widl \
  -DWINE_WINDOWS_INCLUDE_DIR=<llvm-mingw>/generic-w64-mingw32/include \
  -DCMAKE_C_FLAGS=-D_INTEGRAL_MAX_BITS=64 -DCMAKE_CXX_FLAGS=-D_INTEGRAL_MAX_BITS=64
```

```bash
ninja -C build/llvm-mingw-i686-modern z_generals g_generals z_googletest g_googletest
```

`RTS_BUILD_OPTION_RETAIL_COMPATIBLE_GAME=OFF` is required to test the command validator; otherwise its code is cut out by the preprocessor. The server is also designed for this configuration.
