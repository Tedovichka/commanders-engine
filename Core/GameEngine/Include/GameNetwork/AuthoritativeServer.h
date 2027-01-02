/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// TheSuperHackers @feature tedovichka 31/10/2026
// The authoritative game server. It runs a multiplayer game headless, takes the commands of the
// players from the network, and sends each player only what that player can see.
//
// Start it with:
//   generalszh.exe -headless -authoritativeServer <config file>
//
// The config file has one "key=value" per line, lines starting with # are comments:
//   port=8088
//   gameOptions=<the game options string of the lobby, as stored in replays>
//   slot0=<join token of the player in slot 0, 16 hex digits>
//   slot1=<join token of the player in slot 1>
//   waitForPlayersSeconds=120

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

class AudioEventRTS;

/// What the logic tells the owner of an object (AuthoritativeServer::recordNotice).
enum EngineNotice
{
	NOTICE_EVA = 0,               ///< text: the message of EVA
	NOTICE_INFILTRATION = 1,      ///< Somebody takes or sabotages the object
	NOTICE_MESSAGE = 2,           ///< text: a label
	NOTICE_MESSAGE_AT = 3,        ///< The same, and the place on the radar
	NOTICE_PLAYER_RADAR = 4,      ///< For everybody: an event on the radar in the color of the player
	NOTICE_SOUND = 5,             ///< text: a sound at the object
	NOTICE_GAME_SAVED = 6,         ///< The save that the player asked for is written
	LAST_NOTICE = NOTICE_GAME_SAVED
};

class AuthoritativeServer
{
public:
	/// Remembers the config file from the command line. GameMain then runs the server instead of the game.
	static void request(const char* configPath);
	static Bool isRequested();

	/// Runs the server until the game ends or every player left. Returns the process exit code.
	static Int run();

	/// TheSuperHackers @feature tedovichka 02/11/2026 The host of the game servers of a node: the game loads once,
	/// then each game runs in a fork of the host, as run() runs one. The forks share the memory of the loaded game
	/// until they change it. The node asks for games over the Unix socket of the host (linux-server/ServerHost.cpp).
	static void requestHost(const char* socketPath);
	static Bool isHostRequested();
	/// Serves the node until it goes. Only the Linux server has it.
	static Int runHost();

	/// Called by the audio manager of the server for every sound the game logic starts, with the
	/// handle it gives the logic. The handle of a looping sound names it when the logic stops it.
	static void recordAudioEvent(const AudioEventRTS& event, UnsignedInt handle);

	/// Called by the audio manager of the server when the game logic stops a sound.
	static void recordAudioStop(UnsignedInt handle);

	/// A looping sound plays on the clients until the logic stops it. The logic asks before it starts one again.
	static Bool isAudioPlaying(UnsignedInt handle);

	/// Called by the in-game interface of the server for the text that the logic floats over the
	/// map, like money. The players who see the place get it.
	static void recordFloatingText(const UnicodeString& text, const Coord3D& position, UnsignedInt color);
	/// Called by the in-game interface of the server for a 2D animation that the logic shows over a place for a while,
	/// like the dollar of a crate of money that was picked up. The players who see the place get it.
	static void recordWorldAnimation(const AsciiString& animation, const Coord3D& position, UnsignedInt options,
		Real durationInSeconds, Real zRisePerSecond);
	/// What the logic shows every player on the screen, like the texts and timers of the scripts of the map
	/// and the message of a battle plan: see ScriptUIAction.
	static void recordScriptUI(Int action, const AsciiString& name, const AsciiString& label, Int value, Bool flag,
		Int x = 0, Int y = 0, Int width = 0);
	/// Called by the drawable of an object of the server that the logic flashes, like a building being
	/// captured. The players who see it get the flash, in the color given or the drawable's own.
	static void recordFlash(const Object& object, const RGBColor* color);
	/// Called by a unit that captures a building, with the rule CapturesShow: the players who see the building get how far
	/// it is and how much comes with each frame, or that it is done.
	static void recordCapture(const Object& building, const Object& captor, Real progress, Real progressPerFrame, Bool won);
	/// TheSuperHackers @bugfix tedovichka 30/12/2026 What the logic does to drawables that nobody sees here, for the players
	/// who see the place: an object that fades in or out, a part of its model that is shown or hidden, and the barrel at a
	/// window of a garrisoned building, which is told anew when it turned or started or stopped to fire.
	static void recordFade(const Object& object, Bool in, UnsignedInt frames);
	static void recordPart(const Object& object, const AsciiString& part, Bool shown);
	static void recordGarrisonGun(const Object& building, const Drawable& gun, Bool gone);

