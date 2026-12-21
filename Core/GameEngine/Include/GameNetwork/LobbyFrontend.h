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

// TheSuperHackers @feature tedovichka 01/11/2026
// The lobby of the authoritative server in the game window. The lobby client renders its screens
// off screen and streams them to the game, which shows them in place of the main menu and sends
// the mouse and the keyboard back. When the lobby starts a match, the game loads it in the same
// window, and returns to the lobby when the match ends.
//
// The lobby client starts the game with:
//   generalszh.exe -lobbyFrontend <port>
// and listens on 127.0.0.1:<port>. The connection carries messages of the form
// <u32 length><u8 type><payload>, little endian, where length counts the type and the payload.
//
// Lobby to game:
//   1 frame        u16 width, u16 height of the whole screen, u16 x, y, w, h of the changed
//                  rectangle, then w * h pixels of 4 bytes in the order blue, green, red, alpha
//   2 start match  the path of a client config file, see AuthoritativeClient.h
//   3 quit
//   4 leave match  the server of the match failed, the game ends it at once
//   5 overlay      u8 shown: the lobby covers the running match with a page the player opened, or not;
//                  2 covers it and lets the game be heard, for the settings page, where the player hears
//                  the volumes he sets
//   6 settings     UTF-8 lines key=value, which the game applies and saves like its options menu
//   7 surrender    the player gives up the match, or a spectator stops watching
//   8 chat         u8 flags (1 to the team, 2 among spectators), then UTF-8 sender, line feed, text
//   9 vote         u8 vote (0 kick, 1 wait another minute, 2 ask for or agree to a pause, 3 go on before its
//                  end), i8 server player index of a waiting player, or -1 for a pause
//  10 maps changed the lobby put custom maps into Maps of the user data: the map cache reads them
//  11 place        with -parentWindow: i16 x, i16 y, u16 width, u16 height of the game's window, in the client area of
//                  the shell's window (a child window), or on the screen (under Wine, the shell's X11 window holds it)
//  12 focus        with -parentWindow: the game's window takes the keyboard, while its match shows
//  13 pixel ratio  u16 the device pixels of a CSS pixel of the lobby's page, in hundredths: under the shell the game draws
//                  what the page floats over the canvas in the browser (the chat line, the strips of a pause and of the
//                  benchmark) in the page's sizes, a CSS pixel as this many pixels of the game; 100 until it comes
//
// Game to lobby:
//   1 hello        u32 protocol version, u16 width, u16 height of the screen, u32 checksum of the data of the game
//                  (with -lobbyShell then u32 the protocol of the servers, u32 the frames of the logic a second; with
//                  -parentWindow then u32 the game's window (HWND), u32 its window of X11 under Wine, 0 elsewhere)
//   2 mouse move   i16 x, i16 y
//   3 mouse button u8 button (0 left, 1 right, 2 middle), u8 down, i16 x, i16 y
//   4 wheel        i16 x, i16 y, i16 delta in WHEEL_DELTA units
//   5 key          u16 Windows virtual key, u8 down, u8 modifiers (1 shift, 2 control, 4 alt)
//   6 text         u16 UTF-16 code unit
//   7 match ended  u8 reason (0 the match ended, 1 it could not start, 2 the server rejected the data of the
//                  game, then u32 checksum of the server's data, u32 ours); with -lobbyShell a match that ended
//                  (0) has a u8 more for how: 0 the server ended it, 1 the connection was lost, 2 the player
//                  left, 3 the player surrendered
//   8 resize       u16 width, u16 height of the screen
//   9 show page    u8 page (1 settings, 2 players, 3 menu, 4 chat to everybody, 5 chat to allies),
//                  opened from the running match; with -lobbyShell the menu (3) during the shell's benchmark of a recording
//                  is the player stopping it, with Esc or with STOP on the strip that the game draws over the run
//  10 settings     UTF-8 lines key=value with the current settings, before the settings page
//  11 loading      u8 percent of the load of the match, 100 once the match shows. While a match
//                  loads, the game shows the screen of the lobby, which keeps sending frames.
//  12 waiting      the game waits for players who lost the connection, UTF-8 lines: first
//                  "vote=1" when the player may vote, "vote=0" for a spectator; then one line for each
//                  waiting player, with tabs between: server player index, seconds left, votes to kick,
//                  votes to wait, votes to kick needed, the player's own votes (1 kick, 2 wait), votes to
//                  wait needed, seconds waited for him in all, color #RRGGBB, name. "request=" a pause that a player asks for, "paused=" a pause the players agreed to,
//                  "saveexit=" a save and exit that a player asks for (every player who plays must agree),
//                  with tabs: server player index of who asked, seconds left, votes, votes needed, the
//                  player's own vote (1), name. "solo=1" after "paused=": a match of one human against computer
//                  players, whose pause lasts until he goes on; its seconds left are how long the server keeps the
//                  match at most, no countdown to show. No lines: nothing to show, the game goes on.
//  13 chat         with -lobbyShell: a line that the player wrote in the game's own chat line, u8 flags (1 to the
//                  allies), then UTF-8 text; the lobby sends it to the chat of the match
//  14 benchmark    with -lobbyShell: u8 done, then the JSON of a benchmark's progress (0, once a second) or of its result (1),
//                  as AuthoritativeClient's hook has them, the result with "gpu", the graphics adapter. The shell starts
//                  the benchmark with message 2 and a config of a recording (detail=0 to 3 its detail level), and it
//                  ends with message 7 as a match does.
//  15 window       with -lobbyShell: u32 HWND, u32 window of X11 of the game's window, as in the hello, when Wine made it
//                  another window of X11

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include <windows.h>

