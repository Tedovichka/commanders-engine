/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

// TheSuperHackers @feature tedovichka 01/11/2026
// A trace of what the client shows and plays, for a test that compares two ways of playing the same
// game: the normal game, which plays a replay of it, and the client of the authoritative server, which
// shows the game of the server. Both write the same lines, one per event, keyed by the frame of the
// game: the sounds that start and stop and why the others do not, what plays at the moment and how
// loud at the listener, the effects, the messages, the drawables and what a click at each of them
// picks. The camera follows the same script in both, since what the player hears depends on it.
// Or a player plays the game of the server, and the trace writes the camera, the clicks and the
// commands of the player; the replay then follows that trace: the same camera, frame by frame, and
// a click at the same point of the screen at each click of the player, to see what it picks there.
//   -clientTrace <file>        writes the trace
//   -clientTraceFrames <n>     ends the game and the program at frame n
//   -clientTraceSlot <n>       a replay shows the game as the player of slot n, not as the observer
//   -clientTracePlay           the player plays: no camera script, the camera and the clicks go to the trace
//   -clientTraceFollow <file>  the camera and the clicks of that trace, which -clientTracePlay wrote
//   -clientTraceActions <file> the trace plays a player, by lines "<when> <action> <arguments>", <when> a
//                              frame of the logic or seconds of the game, like 2.5s:
//                                select <template>        selects the first object of the player of that
//                                                         template, as a click at it does
//                                button <command button>  presses that button of the command bar, if the
//                                                         bar shows it and it is enabled, as a click does
//                                build <template> <x> <y> the selected dozer builds that structure there
//                                weapon <button> <x> <y>  the selected objects fire the weapon of that
//                                                         button there, as a click with the button does
//                                power <button> <template> <dx> <dy>  the special power of that button,
//                                                         from the bar of the general's powers, at the
//                                                         first object of the player of that template
//                                                         moved by dx, dy
//                                watch <template>         from then on writes its objects every frame (WATCH)
//                                watchcount <template>    from then on writes every frame how many there
//                                                         are and how far they reach (WATCHN)
//                                passengers <template>    from then on writes the passengers of each of its
//                                                         objects when their count changes (PASSENGERS)
//                                formed <template>        from then on writes whether each of its objects is in a
//                                                         formation, when that changes (FORMED)
//                                vision <frames>          from then on writes every so many frames how many
//                                                         cells of the map the player has in the shroud, in
//                                                         the fog and in sight, how the structures of his
//                                                         enemies show, and his groups of Ctrl and a number
//                                                         (VISION)
//                                selectadd <template>     adds all the objects of the player of that template
//                                                         to the selection (selectall selects them alone)
//                                garrisonat <template>    the click of Garrison Evenly (Tedovichka Patch), whose
//                                                         button waits for its point, at the first object of
//                                                         the player of that template
//                                progress <template>      from then on writes every drawn frame the
//                                                         construction percent of its objects and the
//                                                         percent of the first entry of their production
//                                                         queue (PROGRESS)
//                              A replay only watches: it has the commands of the player from the game.
//   -clientTraceServerRules    a replay of a game of the authoritative server plays by its rules:
//                              its searches for paths, targets and stealth, found by the count of
//                              the work (deterministic=1 of the server); the trace writes the CRC
//                              of the world every 300 frames, which the log of the server has too
// The test of tools/client-trace/ab-client-test.sh compares the traces with compare-client-trace.py.

#pragma once

#include "Lib/BaseType.h"

class AudioEventRTS;
class AsciiString;
class GameMessage;
class UnicodeString;
struct Coord3D;

class ClientTrace
{
public:
	static void requestFile(const char* path);
	/// The command line asked for a trace, which starts with the game.
	static Bool isRequested();
	static void requestEndFrame(UnsignedInt frame);
	static void requestLocalSlot(Int slot);
	static void requestPlay();
	static void requestFollow(const char* path);
	static void requestServerRules();
	/// The replay is one of the authoritative server, played by its rules.
	static Bool playsServerReplay();
	static void requestActions(const char* path);

	/// A replay is about to load: a test of a game of the server sets the rules of the server.
	static void replayLoading();

	/// The trace is on: the file is given and the game shows its world.
	static Bool isOn() { return s_on; }

	/// A replay starts. A test that wants it as one of the players switches to that player now,
	/// before the first scripts run: as the observer they would pick the music of the observer.
	static void replayStarts();

	/// The frame of the game that the client shows: its own in the normal game, the server's in a
	/// game of the server.
	static UnsignedInt frame();

	/// One line of the trace: the frame, then the text.
	static void line(const char* format, ...);

	/// Once per drawn frame: the camera of the script, the snapshots of what plays and what shows,
	/// the probes of clicks, and the end of the run.
	static void update();

	/// The result of AudioManager::addAudioEvent for a sound.
	static void soundAdded(const AudioEventRTS* event, Int result);

	/// The text of a position for the trace, rounded to whole units.
	static const char* position(const Coord3D* position);

	static void message(const UnicodeString& text);

	/// A command of a player, which the game runs: tag EXEC. The commands that the player gives are
	/// CMD, written by the trace itself.
	static void command(const char* tag, const GameMessage* msg);

	/// On while the file is open; ClientTrace.cpp alone sets it.
	static Bool s_on;
};

#define CLIENT_TRACE(args) do { if (ClientTrace::isOn()) ClientTrace::line args; } while (0)