	/// Called by the logic when a player writes the text of a beacon: the owner and the allies get it.
	static void recordBeaconText(const Object& beacon, const UnicodeString& text);

	/// Called by the logic for a signal of a player, which goes to the player and its allies, and for money that a
	/// player gave an ally, which the two of them get (the rule ExtraOrders).
	static void recordSignal(const Player& player, Int kind, const Coord3D& position, const Coord3D& origin, ObjectID target);
	static void recordMoneyTransfer(const Player& from, const Player& to, UnsignedInt amount);

	/// TheSuperHackers @bugfix tedovichka 30/12/2026 What the logic tells the owner of an object, whom it takes for the local
	/// player: a voice of EVA, a message by its label, a warning (EngineNotice). And an event in the color of a player that
	/// everybody sees on the radar.
	static void recordNotice(const Object& about, Int notice, const char* text);
	static void recordRadarEvent(const Player& player, const Coord3D& position, Int type);

	/// Called by the logic when it selects an object for its player, like a Spectre Gunship as it comes:
	/// the client of that player selects it. The logic of a game selects it on the screen of its local
	/// player only, which the server is not.
	static void recordSelection(const Object& object);
	/// TheSuperHackers @bugfix tedovichka 30/12/2026 Called by the logic where one object takes the place of another on the screen
	/// of its player, like a combat cycle that a selected worker gets on: selected as the other one was, by what the player's
	/// client told of the selection. And when the logic changed a group of Ctrl and a number of the player.
	static void passSelection(const Object& from, const Object& to);
	static void recordGroupsChanged(const Player& player);

	/// Called by a jet whose lock-on starts, with the frames it lasts, or ends early, with none
	/// (JetAIUpdate::addTargeter): the players who may see the jet get it, and their client shows the
	/// marker that circles in on it. The ticks of the lock-on come as sounds.
	static void recordLockon(const Object& jet, UnsignedInt frames);

	/// Called by the drawable of an object of the server whose animation the logic times (AnimationTiming), like
	/// the door of a missile silo that opens in the time the silo waits: the players who may see the object get it,
	/// with the model conditions it has at the end of the frame, for the animation that it times.
	static void recordAnimation(const Object& object, Int timing, UnsignedInt frames);

	/// Called by a weapon of a stream when it fires a projectile, like the flames of a Dragon Tank: the
	/// players who see the source get it, and their stream draws its line through the projectile.
	static void recordStreamProjectile(const Object& stream, const Object& source, const Object& projectile,
		const Object* victim, const Coord3D* victimPosition);

	/// Names the object that the floating texts after it are about, like the money of a hacker, or
	/// nothing again. Only the players who may see that object get them: stealth hides it from enemies.
	static void setFloatingTextSource(const Object* object);

	/// Called by the drawable of an object of the server that fires: the clients show the muzzle
	/// flash and the recoil of the barrel.
	static void recordShot(const Object& object, Int weaponSlot, Int barrel);

	/// Names the stealthed shooter that the effects of its shot after it come from, or nothing again.
	/// A player sees no shot of a stealthed enemy, so only the owner and its allies get them.
	static void setHiddenShooter(const Object* object);
};

#endif // RTS_HAS_AUTHORITATIVE_SERVER