#include "Common/GameType.h"

class GameFont;
class Keyboard;

class LobbyFrontend
{
public:
	enum Page
	{
		PAGE_SETTINGS = 1,
		PAGE_PLAYERS = 2,
		PAGE_MENU = 3,
		PAGE_CHAT_EVERYONE = 4,
		PAGE_CHAT_ALLIES = 5,
	};

	/// Remembers the port from the command line.
	static void request(const char* port);

	/// True when the game runs as the window of the lobby.
	static Bool isActive();

	/// Talks to the lobby client and starts the matches it asks for. Called once per frame.
	static void update();

	/// The intro is over. The lobby takes the place of the main menu from now on.
	static void onIntroDone();

	/// Draws the lobby over the whole screen while no match runs. Called while the display renders.
	static void draw();

	/// Passes the mouse and the keyboard to the lobby while it is shown. Returns TRUE when the
	/// game must not handle the window message itself.
	static Bool handleWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

	/// Asks the lobby to show the page over the match. Returns FALSE when there is no lobby,
	/// and the game shows its own menu instead.
	static Bool showPage(Page page);

	/// The lobby covers the match. The game then takes no keys and no clicks.
	static Bool isOverlayShown();
	/// The lobby or its splash shows on the screen, over a match or without one. The game then draws
	/// no cursor of its own, the arrow of the system shows, and the game is silent.
	static Bool isShown();
	/// Paints the splash of the lobby into the rectangle: the mark and the name of Commanders Online
	/// in the middle of the color of the lobby. The window shows it while the game starts, and the
	/// renderer until the first picture of the lobby comes.
	static void paintSplash(HDC dc, const RECT& rect);
	/// The match loads this far, in percent. The lobby shows it on its screen, which covers the
	/// game until loadingDone(). Called by the load screen, while the game loop waits for the load.
	static void loading(Int percent);
	/// The match is loaded and shows.
	static void loadingDone();
	/// The players the game waits for, as message 12 has them; empty when the game goes on. The lobby
	/// shows its page of the waiting players over the match, where the player votes.
	static void showWaiting(const AsciiString& lines);

	// TheSuperHackers @feature tedovichka 03/11/2026 The native client: the shell of Commanders Online shows the
	// lobby, the site, in a window of its own, and runs the game with -lobbyFrontend <port> -lobbyShell. No pictures
	// of the lobby and no mouse or keys go through, as in the browser. The window of the game is hidden in the lobby
	// and while a match loads, and comes to the front when the match shows; the pages of the lobby over a match are
	// the shell's window over the game.

	/// The game runs under the shell (-lobbyShell).
	static void requestShell();
	/// The graphics adapter that draws, as the device names it: the GPU in the result of a benchmark.
	static void setGraphicsAdapter(const char* name);

	// TheSuperHackers @feature tedovichka 04/11/2026 One window: the game lives in the window of the shell, as the engine
	// page does in the tab of the browser, with -parentWindow:
	// - <HWND> (Windows): the game's window is a child of the shell's from the start. Its DirectInput keyboard would need a
	//   window of its own at the top, so the keys come from the window's messages; it is active while it has the focus.
	// - x11 (Linux, under Wine): the game's window stays a window of Wine, unmanaged (the shell set Managed=N for the
	//   engine), and the shell takes its window of X11 into its own; it reports that window (15).
	// The shell places the game's window (11) and gives it the keyboard (12); the game never sizes or moves it itself.

	/// -parentWindow <HWND> or x11.
	static void requestParentWindow(const char* parent);
	/// The game's window lives in the shell's.
	static Bool isWindowEmbedded();
	/// The window of the shell whose child the game's window is (Windows); null otherwise.
	static HWND getParentWindow();
	/// The keyboard of the game's child window, fed by its messages; null for DirectInput's.
	static Keyboard* createKeyboard();
	static Bool isShell();
	/// Under the shell the chat line over the match is the game's own text entry (Enter, Backspace), drawn as the page's line
	/// (InGameChat.cpp): the line the player wrote goes to the lobby, which sends it to the chat of the match (13).
	static void sendChat(const UnicodeString& text, Bool allies);

	// TheSuperHackers @feature tedovichka 10/11/2026 What floats over the match in the browser is HTML of the page over the
	// canvas (MatchOverlay.tsx, Settings.tsx BenchmarkStrip, styles.css); under the shell the game's window lies over the
	// page, so the game draws the same things itself, in the page's sizes and colours.

	/// Pixels of the game in a CSS pixel of the lobby's page (13), 1 until the page says.
	static Real cssScale();
	/// A length of the page's CSS in pixels of the game.
	static Int cssPixels(Real cssLength);
	/// The size of a font of the page (CSS font-size in pixels) for TheFontLibrary, whose sizes are points at 96 dots an inch.
	static Int cssFontSize(Real cssLength);
	/// The fonts of the page (styles.css): IBM Plex Sans for the text (400) and its semibold (600), and IBM Plex Sans Condensed
	/// bold of the buttons (700), which the engine carries (CommandersEngine.rc); Arial where they did not load.
	enum PageFont { PAGE_FONT_TEXT, PAGE_FONT_SEMIBOLD, PAGE_FONT_BUTTON };
	/// A font of the page at a CSS font-size.
	static GameFont* pageFont(PageFont font, Real cssSize);
	/// A box as the page draws one with border-radius and a border of one pixel (none when its alpha is 0), in pixels of
	/// the game: the corners rounded by rows of pixels, the fill not under the border, as translucent colours need.
	/// The colours as GameMakeColor makes them.
	static void drawBox(Int x, Int y, Int width, Int height, Int radius, Int fill, Int border);

#if RTS_WEB
	// TheSuperHackers @feature tedovichka 03/11/2026 The browser port: the lobby is the page around the
	// game, its HTML over the canvas, and the messages go between them through the page instead of the
	// connection, with the same types and payloads. No pictures of the lobby and no mouse or keys go
	// through: the page has them itself.

	/// The page is the lobby.
	static void requestPage();
	/// The engine is up: says hello to the page, with the settings.
	static void greetPage();
	/// A message of the page to the game: its type and payload, as the connection would carry them.
	static void receiveFromPage(unsigned char type, const unsigned char* payload, unsigned int size);
	/// Starts the match of the config file, as message 2 of the lobby does. FALSE when it could not.
	static Bool startMatch(const char* configPath);
	/// This engine runs at a detail level of its own (a benchmark's): the settings of the lobby leave it.
	static void keepDetailOfRun();
#endif
};

#endif // RTS_HAS_AUTHORITATIVE_SERVER
