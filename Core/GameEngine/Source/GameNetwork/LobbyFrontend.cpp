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

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include "GameNetwork/LobbyFrontend.h"
#include "GameNetwork/LobbySettingRules.h"

#include <winsock.h>	// The engine uses the first winsock, see udp.h.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "Common/AudioAffect.h"
#include "Common/Debug.h"
#include "Common/AudioSettings.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/GameLOD.h"
#include "Common/FramePacer.h"
#include "Common/GlobalData.h"
#include "Common/OptionPreferences.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/CommandersText.h"
#include "GameClient/ControlBar.h"
#include "GameClient/GameClient.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/GameText.h"
#include "GameClient/Gamepad.h"
#include "GameClient/HotkeySchemes.h"
#include "GameClient/InGameUI.h"
#include "GameClient/MapUtil.h"
#include "GameClient/LookAtXlat.h"
#include "GameClient/Display.h"
#include "GameClient/Drawable.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameFont.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Keyboard.h"
#include "GameClient/Mouse.h"
#include "GameClient/Smudge.h"
#include "GameClient/VideoPlayer.h"
#include "GameClient/View.h"
#include "GameClient/Shell.h"
#include "GameClient/HeaderTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/NetAuthorityEngine.h"

#if RTS_WEB
// web/device/web_library.js: a message of the game to the lobby, which the page hands on.
extern "C" void web_frontend_send(int type, const uint8_t* payload, int size);
#endif
#if !RTS_WEB
extern HWND ApplicationHWnd;
#endif

namespace
{

const uint32_t PROTOCOL_VERSION = 1;
/// A whole 4K frame is 33 MB. Anything larger is a broken stream.
const uint32_t MAX_MESSAGE_SIZE = 40u * 1024u * 1024u;
/// Reads at most this much per frame, so a burst of frames does not stall the game.
const size_t MAX_READ_PER_UPDATE = 64u * 1024u * 1024u;
/// The screen of the lobby stays this long after the world of the match came, while its first
/// pictures settle, and shows who is in.
const UnsignedInt MATCH_COVER_AFTER_SHOWN_MS = 5000;
/// The load progress that tells the lobby the match shows: 100 is the end of the load.
const uint8_t LOADING_MATCH_SHOWS = 101;

// TheSuperHackers @build tedovichka 15/11/2026 The Android app (android/) has the -lobbyShell path of the desktop: its
// protocol over loopback TCP, the game's own chat line and strips over the match, the window hidden in the lobby. The
// app's shell owns the window, so the splash and the pictures of Windows stay out, as in the browser.
#if !RTS_WEB && !RTS_ANDROID && !RTS_MACOS
/// The splash of the lobby: its mark and name in the font of the lobby, CommandersOnline.bmp of the
/// kit, twice the size it has on a screen 1080 pixels high. Without the picture, the name in text.
const wchar_t* const LOBBY_NAME = L"Commanders Online";

HBITMAP splashBitmap()
{
	static const HBITMAP bitmap = static_cast<HBITMAP>(::LoadImageA(nullptr, "CommandersOnline.bmp", IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE));
	return bitmap;
}
#endif

enum ToGame
{
	TO_GAME_FRAME = 1,
	TO_GAME_START_MATCH = 2,
	TO_GAME_QUIT = 3,
	TO_GAME_LEAVE_MATCH = 4,
	TO_GAME_OVERLAY = 5,
	TO_GAME_SETTINGS = 6,
	TO_GAME_SURRENDER = 7,
	TO_GAME_CHAT = 8,
	TO_GAME_VOTE = 9,
	TO_GAME_MAPS_CHANGED = 10,
	TO_GAME_PLACE = 11,
	TO_GAME_FOCUS = 12,
	TO_GAME_PIXEL_RATIO = 13,
};

enum ToLobby
{
	TO_LOBBY_HELLO = 1,
	TO_LOBBY_MOUSE_MOVE = 2,
	TO_LOBBY_MOUSE_BUTTON = 3,
	TO_LOBBY_WHEEL = 4,
	TO_LOBBY_KEY = 5,
	TO_LOBBY_TEXT = 6,
	TO_LOBBY_MATCH_ENDED = 7,
	TO_LOBBY_RESIZE = 8,
	TO_LOBBY_SHOW_PAGE = 9,
	TO_LOBBY_SETTINGS = 10,
	TO_LOBBY_LOADING = 11,
	TO_LOBBY_WAITING = 12,
	TO_LOBBY_CHAT = 13,
	TO_LOBBY_BENCHMARK = 14,
	TO_LOBBY_WINDOW = 15,
};

enum MatchEnd
{
	MATCH_END_NORMAL = 0,
	MATCH_END_FAILED = 1,
	MATCH_END_GAME_DATA = 2,  ///< The server rejected the data of the game, with its checksum and ours
	MATCH_END_FRAME_RATE = 3, ///< The server rejected the rate of the logic of this engine, with its rate and ours: the page starts the engine again at its rate
	MATCH_END_PROTOCOL = 4,   ///< The server rejected the version of the protocol of this engine, with its version (0xFFFFFFFF unknown) and ours: the site was updated, the page loads again
};

/// How a match that ended (MATCH_END_NORMAL) ended, which the shell hears (-lobbyShell): as the reasons of the engine page.
enum MatchEndHow
{
	MATCH_ENDED_BY_SERVER = 0,
	MATCH_ENDED_CONNECTION_LOST = 1,
	MATCH_ENDED_LEFT = 2,
	MATCH_ENDED_SURRENDERED = 3,
};

uint16_t readU16(const uint8_t* bytes)
{
	return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

uint32_t readU32(const uint8_t* bytes)
{
	return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8)
		| (static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

// The settings that the lobby shows, as the options menu reads them. Switches are 0 or 1.
Int clampSetting(Int value, Int low, Int high)
{
	return value < low ? low : (value > high ? high : value);
}

void setYesNo(OptionPreferences& pref, const char* key, Bool value)
{
	pref[key] = value ? "yes" : "no";
}

Int number(Int value)
{
	return value;
}

Bool isCustomDetail()
{
	return TheGameLODManager != nullptr && TheGameLODManager->getStaticLODLevel() == STATIC_GAME_LOD_CUSTOM;
}

// A run at a detail level of its own, as a benchmark the player started at Low: the detail level and the
// details of the lobby do not change it, and Options.ini keeps the player's.
Bool s_detailOfRun = FALSE;

/// The graphics adapter that draws, as the device names it (W3DDisplay): the GPU of a benchmark's result.
std::string s_graphicsAdapter;

/// The switches of the sound that a benchmark of the native client turns off, and on again after it as they were.
const int BENCHMARK_SOUNDS = 4;
const AudioAffect BENCHMARK_SOUND[BENCHMARK_SOUNDS] = { AudioAffect_Music, AudioAffect_Sound, AudioAffect_Sound3D, AudioAffect_Speech };

// TheSuperHackers @feature tedovichka 10/11/2026 What the game draws over a match under the shell in the place of the page's
// HTML over the canvas of the browser: the page's pixel ratio, its colours (styles.css :root) and its buttons.

/// Pixels of the game in a CSS pixel of the page (TO_GAME_PIXEL_RATIO).
Real s_cssScale = 1.0f;

/// A button that the game draws on a strip over the match (STOP of the benchmark, AGREE of a pause): where it was drawn
/// last, in pixels of the window, and the mouse on it.
struct StripButton
{
	Int x = 0;
	Int y = 0;
	Int width = 0;       ///< 0: not drawn
	Int height = 0;
	bool hover = false;  ///< The mouse is over it
	bool pressed = false; ///< The left button went down on it

	bool contains(Int px, Int py) const { return width > 0 && px >= x && px < x + width && py >= y && py < y + height; }
};

#if !RTS_WEB
const Color PAGE_PANEL = GameMakeColor(21, 26, 33, 255);       ///< --panel
const Color PAGE_RAISED = GameMakeColor(31, 38, 48, 255);      ///< --raised
const Color PAGE_LINE = GameMakeColor(42, 50, 61, 255);        ///< --line
const Color PAGE_HOVER_LINE = GameMakeColor(74, 85, 99, 255);  ///< the border of .btn.secondary:hover
const Color PAGE_TEXT = GameMakeColor(233, 237, 242, 255);     ///< --text
const Color PAGE_ACCENT = GameMakeColor(240, 166, 65, 255);    ///< --accent
const Color PAGE_ON_ACCENT = GameMakeColor(23, 17, 10, 255);   ///< --on-accent, the text of the pause strip
const Color PAGE_PAUSE_STRIP = GameMakeColor(242, 201, 76, 255); ///< the background of .pause-strip
const Color NO_COLOR = GameMakeColor(0, 0, 0, 0);              ///< no shadow under a text, no border round a box

/// A line of text in a font of the page at a CSS size, made at its first use; the font follows the page's pixel ratio.
/// FALSE without one.
bool pageText(DisplayString*& text, LobbyFrontend::PageFont font, Real cssSize)
{
	if (text == nullptr)
	{
		if (TheDisplayStringManager == nullptr || (text = TheDisplayStringManager->newDisplayString()) == nullptr)
			return false;
	}
	GameFont* wanted = LobbyFrontend::pageFont(font, cssSize);
	if (wanted != nullptr && text->getFont() != wanted)
		text->setFont(wanted);
	return true;
}

/// A button of the page's .btn.secondary (styles.css): its panel and line with a radius of 4, the raised colours of its
/// hover while the mouse is on it, the label in the middle in var(--text). Where it is goes to the button, for the clicks.
void drawPageButton(StripButton& button, DisplayString* label, Int x, Int y, Int width, Int height)
{
	const bool lit = button.hover || button.pressed;
	LobbyFrontend::drawBox(x, y, width, height, LobbyFrontend::cssPixels(4), lit ? PAGE_RAISED : PAGE_PANEL, lit ? PAGE_HOVER_LINE : PAGE_LINE);
	Int labelWidth = 0, labelHeight = 0;
	label->getSize(&labelWidth, &labelHeight);
	label->draw(x + (width - labelWidth) / 2, y + (height - labelHeight) / 2, PAGE_TEXT, NO_COLOR);
	button.x = x;
	button.y = y;
	button.width = width;
	button.height = height;
}
#endif

// A setting of the settings page of the lobby, by its key in Options.ini where the game keeps it:
// what the game uses now, and how to change it as the options menu of the game does. The details of
// the picture change only with the custom detail level, as in the menu; the other levels set them.
struct LobbySetting
{
	const char* key;
	Int (*read)(OptionPreferences& pref);
	void (*apply)(OptionPreferences& pref, Int value);
	bool detail;
};

#define LOBBY_FLAG(key, field) \
	{ key, [](OptionPreferences&) { return TheGlobalData->field ? 1 : 0; }, \
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->field = v != 0; setYesNo(pref, key, v != 0); }, true }

#define LOBBY_HUD_TEXT(key, field, refresh) \
	{ key, [](OptionPreferences&) { return number(TheGlobalData->field); }, \
		[](OptionPreferences& pref, Int v) { \
			v = clampSetting(v, 0, 40); \
			if (TheGlobalData->field == v) return; \
			TheWritableGlobalData->field = v; \
			AsciiString text; text.format("%d", v); pref[key] = text; \
			TheInGameUI->refresh(); }, false }

// A setting of the pad (GameClient/Gamepad.h), which it takes at once.
#define LOBBY_GAMEPAD(key, field, low, high) \
	{ key, [](OptionPreferences&) { return (Int)Gamepad::getOptions().field; }, \
		[](OptionPreferences& pref, Int v) { \
			v = clampSetting(v, low, high); \
			GamepadOptions options = Gamepad::getOptions(); \
			options.field = v; \
			Gamepad::setOptions(options); \
			AsciiString text; text.format("%d", v); pref[key] = text; }, false }

const LobbySetting LOBBY_SETTINGS[] =
{
	// Sound
	{ "MusicVolume", [](OptionPreferences& pref) { return REAL_TO_INT(pref.getMusicVolume()); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 0, 100);
			AsciiString text; text.format("%d", v); pref["MusicVolume"] = text;
			TheAudio->setVolume(v / 100.0f, (AudioAffect)(AudioAffect_Music | AudioAffect_SystemSetting));
		}, false },
	{ "SFXVolume", [](OptionPreferences& pref) { return REAL_TO_INT(MAX(pref.getSoundVolume(), pref.get3DSoundVolume())); },
		[](OptionPreferences& pref, Int v)
		{
			// 2D and 3D effects share the slider, and a relative setting lowers one of them.
			v = clampSetting(v, 0, 100);
			Real sound2DVolume = v / 100.0f;
			Real sound3DVolume = v / 100.0f;
			const Real relative2DVolume = MIN(1.0f, MAX(-1.0f, TheAudio->getAudioSettings()->m_relative2DVolume));
			if (relative2DVolume < 0.0f)
				sound2DVolume *= 1.0f + relative2DVolume;
			else
				sound3DVolume *= 1.0f - relative2DVolume;
			TheAudio->setVolume(sound2DVolume, (AudioAffect)(AudioAffect_Sound | AudioAffect_SystemSetting));
			TheAudio->setVolume(sound3DVolume, (AudioAffect)(AudioAffect_Sound3D | AudioAffect_SystemSetting));
			AsciiString text;
			text.format("%d", REAL_TO_INT(sound2DVolume * 100.0f)); pref["SFXVolume"] = text;
			text.format("%d", REAL_TO_INT(sound3DVolume * 100.0f)); pref["SFX3DVolume"] = text;
		}, false },
	{ "VoiceVolume", [](OptionPreferences& pref) { return REAL_TO_INT(pref.getSpeechVolume()); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 0, 100);
			AsciiString text; text.format("%d", v); pref["VoiceVolume"] = text;
			TheAudio->setVolume(v / 100.0f, (AudioAffect)(AudioAffect_Speech | AudioAffect_SystemSetting));
		}, false },
	{ "MoneyTransactionVolume", [](OptionPreferences& pref) { return REAL_TO_INT(pref.getMoneyTransactionVolume()); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 0, 100);
			AsciiString text; text.format("%d", v); pref["MoneyTransactionVolume"] = text;
			TheAudio->friend_getAudioSettings()->m_preferredMoneyTransactionVolume = v / 100.0f;
		}, false },

	// Picture. The detail level first: the details after it follow it.
	{ "StaticGameLOD", [](OptionPreferences&) { return number(TheGameLODManager->getStaticLODLevel()); },
		[](OptionPreferences& pref, Int v)
		{
			const StaticGameLODLevel level = (StaticGameLODLevel)clampSetting(v, STATIC_GAME_LOD_LOW, STATIC_GAME_LOD_CUSTOM);
			if (level != TheGameLODManager->getStaticLODLevel() && TheGameLODManager->setStaticLODLevel(level))
				pref["StaticGameLOD"] = TheGameLODManager->getStaticGameLODLevelName(level);
		}, false },
	{ "Gamma", [](OptionPreferences& pref) { return REAL_TO_INT(pref.getGammaValue()); },
		[](OptionPreferences& pref, Int v)
		{
			// From 0.6 at the left end through 1 in the middle to 2 at the right end.
			const Int position = clampSetting(v, 0, 100);
			Real gamma = 1.0f;
			if (position < 50)
				gamma = 1.0f - 0.4f * (Real)(50 - position) / 50.0f;
			else if (position > 50)
				gamma = 1.0f + (Real)(position - 50) / 50.0f;
			AsciiString text; text.format("%d", position); pref["Gamma"] = text;
			if (TheGlobalData->m_displayGamma != gamma)
			{
				TheWritableGlobalData->m_displayGamma = gamma;
				TheDisplay->setGamma(gamma, 0.0f, 1.0f, FALSE);
			}
		}, false },
	{ "TextureReduction", [](OptionPreferences&) { return number(TheGlobalData->m_textureReductionFactor); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 0, 2);
			if (TheGlobalData->m_textureReductionFactor == v)
				return;
			TheWritableGlobalData->m_textureReductionFactor = v;
			TheGameClient->setTextureLOD(v);
			AsciiString text; text.format("%d", v); pref["TextureReduction"] = text;
		}, true },
	LOBBY_FLAG("UseShadowVolumes", m_useShadowVolumes),
	LOBBY_FLAG("UseShadowDecals", m_useShadowDecals),
	LOBBY_FLAG("UseCloudMap", m_useCloudMap),
	LOBBY_FLAG("UseLightMap", m_useLightMap),
	LOBBY_FLAG("ShowSoftWaterEdge", m_showSoftWaterEdge),
	LOBBY_FLAG("DynamicLOD", m_enableDynamicLOD),
	// The heat over fires and engines needs a copy of the picture, which some devices cannot make, the
	// browser's among them perhaps: the page shows it off then, as it is.
	{ "HeatEffects", [](OptionPreferences&) { return TheGlobalData->m_useHeatEffects && (TheSmudgeManager == nullptr || TheSmudgeManager->getHardwareSupport()) ? 1 : 0; },
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->m_useHeatEffects = v != 0; setYesNo(pref, "HeatEffects", v != 0); }, true },
	LOBBY_FLAG("BuildingOcclusion", m_enableBehindBuildingMarkers),
	{ "ShowTrees", [](OptionPreferences&) { return TheGlobalData->m_useTrees ? 1 : 0; },
		[](OptionPreferences& pref, Int v)
		{
			// At once, in a match too: the trees of the tree buffer and the other shrubbery (Drawable).
			TheWritableGlobalData->m_useTrees = v != 0;
			setYesNo(pref, "ShowTrees", v != 0);
			const Int shrubs = TheGameClient != nullptr ? Drawable::applyTreeOption() : 0;
			AuthorityLog("the trees %s, and %d drawables of other shrubbery", v != 0 ? "show" : "hide", shrubs);
		}, true },
	{ "ExtraAnimations", [](OptionPreferences&) { return TheGlobalData->m_useDrawModuleLOD ? 0 : 1; },
		[](OptionPreferences& pref, Int v)
		{
			TheWritableGlobalData->m_useDrawModuleLOD = v == 0;
			TheWritableGlobalData->m_useTreeSway = v != 0; // the menu borrows the setting
			setYesNo(pref, "ExtraAnimations", v != 0);
		}, true },
	{ "MaxParticleCount", [](OptionPreferences&) { return number(TheGlobalData->m_maxParticleCount); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 100, 5000);
			TheWritableGlobalData->m_maxParticleCount = v;
			AsciiString text; text.format("%d", v); pref["MaxParticleCount"] = text;
		}, true },
	// The multisampling takes effect when the game window opens again: in the browser, a new engine.
	{ "AntiAliasing", [](OptionPreferences&) { return number(TheGlobalData->m_antiAliasLevel); },
		[](OptionPreferences& pref, Int v)
		{
			v = v >= 8 ? 8 : v >= 4 ? 4 : v >= 2 ? 2 : 0;
			TheWritableGlobalData->m_antiAliasLevel = v;
			AsciiString text; text.format("%d", v); pref["AntiAliasing"] = text;
		}, false },
	{ "TextureFilter", [](OptionPreferences&) { return number(TheGlobalData->m_textureFilteringMode); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, TextureFilterClass::TEXTURE_FILTER_NONE, TextureFilterClass::TEXTURE_FILTER_ANISOTROPIC);
			TheWritableGlobalData->m_textureFilteringMode = v;
			// At once, in a match too: the filters of the draws that follow.
			if (TheDisplay != nullptr)
				TheDisplay->setTextureFilter(v, TheGlobalData->m_textureAnisotropyLevel);
			pref["TextureFilter"] = TextureFilterClass::TextureFilterModeString[TheGlobalData->m_textureFilteringMode];
		}, false },
	{ "AnisotropyLevel", [](OptionPreferences&) { return number(TheGlobalData->m_textureAnisotropyLevel); },
		[](OptionPreferences& pref, Int v)
		{
			v = v >= 16 ? 16 : v >= 8 ? 8 : v >= 4 ? 4 : 2;
			TheWritableGlobalData->m_textureAnisotropyLevel = v;
			if (TheDisplay != nullptr)
				TheDisplay->setTextureFilter(TheGlobalData->m_textureFilteringMode, v);
			AsciiString text; text.format("%d", TheGlobalData->m_textureAnisotropyLevel); pref["AnisotropyLevel"] = text;
		}, false },

	// Controls
	{ "ScrollFactor", [](OptionPreferences&) { return REAL_TO_INT(TheGlobalData->m_keyboardScrollFactor * 100.0f); },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 1, 200);
			TheWritableGlobalData->m_keyboardScrollFactor = v / 100.0f;
			AsciiString text; text.format("%d", v); pref["ScrollFactor"] = text;
		}, false },
	{ "UseAlternateMouse", [](OptionPreferences&) { return TheGlobalData->m_useAlternateMouse ? 1 : 0; },
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->m_useAlternateMouse = v != 0; setYesNo(pref, "UseAlternateMouse", v != 0); }, false },
	{ "UseRightMouseScrollWithAlternateMouse", [](OptionPreferences&) { return TheGlobalData->m_useRightMouseScrollWithAlternateMouse ? 1 : 0; },
		[](OptionPreferences& pref, Int v)
		{
			TheWritableGlobalData->m_useRightMouseScrollWithAlternateMouse = v != 0;
			setYesNo(pref, "UseRightMouseScrollWithAlternateMouse", v != 0);
		}, false },
	{ "UseDoubleClickAttackMove", [](OptionPreferences&) { return TheGlobalData->m_doubleClickAttackMove ? 1 : 0; },
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->m_doubleClickAttackMove = v != 0; setYesNo(pref, "UseDoubleClickAttackMove", v != 0); }, false },
	{ "Retaliation", [](OptionPreferences&) { return TheGlobalData->m_clientRetaliationModeEnabled ? 1 : 0; },
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->m_clientRetaliationModeEnabled = v != 0; setYesNo(pref, "Retaliation", v != 0); }, false },
	// The keys of the control bar (GameClient/HotkeySchemes.h): the texts take the scheme's at once, and the buttons as
	// the control bar fills them again.
	{ "HotkeyScheme", [](OptionPreferences&) { return TheGlobalData->m_hotkeyScheme; },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, HOTKEY_SCHEME_STANDARD, HOTKEY_SCHEME_COUNT - 1);
			TheWritableGlobalData->m_hotkeyScheme = v;
			AsciiString text; text.format("%d", v); pref["HotkeyScheme"] = text;
			if (TheGameText != nullptr)
				TheGameText->setHotkeyScheme(v);
			if (TheControlBar != nullptr)
				TheControlBar->markUIDirty();
		}, false },
	// The pad (GameClient/Gamepad.h).
	LOBBY_GAMEPAD("GamepadOn", on, 0, 1),
	LOBBY_GAMEPAD("GamepadCursorSpeed", cursorSpeed, 1, 10),
	LOBBY_GAMEPAD("GamepadCameraSpeed", cameraSpeed, 1, 10),
	LOBBY_GAMEPAD("GamepadDeadZone", deadZone, 5, 30),
	LOBBY_GAMEPAD("GamepadInvertCamera", invertCamera, 0, 1),
	LOBBY_GAMEPAD("GamepadSwapAB", swapAB, 0, 1),
	{ "DrawScrollAnchor", [](OptionPreferences& pref) { return TheInGameUI != nullptr ? (TheInGameUI->getDrawRMBScrollAnchor() ? 1 : 0) : (pref.getDrawScrollAnchor() ? 1 : 0); },
		[](OptionPreferences& pref, Int v) { TheInGameUI->setDrawRMBScrollAnchor(v != 0); setYesNo(pref, "DrawScrollAnchor", v != 0); }, false },
	{ "MoveScrollAnchor", [](OptionPreferences& pref) { return TheInGameUI != nullptr ? (TheInGameUI->getMoveRMBScrollAnchor() ? 1 : 0) : (pref.getMoveScrollAnchor() ? 1 : 0); },
		[](OptionPreferences& pref, Int v) { TheInGameUI->setMoveRMBScrollAnchor(v != 0); setYesNo(pref, "MoveScrollAnchor", v != 0); }, false },
	{ "ScreenEdgeScrollEnabledInWindowedApp", [](OptionPreferences& pref) { return pref.getScreenEdgeScrollEnabledInWindowedApp() ? 1 : 0; },
		[](OptionPreferences& pref, Int v)
		{
			setYesNo(pref, "ScreenEdgeScrollEnabledInWindowedApp", v != 0);
			if (TheLookAtTranslator != nullptr)
				TheLookAtTranslator->setScreenEdgeScrollMode(pref.getScreenEdgeScrollMode());
		}, false },
	{ "ScreenEdgeScrollEnabledInFullscreenApp", [](OptionPreferences& pref) { return pref.getScreenEdgeScrollEnabledInFullscreenApp() ? 1 : 0; },
		[](OptionPreferences& pref, Int v)
		{
			setYesNo(pref, "ScreenEdgeScrollEnabledInFullscreenApp", v != 0);
			if (TheLookAtTranslator != nullptr)
				TheLookAtTranslator->setScreenEdgeScrollMode(pref.getScreenEdgeScrollMode());
		}, false },
	// The cursor stays in the window: in a match and over the lobby alike.
	{ "CursorCaptureWindowed", [](OptionPreferences& pref) { return pref.getCursorCaptureEnabledInWindowedGame() ? 1 : 0; },
		[](OptionPreferences& pref, Int v)
		{
			setYesNo(pref, "CursorCaptureEnabledInWindowedGame", v != 0);
			setYesNo(pref, "CursorCaptureEnabledInWindowedMenu", v != 0);
			TheMouse->setCursorCaptureMode(pref.getCursorCaptureMode());
		}, false },
	{ "CursorCaptureFullscreen", [](OptionPreferences& pref) { return pref.getCursorCaptureEnabledInFullscreenGame() ? 1 : 0; },
		[](OptionPreferences& pref, Int v)
		{
			setYesNo(pref, "CursorCaptureEnabledInFullscreenGame", v != 0);
			setYesNo(pref, "CursorCaptureEnabledInFullscreenMenu", v != 0);
			TheMouse->setCursorCaptureMode(pref.getCursorCaptureMode());
		}, false },

	// Interface
	{ "ShowMoneyPerMinute", [](OptionPreferences&) { return TheGlobalData->m_showMoneyPerMinute ? 1 : 0; },
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->m_showMoneyPerMinute = v != 0; setYesNo(pref, "ShowMoneyPerMinute", v != 0); }, false },
	{ "SuperweaponTimers", [](OptionPreferences&) { return TheGlobalData->m_superweaponTimerMode; },
		[](OptionPreferences& pref, Int v)
		{
			v = clampSetting(v, 0, 1);
			TheWritableGlobalData->m_superweaponTimerMode = v;
			AsciiString text; text.format("%d", v); pref["SuperweaponTimers"] = text;
		}, false },
	{ "LanguageFilter", [](OptionPreferences&) { return TheGlobalData->m_languageFilterPref ? 1 : 0; },
		[](OptionPreferences& pref, Int v) { TheWritableGlobalData->m_languageFilterPref = v != 0; pref["LanguageFilter"] = v != 0 ? "true" : "false"; }, false },
	LOBBY_HUD_TEXT("RenderFpsFontSize", m_renderFpsFontSize, refreshRenderFpsResources),
	LOBBY_HUD_TEXT("SystemTimeFontSize", m_systemTimeFontSize, refreshSystemTimeResources),
	LOBBY_HUD_TEXT("GameTimeFontSize", m_gameTimeFontSize, refreshGameTimeResources),
	LOBBY_HUD_TEXT("PlayerInfoListFontSize", m_playerInfoListFontSize, refreshPlayerInfoListResources),
};

#undef LOBBY_FLAG
#undef LOBBY_HUD_TEXT
#undef LOBBY_GAMEPAD

// The settings as the game uses them now, for the settings page of the lobby: "key=value" lines.
std::string readSettings()
{
	OptionPreferences pref;
	std::string text;
	char line[96];
	for (const LobbySetting& setting : LOBBY_SETTINGS)
	{
		std::snprintf(line, sizeof(line), "%s=%d\n", setting.key, setting.read(pref));
		text += line;
	}
	return text;
}

// Applies the settings like the options menu does when it is accepted, and saves them. Settings the
// lobby keeps itself, like the height of the camera, the game takes at once without saving them.
void applySettings(const std::string& text)
{
	OptionPreferences pref;
	std::vector<std::pair<std::string, Int>> lines;
	size_t start = 0;
	while (start < text.size())
	{
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		const std::string line = text.substr(start, end - start);
		start = end + 1;
		const size_t equals = line.find('=');
		if (equals == std::string::npos)
			continue;
		// The player's own keys are a text, not a number (HotkeySchemes.h parseHotkeyCustom): in the texts at once
		// when the scheme is the custom one, and before the scheme of the lines, which may make it so.
		if (line.compare(0, equals, "HotkeyCustom") == 0)
		{
			if (TheGameText != nullptr)
			{
				TheGameText->setHotkeyCustom(AsciiString(line.c_str() + equals + 1));
				if (TheControlBar != nullptr)
					TheControlBar->markUIDirty();
			}
			continue;
		}
		lines.push_back(std::make_pair(line.substr(0, equals), static_cast<Int>(std::atoi(line.c_str() + equals + 1))));
	}

	// The detail level first, whatever the order of the lines: the details change only with the custom
	// level, which the player may have chosen with them.
	Bool detailsChanged = FALSE;
	Bool detailsKept = FALSE;
	for (int pass = 0; pass < 2; ++pass)
	{
		for (const std::pair<std::string, Int>& line : lines)
		{
			const std::string& key = line.first;
			const Int value = line.second;
			if ((key == "StaticGameLOD") != (pass == 0))
				continue;
			if (key == "CameraHeight")
			{
				AuthoritativeClient::setCameraHeight(clampSetting(value, 50, 300));
				continue;
			}
			if (key == "SmoothMotion")
			{
				AuthoritativeClient::setSmoothMotion(value != 0);
				continue;
			}
			if (key == "MatchFps")
			{
				AuthoritativeClient::setMaxFps(clampSetting(value, 0, 1000));
				continue;
			}
			for (const LobbySetting& setting : LOBBY_SETTINGS)
			{
				if (key != setting.key)
					continue;
				const Bool isDetailLevel = key == "StaticGameLOD";
				if (!lobbySettingApplies(isDetailLevel, setting.detail, isCustomDetail(), s_detailOfRun))
				{
					detailsKept = detailsKept || (s_detailOfRun && isDetailLevel && value != TheGameLODManager->getStaticLODLevel());
					break;
				}
				// Only what changed: some settings reload the textures.
				if (setting.read(pref) != value)
				{
					setting.apply(pref, value);
					detailsChanged = detailsChanged || setting.detail;
				}
				break;
			}
		}
	}
	// As the options menu, the custom details take effect through the detail level: it frees and makes
	// the shadows again, and sets the shore line and the tank tracks, in a match too.
	if (detailsChanged && isCustomDetail())
		TheGameLODManager->setStaticLODLevel(STATIC_GAME_LOD_CUSTOM);
	pref.write();
	AuthorityLog("the lobby changed the settings");
	if (detailsKept)
		AuthorityLog("the detail level of the player waits: this run has its own, %s",
			TheGameLODManager->getStaticGameLODLevelName(TheGameLODManager->getStaticLODLevel()));
}

// A chat line of the match, in the message area of the game in the color of the writer.
void showChatLine(const uint8_t* payload, uint32_t size)
{
	if (size < 2 || TheInGameUI == nullptr)
		return;
	const uint8_t flags = payload[0];
	const std::string text(reinterpret_cast<const char*>(payload + 1), size - 1);
	const size_t split = text.find('\n');
	if (split == std::string::npos)
		return;
	const std::string line = text.substr(0, split) + ": " + text.substr(split + 1);
	// TheSuperHackers @bugfix tedovichka 03/11/2026 The lobby writes UTF-8, which translate decodes. Off
	// Windows MultiByteToWideChar is mbstowcs (wchar_compat.h), which took the bytes for characters, so
	// Russian came out as mojibake.
	UnicodeString wide;
	wide.translate(AsciiString(line.c_str()));
	// The fonts make a glyph of each character of 16 bits: a character beyond them, as an emoji, would be
	// two halves of nothing. It shows as one replacement character.
	UnicodeString shown;
	for (const WideChar* c = wide.str(); *c != 0; ++c)
	{
		if (c[0] >= 0xD800 && c[0] <= 0xDBFF && c[1] >= 0xDC00 && c[1] <= 0xDFFF)
		{
			shown.concat((WideChar)0xFFFD);
			++c;
		}
		else
			shown.concat(*c);
	}
	UnicodeString message;
	if (flags & 2)
		message = UnicodeString(commandersText(CT_CHAT_SPECTATORS));
	else if (flags & 1)
		message = UnicodeString(commandersText(CT_CHAT_ALLIES));
	message.concat(shown);

	RGBColor color;
	color.red = color.green = color.blue = 1.0f;
	const std::string from = text.substr(0, split);
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		Player* player = ThePlayerList->getNthPlayer(i);
		if (player == nullptr || !player->isPlayableSide())
			continue;
		AsciiString name;
		name.translate(player->getPlayerDisplayName());
		if (from == name.str())
		{
			color.setFromInt(player->getPlayerColor());
			break;
		}
	}
	TheInGameUI->messageColor(&color, UnicodeString(L"%ls"), message.str());
}

class Message
{
public:
	explicit Message(uint8_t type) { m_bytes.resize(4); m_bytes.push_back(type); }

	Message& u8(uint8_t value) { m_bytes.push_back(value); return *this; }
	Message& u16(uint16_t value) { m_bytes.push_back(static_cast<uint8_t>(value)); m_bytes.push_back(static_cast<uint8_t>(value >> 8)); return *this; }
	Message& i16(Int value) { return u16(static_cast<uint16_t>(static_cast<int16_t>(value))); }
	Message& u32(uint32_t value) { u16(static_cast<uint16_t>(value)); return u16(static_cast<uint16_t>(value >> 16)); }
	Message& text(const std::string& value) { m_bytes.insert(m_bytes.end(), value.begin(), value.end()); return *this; }

	const std::vector<uint8_t>& finish()
	{
		const uint32_t length = static_cast<uint32_t>(m_bytes.size() - 4);
		for (int i = 0; i < 4; ++i)
			m_bytes[static_cast<size_t>(i)] = static_cast<uint8_t>(length >> (8 * i));
		return m_bytes;
	}

private:
	std::vector<uint8_t> m_bytes;
};

#if !RTS_WEB
/// The game runs under the shell of the native client (-lobbyShell), which shows the lobby in its own window.
Bool s_shell = FALSE;
/// While the window of the game is hidden in the lobby, the game draws this many frames a second, and idles.
const Int SHELL_HIDDEN_FRAMES_PER_SECOND = 10;
/// The window of the shell whose child the game's window is (-parentWindow <HWND>), or null.
HWND s_parentWindow = nullptr;
/// The shell takes the game's window of X11 into its own (-parentWindow x11, under Wine).
Bool s_x11Window = FALSE;

/// The window of X11 that Wine made for a window, which the shell takes into its own; 0 outside Wine.
uint32_t x11WindowOf(HWND window)
{
	return window != nullptr ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(::GetPropW(window, L"__wine_x11_whole_window"))) : 0;
}

// TheSuperHackers @feature tedovichka 04/11/2026 The keyboard of the game's child window in the native client's
// (-parentWindow <HWND>): DirectInput wants a window of the process at the top, so the child has the keys of its window's
// messages, as the scan codes that DirectInput gives (DIK_*), the way the browser port's keyboard has them.
class ShellKeyboard : public Keyboard
{
public:
	virtual ~ShellKeyboard() override;

	virtual Bool getCapsState() override { return (::GetKeyState(VK_CAPITAL) & 1) != 0; }

	/// A message of the window: its keys into the queue; the keys that are held come up when the window loses the focus,
	/// as their own ups go elsewhere then.
	void feed(UINT message, WPARAM wParam, LPARAM lParam)
	{
		if (message == WM_KILLFOCUS)
		{
			for (Int code = 1; code < 256; ++code)
			{
				if (m_held[code])
					push(static_cast<UnsignedByte>(code), FALSE);
			}
			return;
		}
		if (message != WM_KEYDOWN && message != WM_KEYUP && message != WM_SYSKEYDOWN && message != WM_SYSKEYUP)
			return;
		const Bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
		// DirectInput gives no repeats of a held key: the game repeats it itself.
		if (down && (lParam & (1L << 30)) != 0)
			return;
		UINT code = static_cast<UINT>((lParam >> 16) & 0xFF);
		if (code == 0)
			code = ::MapVirtualKeyW(static_cast<UINT>(wParam), MAPVK_VK_TO_VSC);
		if ((lParam & (1L << 24)) != 0)
			code |= 0x80;
		// Pause and Num Lock share the scan code 0x45, the other way round: DirectInput has Num Lock at 0x45, Pause at 0xC5.
		if (wParam == VK_NUMLOCK)
			code = 0x45;
		else if (wParam == VK_PAUSE)
			code = 0xC5;
		if (code == 0 || code > 0xFF)
			return;
		push(static_cast<UnsignedByte>(code), down);
	}

protected:
	virtual void getKey(KeyboardIO* key) override
	{
		key->key = KEY_NONE;
		if (m_count == 0)
			return;
		const KeyEvent& event = m_events[m_first];
		m_first = (m_first + 1) % QUEUE_SIZE;
		--m_count;
		key->key = event.key;
		key->state = event.down ? KEY_STATE_DOWN : KEY_STATE_UP;
		key->status = KeyboardIO::STATUS_UNUSED;
	}

private:
	struct KeyEvent
	{
		UnsignedByte key;
		Bool down;
	};
	static const Int QUEUE_SIZE = 256;

	void push(UnsignedByte key, Bool down)
	{
		m_held[key] = down;
		if (m_count == QUEUE_SIZE)
			return;
		KeyEvent& event = m_events[(m_first + m_count) % QUEUE_SIZE];
		event.key = key;
		event.down = down;
		++m_count;
	}

	KeyEvent m_events[QUEUE_SIZE];
	Int m_first = 0;
	Int m_count = 0;
	Bool m_held[256] = {};
};

ShellKeyboard* s_shellKeyboard = nullptr;

ShellKeyboard::~ShellKeyboard()
{
	if (s_shellKeyboard == this)
		s_shellKeyboard = nullptr;
}
#endif

// ------------------------------------------------------------------------------------------------
class Frontend
{
public:
	explicit Frontend(uint16_t port)
		: m_port(port)
		, m_socket(INVALID_SOCKET)
		, m_connected(false)
		, m_introDone(false)
		, m_inMatch(false)
		, m_overlay(false)
		, m_overlayAudible(false)
		, m_loading(false)
		, m_loadPercent(-1)
		, m_quiet(false)
		, m_cursorShown(false)
		, m_coveringMatch(false)
		, m_matchShown(false)
		, m_matchShownAt(0)
		, m_leaveAfterLoad(false)
		, m_surrenderAfterLoad(false)
		, m_buffer(nullptr)
		, m_hasFrame(false)
		, m_sawFrame(false)
		, m_splash(nullptr)
		, m_width(0)
		, m_height(0)
		, m_windowShown(true)
		, m_strip(nullptr)
		, m_reportedX11Window(0)
		, m_benchmarkRun(false)
	{
#if RTS_WEB
		// The HTML of the page is the picture of the lobby, there from the start: no splash.
		m_hasFrame = true;
		m_sawFrame = true;
#else
		if (s_shell)
			becomeShell();
#endif
	}

#if !RTS_WEB
	/// The shell has the lobby in its own window, there from the start, as the page in the browser: no pictures and
	/// no splash. The window of the game starts hidden (WinMain).
	void becomeShell()
	{
		m_hasFrame = true;
		m_sawFrame = true;
		m_windowShown = false;
	}
#endif

	~Frontend()
	{
		if (m_strip != nullptr && TheDisplayStringManager != nullptr)
			TheDisplayStringManager->freeDisplayString(m_strip);
		if (m_benchText != nullptr && TheDisplayStringManager != nullptr)
			TheDisplayStringManager->freeDisplayString(m_benchText);
		if (m_benchStopText != nullptr && TheDisplayStringManager != nullptr)
			TheDisplayStringManager->freeDisplayString(m_benchStopText);
		if (m_agreeText != nullptr && TheDisplayStringManager != nullptr)
			TheDisplayStringManager->freeDisplayString(m_agreeText);
		if (m_socket != INVALID_SOCKET)
			closesocket(m_socket);
		delete m_buffer;
		delete m_splash;
	}

	void update()
	{
		if (!m_connected && !connect())
		{
			// Without the lobby there is nothing to show.
			TheGameEngine->setQuitting(TRUE);
			return;
		}

		// TheSuperHackers @bugfix tedovichka 13/11/2026 No cursor held while the lobby shows over the game (Mouse.h
		// setCoveredByLobby): under Wine the held cursor took the clicks of the page of the lobby over the match.
		if (TheMouse != nullptr)
		{
			const Bool covered = isVisible();
			if (covered != m_cursorFreedForLobby)
			{
				m_cursorFreedForLobby = covered;
				TheMouse->setCoveredByLobby(covered);
				AuthorityLog(covered ? "the cursor is free while the lobby shows" : "the cursor is the game's again");
			}
		}

		// The lobby draws as often as the screen shows pictures: the cursor and the pages follow the
		// mouse at once. The original menus keep 30 frames per second, and without a limit the game
		// draws thousands, which tear on the screen. A match sets its own pace. The page of the browser
		// draws its lobby itself, and the browser paces the frames of the game.
#if !RTS_WEB
		if (!AuthoritativeClient::isPuppetActive())
		{
			TheWritableGlobalData->m_useFpsLimit = TRUE;
			// Under the shell the lobby is the shell's window: the hidden game only idles.
			TheFramePacer->setFramesPerSecondLimit(s_shell ? SHELL_HIDDEN_FRAMES_PER_SECOND : screenRefreshRate());
		}
#endif

		const Int width = TheDisplay->getWidth();
		const Int height = TheDisplay->getHeight();
		if (width != m_width || height != m_height)
		{
			m_width = width;
			m_height = height;
			send(Message(TO_LOBBY_RESIZE).u16(static_cast<uint16_t>(width)).u16(static_cast<uint16_t>(height)));
		}

		if (!receive())
		{
			AuthorityLog("the lobby closed the connection, the game quits");
			TheGameEngine->setQuitting(TRUE);
			return;
		}
#if !RTS_WEB
		// Wine may make the window of X11 of the game's window later, or anew.
		reportWindow();
#endif

		// What the lobby asked for while the match loaded.
		if (m_leaveAfterLoad)
		{
			m_leaveAfterLoad = false;
			m_surrenderAfterLoad = false;
			if (m_inMatch)
				AuthoritativeClient::abandon();
		}
		if (m_surrenderAfterLoad)
		{
			m_surrenderAfterLoad = false;
			if (m_inMatch)
				AuthoritativeClient::surrender();
		}

		coverMatchUntilItShows();
		quietWhileCovered();
		systemCursorWhileShown();

		// The match is over once the client of the authoritative server stops: the lobby comes back.
		const Bool inMatch = AuthoritativeClient::isPuppetActive();
		if (m_inMatch && !inMatch)
		{
			UnsignedInt serverChecksum = 0;
			UnsignedInt serverFramesPerSecond = 0;
			if (AuthoritativeClient::takeDataRejection(serverChecksum))
				matchEnded(MATCH_END_GAME_DATA, serverChecksum);
			else if (AuthoritativeClient::takeFrameRateRejection(serverFramesPerSecond))
				matchEnded(MATCH_END_FRAME_RATE, serverFramesPerSecond);
			else if (AuthoritativeClient::takeProtocolRejection(serverFramesPerSecond))
				matchEnded(MATCH_END_PROTOCOL, serverFramesPerSecond);
			else
				matchEnded(MATCH_END_NORMAL);
		}
		m_inMatch = inMatch;
#if !RTS_WEB
		followPlace();
		if (s_shell)
			showWindowWhileTheMatchShows();
#endif

		flush();
	}

#if !RTS_WEB
	/// Under the shell the window of the game shows only while its match shows: hidden in the lobby, while the match
	/// loads and while the lobby covers it after the load, and again once it ended. It comes to the front when it
	/// shows; the shell let it (AllowSetForegroundWindow) when it started the match.
	void showWindowWhileTheMatchShows()
	{
		const bool shown = m_inMatch && !m_loading && !m_coveringMatch;
		if (shown == m_windowShown || ApplicationHWnd == nullptr)
			return;
		m_windowShown = shown;
		if (shown)
		{
			// The shell has the window of X11 that shows now in its own, before it shows.
			reportWindow();
			::ShowWindow(ApplicationHWnd, SW_SHOW);
			reportWindow();
			takeFocus();
		}
		else
			::ShowWindow(ApplicationHWnd, SW_HIDE);
		AuthorityLog(shown ? "the window of the game shows its match" : "the window of the game is hidden, the shell shows the lobby");
	}

	/// The shell covers the match with a page of the lobby, its own window over the game: the game lets it come to the
	/// front. Back in the match, the game comes to the front again.
	void handOverTheFront(bool toShell)
	{
		if (!s_shell || ApplicationHWnd == nullptr)
			return;
		if (toShell)
			::AllowSetForegroundWindow(ASFW_ANY);
		else if (m_windowShown)
			takeFocus();
	}

	/// The game's window takes the keyboard: a window at the top comes to the front for it; a child of the shell's window
	/// takes the focus in it. Under Wine, an unmanaged window that becomes the foreground takes the focus of X11 too.
	void takeFocus()
	{
		if (ApplicationHWnd == nullptr)
			return;
		if (s_parentWindow == nullptr)
			::SetForegroundWindow(ApplicationHWnd);
		::SetFocus(ApplicationHWnd);
	}

	/// Under Wine the shell takes the game's window of X11 into its own: when Wine made another one for the window, the
	/// shell hears of it (15).
	void reportWindow()
	{
		if (!s_x11Window || !m_connected)
			return;
		const uint32_t window = x11WindowOf(ApplicationHWnd);
		if (window == m_reportedX11Window)
			return;
		m_reportedX11Window = window;
		send(Message(TO_LOBBY_WINDOW).u32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ApplicationHWnd))).u32(window));
		flush();
		AuthorityLog("the game's window of X11 is 0x%x now", static_cast<unsigned>(window));
	}
#endif

#if !RTS_WEB
	/// How many pictures a second the screen shows, 60 when Windows does not say.
	static Int screenRefreshRate()
	{
		static Int s_rate = 0;
		if (s_rate == 0)
		{
			DEVMODEW mode;
			std::memset(&mode, 0, sizeof(mode));
			mode.dmSize = sizeof(mode);
			s_rate = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1 ? static_cast<Int>(mode.dmDisplayFrequency) : 60;
			AuthorityLog("the lobby draws %d pictures a second, as the screen", s_rate);
		}
		return s_rate;
	}
#endif

	// The load ends before the match shows: the server may still wait for the other players, and
	// its world is empty and black until it starts the match. The screen of the lobby stays over the
	// game, with the players and who is in, until the world came and a few seconds more.
	void coverMatchUntilItShows()
	{
		if (!m_coveringMatch || m_loading || !AuthoritativeClient::isMatchShown())
			return;
		const UnsignedInt now = timeGetTime();
		if (!m_matchShown)
		{
			m_matchShown = true;
			m_matchShownAt = now;
			AuthorityLog("the world of the match came, the lobby covers it %u more seconds", MATCH_COVER_AFTER_SHOWN_MS / 1000);
			return;
		}
		if (now - m_matchShownAt < MATCH_COVER_AFTER_SHOWN_MS)
			return;
		m_coveringMatch = false;
		if (m_connected)
			send(Message(TO_LOBBY_LOADING).u8(LOADING_MATCH_SHOWS));
		AuthorityLog("the match shows");
	}

	void onIntroDone()
	{
		m_introDone = true;
		// The end of the intro stops all drawing and hides the cursor until the main menu brings
		// both back. The lobby takes the place of the main menu, so it does that.
		TheWritableGlobalData->m_breakTheMovie = FALSE;
		TheMouse->setVisibility(TRUE);
		TheMouse->setCursor(Mouse::ARROW);
		AuthorityLog("the intro is over, the lobby takes the screen");
	}

	Bool isVisible() const
	{
		if (!m_introDone || !m_hasFrame)
			return FALSE;
		if (m_loading || m_coveringMatch)
			return TRUE;
		// During a match the lobby only shows the pages that the player opened from the game, over it.
		if (m_inMatch || AuthoritativeClient::isPuppetActive())
			return m_overlay;
		return TRUE;
	}

	Bool isOverlayShown() const { return m_overlay && isVisible(); }

	/// While the lobby shows, outside a match, while the match loads and in the first seconds after
	/// it, and over a running match with its pages, the game is silent: its sounds and music play on
	/// at the volume of the scripts, which here only the scripts of single player games would set,
	/// held at 0. They are heard again when the lobby goes.
	void quietWhileCovered()
	{
		if (TheAudio == nullptr)
			return;
		// Over the settings page the player hears the volumes he sets.
		const Bool covers = isShown() && !(m_overlay && m_overlayAudible && !m_loading && !m_coveringMatch);
		if (covers)
			TheAudio->setVolume(0.0f, AudioAffect_All);
		else if (m_quiet)
			TheAudio->setVolume(1.0f, AudioAffect_All);
		m_quiet = covers;
	}

	/// While the lobby shows, its cursor is the arrow of the system, not one of the game: the game
	/// draws none then, and the window asks for the arrow (WM_SETCURSOR). The arrow is set at once
	/// when the lobby comes, without waiting for the mouse to move.
	void systemCursorWhileShown()
	{
		const Bool shown = isShown();
#if !RTS_WEB
		if (shown && !m_cursorShown)
			::SetCursor(::LoadCursor(nullptr, IDC_ARROW));
#endif
		m_cursorShown = shown;
	}

	/// The game loop waits for the load of the match, so the lobby is served from here meanwhile:
	/// its frames come in, and the progress goes out.
	void loading(Int percent)
	{
		if (!m_connected)
			return;
		m_loading = true;
		quietWhileCovered();
		systemCursorWhileShown();
		percent = percent < 0 ? 0 : percent > 99 ? 99 : percent; // 100 is for the match that shows
		if (percent != m_loadPercent)
		{
			m_loadPercent = percent;
			send(Message(TO_LOBBY_LOADING).u8(static_cast<uint8_t>(percent)));
		}
		if (!receive())
		{
			AuthorityLog("the lobby closed the connection, the game quits");
			TheGameEngine->setQuitting(TRUE);
			return;
		}
		flush();
	}

	void loadingDone()
	{
		if (!m_loading)
			return;
		m_loading = false;
		m_loadPercent = -1;
		if (!m_connected)
			return;
		send(Message(TO_LOBBY_LOADING).u8(100));
		flush();
	}

	Bool showPage(LobbyFrontend::Page page)
	{
		if (!m_connected || !m_introDone)
			return FALSE;
#if !RTS_WEB
		// The benchmark of the shell has no menu over it: Esc stops it, as the STOP of its strip does.
		if (page == LobbyFrontend::PAGE_MENU && stopBenchmarkInGame("Esc"))
			return TRUE;
#endif
		if (page == LobbyFrontend::PAGE_SETTINGS)
			send(Message(TO_LOBBY_SETTINGS).text(readSettings()));
#if !RTS_WEB
		handOverTheFront(true);
#endif
		send(Message(TO_LOBBY_SHOW_PAGE).u8(static_cast<uint8_t>(page)));
		flush();
		AuthorityLog("the player opens page %d of the lobby", static_cast<int>(page));
		return TRUE;
	}

	void draw()
	{
		if (!m_sawFrame)
			drawSplash();
		else if (isVisible() && m_buffer != nullptr && m_buffer->valid())
			TheDisplay->drawVideoBuffer(m_buffer, 0, 0, TheDisplay->getWidth(), TheDisplay->getHeight());
#if !RTS_WEB
		if (s_shell)
		{
			drawPauseStrip();
			drawBenchmarkStrip();
		}
#endif
	}

#if !RTS_WEB
	/// Under the shell: the line that the player wrote in the game's chat line, to the lobby.
	void sendChatLine(const UnicodeString& text, Bool allies)
	{
		if (!m_connected || text.isEmpty())
			return;
		const int size = WideCharToMultiByte(CP_UTF8, 0, text.str(), -1, nullptr, 0, nullptr, nullptr);
		std::string utf8(size > 1 ? static_cast<size_t>(size - 1) : 0, '\0');
		if (size > 1)
			WideCharToMultiByte(CP_UTF8, 0, text.str(), -1, &utf8[0], size, nullptr, nullptr);
		send(Message(TO_LOBBY_CHAT).u8(allies ? 1 : 0).text(utf8));
		flush();
		AuthorityLog("the player writes a line of chat%s", allies ? " to the allies" : "");
	}

	/// Under the shell: the progress (done false) or the result of a benchmark, its JSON, to the lobby (14).
	void sendBenchmark(const std::string& json, Bool done)
	{
		if (!m_connected)
			return;
		send(Message(TO_LOBBY_BENCHMARK).u8(done ? 1 : 0).text(json));
		flush();
	}

	/// Under the shell the strip of a pause that a player asked for floats over the game, as the page draws it over the
	/// canvas (MatchOverlay.tsx PauseRequest): who asks, the votes and the time left, and AGREE for a player who may agree.
	void setPauseStrip(const std::string& lines)
	{
		UnicodeString strip;
		bool agree = false;
		const bool canVote = lines.compare(0, 6, "vote=1") == 0;
		size_t start = 0;
		while (start < lines.size())
		{
			size_t end = lines.find('\n', start);
			if (end == std::string::npos)
				end = lines.size();
			const std::string line = lines.substr(start, end - start);
			start = end + 1;
			if (line.compare(0, 8, "request=") != 0)
				continue;
			// by, seconds left, votes, votes needed, mine, name (tabs)
			int by = 0, seconds = 0, votes = 0, needed = 0, mine = 0;
			const size_t nameAt = line.find('\t', line.find('\t', line.find('\t', line.find('\t', line.find('\t', 8) + 1) + 1) + 1) + 1);
			if (std::sscanf(line.c_str() + 8, "%d\t%d\t%d\t%d\t%d", &by, &seconds, &votes, &needed, &mine) != 5 || nameAt == std::string::npos)
				break;
			const std::string name = line.substr(nameAt + 1);
			// TheSuperHackers @bugfix tedovichka 14/11/2026 A vector, not std::wstring, whose members libc++ has compiled
			// for a wchar_t of 4 bytes, while the browser port builds with 2-byte ones (HotkeySchemes.cpp).
			std::vector<WideChar> wide(name.size() + 1, 0);
			MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, &wide[0], static_cast<int>(wide.size()));
			wide.back() = 0;
			// As the page: the player's own vote, asked for or agreed to, has no AGREE.
			if (mine)
				strip.format(commandersText(CT_PAUSE_MINE), votes, needed, seconds);
			else
			{
				strip.format(commandersText(CT_PAUSE_THEIRS), &wide[0], votes, needed, seconds);
				agree = canVote;
			}
			break;
		}
		m_pauseAgree = agree;
		if (strip.compare(m_stripText) != 0)
		{
			m_stripText = strip;
			if (m_strip != nullptr)
				m_strip->setText(m_stripText);
		}
	}

	/// The page's .pause-strip.over-game: in the middle at the top, yellow, its dark text of 17 in the semibold, padding 8
	/// above and below, 24 before the text and 12 after, and AGREE (.btn.secondary, 180 by 44) 20 after the text.
	void drawPauseStrip()
	{
		m_agreeButton.width = 0;
		if (m_stripText.isEmpty() || !m_inMatch || m_loading || TheDisplay == nullptr)
			return;
		const bool made = m_strip != nullptr;
		if (!pageText(m_strip, LobbyFrontend::PAGE_FONT_SEMIBOLD, 17))
			return;
		if (!made)
			m_strip->setText(m_stripText);
		bool agree = false;
		if (m_pauseAgree && pageText(m_agreeText, LobbyFrontend::PAGE_FONT_BUTTON, 18))
		{
			if (m_agreeText->getTextLength() == 0)
				m_agreeText->setText(UnicodeString(commandersText(CT_PAUSE_AGREE)));
			agree = true;
		}
		Int textWidth = 0, textHeight = 0;
		m_strip->getSize(&textWidth, &textHeight);
		const Int buttonWidth = agree ? LobbyFrontend::cssPixels(180) : 0;
		const Int buttonHeight = agree ? LobbyFrontend::cssPixels(44) : 0;
		const Int paddingEnd = LobbyFrontend::cssPixels(12);
		// The line of the text is 1.35 of its size high (the body's line-height).
		const Int height = 2 * LobbyFrontend::cssPixels(8) + MAX(MAX(textHeight, LobbyFrontend::cssPixels(17 * 1.35f)), buttonHeight);
		const Int width = LobbyFrontend::cssPixels(24) + textWidth + (agree ? LobbyFrontend::cssPixels(20) + buttonWidth : 0) + paddingEnd;
		const Int x = (TheDisplay->getWidth() - width) / 2;
		const Int y = LobbyFrontend::cssPixels(12);
		LobbyFrontend::drawBox(x, y, width, height, 0, PAGE_PAUSE_STRIP, NO_COLOR);
		m_strip->draw(x + LobbyFrontend::cssPixels(24), y + (height - textHeight) / 2, PAGE_ON_ACCENT, NO_COLOR);
		if (agree)
			drawPageButton(m_agreeButton, m_agreeText, x + width - paddingEnd - buttonWidth, y + (height - buttonHeight) / 2,
				buttonWidth, buttonHeight);
	}

	// TheSuperHackers @feature tedovichka 10/11/2026 The benchmark of the shell (runBenchmark) plays in the game's window,
	// which lies over the page: the strip that the page draws over the canvas of the browser, with the time left, the frames
	// a second and STOP, was never seen in the native client. The game draws the same strip over the run, with the same
	// numbers (the progress it sends the shell once a second) and its own STOP for the mouse. STOP and Esc stop the run as
	// Esc always did: the shell hears the menu asked for (9) and makes the game leave the run.

	/// The run of a recording that the shell started, which has the strip.
	bool benchmarkStripShown() const
	{
		return s_shell && m_benchmarkRun && m_inMatch && AuthoritativeClient::isRecordedBenchmark();
	}

	/// How far the run is, from the JSON of its progress (AuthoritativeClient: "seconds", "of", "fps"), for the strip.
	void benchmarkProgress(const char* json)
	{
		const auto number = [json](const char* key, Real& out) {
			const char* at = std::strstr(json, key);
			if (at == nullptr)
				return false;
			at += std::strlen(key);
			char* end = nullptr;
			const double value = std::strtod(at, &end);
			if (end == at)
				return false;
			out = static_cast<Real>(value);
			return true;
		};
		Real seconds = 0.0f, of = 0.0f, fps = 0.0f;
		if (!number("\"seconds\":", seconds) || !number("\"of\":", of) || !number("\"fps\":", fps))
			return;
		m_benchProgress = true;
		m_benchSeconds = seconds;
		m_benchOf = of;
		m_benchFps = fps;
	}

	/// The line of the strip, as the page has it (Settings.tsx BenchmarkStrip): stopping, loading, finishing, or the time
	/// left and the frames a second. left: the whole seconds left, -1 before the first progress.
	UnicodeString benchmarkLine(Int& left) const
	{
		left = -1;
		UnicodeString line;
		if (m_benchStopping)
			line = commandersText(CT_BENCH_STOPPING);
		else if (!m_benchProgress)
			line = commandersText(CT_BENCH_LOADING);
		else
		{
			left = MAX(0, static_cast<Int>(std::ceil(m_benchOf - m_benchSeconds)));
			if (left == 0)
				line = commandersText(CT_BENCH_FINISHING);
			else
			{
				UnicodeString clock;
				clock.format(L"%d:%02d", left / 60, left % 60);
				line.format(commandersText(CT_BENCH_LEFT), clock.str(), static_cast<Int>(m_benchFps + 0.5f));
			}
		}
		return line;
	}

	/// The page's .pause-strip.over-game.bench-strip: in the middle at the top, var(--raised) with a border of the accent and
	/// var(--text), its text of 17 in the semibold, at least 48 high (the border inside, box-sizing: border-box), padding
	/// 8 above and below, 24 before the text and 12 after; STOP (.btn.secondary.small: 36 high, its label of 14 in the
	/// regular, 12 on either side of it) 20 after the text, none once the run stops or finishes. Where STOP is goes to
	/// stripClick.
	void drawBenchmarkStrip()
	{
		m_stopButton.width = 0;
		if (!benchmarkStripShown() || m_loading || TheDisplay == nullptr)
			return;
		if (!pageText(m_benchText, LobbyFrontend::PAGE_FONT_SEMIBOLD, 17) || !pageText(m_benchStopText, LobbyFrontend::PAGE_FONT_TEXT, 14))
			return;
		if (m_benchStopText->getTextLength() == 0)
			m_benchStopText->setText(UnicodeString(commandersText(CT_BENCH_STOP)));
		Int left = -1;
		const UnicodeString line = benchmarkLine(left);
		if (line.compare(m_benchLine) != 0 || m_benchText->getTextLength() == 0)
		{
			m_benchLine = line;
			m_benchText->setText(m_benchLine);
		}
		const bool stop = !m_benchStopping && left != 0;
		Int textWidth = 0, textHeight = 0;
		m_benchText->getSize(&textWidth, &textHeight);
		Int labelWidth = 0, labelHeight = 0;
		m_benchStopText->getSize(&labelWidth, &labelHeight);
		const Int border = 1;
		const Int paddingEnd = LobbyFrontend::cssPixels(12);
		const Int stopWidth = stop ? 2 * border + 2 * LobbyFrontend::cssPixels(12) + labelWidth : 0;
		const Int stopHeight = stop ? LobbyFrontend::cssPixels(36) : 0;
		const Int content = MAX(MAX(textHeight, LobbyFrontend::cssPixels(17 * 1.35f)), stopHeight);
		const Int height = MAX(LobbyFrontend::cssPixels(48), 2 * border + 2 * LobbyFrontend::cssPixels(8) + content);
		const Int width = 2 * border + LobbyFrontend::cssPixels(24) + textWidth + (stop ? LobbyFrontend::cssPixels(20) + stopWidth : 0) + paddingEnd;
		const Int x = (TheDisplay->getWidth() - width) / 2;
		const Int y = LobbyFrontend::cssPixels(12);
		LobbyFrontend::drawBox(x, y, width, height, 0, PAGE_RAISED, PAGE_ACCENT);
		m_benchText->draw(x + border + LobbyFrontend::cssPixels(24), y + (height - textHeight) / 2, PAGE_TEXT, NO_COLOR);
		if (stop)
			drawPageButton(m_stopButton, m_benchStopText, x + width - border - paddingEnd - stopWidth, y + (height - stopHeight) / 2,
				stopWidth, stopHeight);
	}

	/// The left button on a button of the strips (STOP of the benchmark, AGREE of a pause): down and up on the same one
	/// press it, and the game hears nothing of a click that went down on one. The mouse over a button lights it, and the game
	/// follows the mouse as ever. The game takes the mouse where the window has it (Win32Mouse), and so do the buttons.
	/// TRUE when the message was theirs.
	Bool stripClick(UINT message, LPARAM lParam)
	{
		if (message != WM_MOUSEMOVE && message != WM_LBUTTONDOWN && message != WM_LBUTTONDBLCLK && message != WM_LBUTTONUP)
			return FALSE;
		const Int x = static_cast<short>(LOWORD(lParam));
		const Int y = static_cast<short>(HIWORD(lParam));
		StripButton* const buttons[] = { &m_stopButton, &m_agreeButton };
		if (message == WM_MOUSEMOVE)
		{
			for (StripButton* button : buttons)
				button->hover = button->contains(x, y);
			return FALSE;
		}
		if (message != WM_LBUTTONUP)
		{
			for (StripButton* button : buttons)
			{
				if (button->contains(x, y))
				{
					button->pressed = true;
					return TRUE;
				}
			}
			return FALSE;
		}
		for (StripButton* button : buttons)
		{
			if (!button->pressed)
				continue;
			button->pressed = false;
			if (button->contains(x, y))
			{
				if (button == &m_stopButton)
					stopBenchmarkInGame("its STOP");
				else
					agreeToPause();
			}
			return TRUE;
		}
		return FALSE;
	}

	/// AGREE of the pause strip: the vote of the page's AGREE (frontend.vote('pause'): 2, for the pause, -1).
	void agreeToPause()
	{
		if (!m_pauseAgree || !m_inMatch || m_loading)
			return;
		AuthoritativeClient::vote(2, -1);
		AuthorityLog("the player agrees to the pause on its strip");
	}

	/// The player stops the shell's benchmark in the game, with Esc or the strip's STOP: the shell hears the menu asked for,
	/// as Esc always told it, and ends the run with Leave Match; the strip says it stops meanwhile. FALSE when no such run
	/// plays.
	bool stopBenchmarkInGame(const char* how)
	{
		if (!benchmarkStripShown())
			return false;
		if (m_benchStopping)
			return true;
		m_benchStopping = true;
		m_stopButton.pressed = false;
		handOverTheFront(true);
		send(Message(TO_LOBBY_SHOW_PAGE).u8(static_cast<uint8_t>(LobbyFrontend::PAGE_MENU)));
		flush();
		AuthorityLog("the player stops the benchmark with %s", how);
		return true;
	}
#endif

	/// The lobby or, until its first picture comes, its splash is on the screen.
	Bool isShown() const { return !m_sawFrame || isVisible(); }

#if RTS_WEB || RTS_ANDROID || RTS_MACOS
	// The browser has neither the window nor the pictures of the lobby: the page has the mouse, the keys
	// and the HTML of the lobby over the game. Nor has the Android app, whose shell shows the lobby until the match shows.
	void drawSplash() {}
#endif
#if RTS_WEB
	Bool handleWindowMessage(HWND, UINT, WPARAM, LPARAM) { return FALSE; }
#else
#if !RTS_ANDROID && !RTS_MACOS
	/// Until the first picture of the lobby comes, the renderer shows the splash that the window
	/// showed before it took the screen: no black and nothing of the game in between.
	void drawSplash()
	{
		const Int width = TheDisplay->getWidth();
		const Int height = TheDisplay->getHeight();
		if (width <= 0 || height <= 0)
			return;
		if (m_splash == nullptr || m_splash->width() != static_cast<UnsignedInt>(width) || m_splash->height() != static_cast<UnsignedInt>(height))
		{
			delete m_splash;
			m_splash = TheDisplay->createVideoBuffer();
			if (m_splash == nullptr || !m_splash->allocate(width, height) || !paintSplash(m_splash, width, height))
			{
				delete m_splash;
				m_splash = nullptr;
				return;
			}
		}
		TheDisplay->drawVideoBuffer(m_splash, 0, 0, width, height);
	}

	/// The splash as the window paints it, through a picture of the size of the screen.
	static bool paintSplash(VideoBuffer* buffer, Int width, Int height)
	{
		BITMAPINFO info = {};
		info.bmiHeader.biSize = sizeof(info.bmiHeader);
		info.bmiHeader.biWidth = width;
		info.bmiHeader.biHeight = -height; // rows from the top
		info.bmiHeader.biPlanes = 1;
		info.bmiHeader.biBitCount = 32;
		info.bmiHeader.biCompression = BI_RGB;
		void* bits = nullptr;
		HDC screen = ::GetDC(nullptr);
		HBITMAP picture = ::CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
		HDC dc = ::CreateCompatibleDC(screen);
		::ReleaseDC(nullptr, screen);
		bool painted = false;
		if (picture != nullptr && bits != nullptr && dc != nullptr)
		{
			HGDIOBJ previous = ::SelectObject(dc, picture);
			const RECT rect = { 0, 0, width, height };
			LobbyFrontend::paintSplash(dc, rect);
			::GdiFlush();
			uint8_t* target = static_cast<uint8_t*>(buffer->lock());
			if (target != nullptr)
			{
				const uint8_t* rows = static_cast<const uint8_t*>(bits);
				for (Int row = 0; row < height; ++row)
					copyRow(buffer, target + (buffer->yPos() + row) * buffer->pitch(), buffer->xPos(), rows + row * width * 4, width);
				buffer->unlock();
				painted = true;
			}
			::SelectObject(dc, previous);
		}
		if (dc != nullptr)
			::DeleteDC(dc);
		if (picture != nullptr)
			::DeleteObject(picture);
		return painted;
	}
#endif

	Bool handleWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
	{
#if !RTS_WEB
		// The keys of the game's child window go to its keyboard; the window handles them as well, as text for instance.
		if (s_shellKeyboard != nullptr)
			s_shellKeyboard->feed(message, wParam, lParam);
		if (s_shell)
		{
			// A press of a mouse button outside the chat line leaves it, as a click into the game leaves the page's line;
			// the press goes on to the game.
			if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_LBUTTONDBLCLK
				|| message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDBLCLK)
				InGameChatClickAt(static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
			// A click on a button of the strips (STOP, AGREE) is the strip's.
			if (stripClick(message, lParam))
				return TRUE;
		}
#endif
		// The shell has the mouse and the keys of its own window: the game keeps its own.
		if (s_shell || !isVisible())
			return FALSE;
		const Bool handled = handleInput(window, message, wParam, lParam);
		// The input goes to the lobby at once, not at the end of the frame.
		flush();
		return handled;
	}

	Bool handleInput(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
	{
		switch (message)
		{
			case WM_SETCURSOR:
			{
				if (LOWORD(lParam) != HTCLIENT)
					return FALSE;
				::SetCursor(::LoadCursor(nullptr, IDC_ARROW));
				return TRUE;
			}
			case WM_MOUSEMOVE:
			{
				Int x, y;
				toScreen(window, static_cast<Int>(static_cast<short>(LOWORD(lParam))), static_cast<Int>(static_cast<short>(HIWORD(lParam))), x, y);
				send(Message(TO_LOBBY_MOUSE_MOVE).i16(x).i16(y));
				return FALSE; // The game follows the mouse, which it needs when the lobby goes.
			}
			case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: return mouseButton(window, 0, true, lParam);
			case WM_LBUTTONUP: return mouseButton(window, 0, false, lParam);
			case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: return mouseButton(window, 1, true, lParam);
			case WM_RBUTTONUP: return mouseButton(window, 1, false, lParam);
			case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK: return mouseButton(window, 2, true, lParam);
			case WM_MBUTTONUP: return mouseButton(window, 2, false, lParam);
			case WM_MOUSEWHEEL:
			{
				// The wheel comes in screen coordinates.
				POINT point;
				point.x = static_cast<short>(LOWORD(lParam));
				point.y = static_cast<short>(HIWORD(lParam));
				ScreenToClient(window, &point);
				Int x, y;
				toScreen(window, point.x, point.y, x, y);
				send(Message(TO_LOBBY_WHEEL).i16(x).i16(y).i16(static_cast<short>(HIWORD(wParam))));
				return TRUE;
			}
			case WM_KEYDOWN:
			case WM_KEYUP:
			{
				const uint8_t modifiers = static_cast<uint8_t>((GetKeyState(VK_SHIFT) < 0 ? 1 : 0) | (GetKeyState(VK_CONTROL) < 0 ? 2 : 0)
					| (GetKeyState(VK_MENU) < 0 ? 4 : 0));
				send(Message(TO_LOBBY_KEY).u16(static_cast<uint16_t>(wParam)).u8(message == WM_KEYDOWN ? 1 : 0).u8(modifiers));
				return TRUE;
			}
			case WM_CHAR:
				send(Message(TO_LOBBY_TEXT).u16(static_cast<uint16_t>(wParam)));
				return TRUE;
		}
		return FALSE;
	}
#endif

private:
	bool connect()
	{
#if RTS_WEB
		m_connected = true;
#else
		WSADATA data;
		if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
			return false;
		m_socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (m_socket == INVALID_SOCKET)
			return false;
		sockaddr_in address;
		std::memset(&address, 0, sizeof(address));
		address.sin_family = AF_INET;
		address.sin_port = htons(m_port);
		address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (::connect(m_socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
		{
			AuthorityLog("cannot reach the lobby on port %u", static_cast<unsigned>(m_port));
			return false;
		}
		// Input goes out at once, and the game never waits for the lobby.
		BOOL noDelay = TRUE;
		setsockopt(m_socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
		u_long nonBlocking = 1;
		ioctlsocket(m_socket, FIONBIO, &nonBlocking);
		m_connected = true;
#endif

		m_width = TheDisplay->getWidth();
		m_height = TheDisplay->getHeight();
		// The checksum of the data of the game, which the lobby compares with that of its servers.
		Message hello(TO_LOBBY_HELLO);
		hello.u32(PROTOCOL_VERSION).u16(static_cast<uint16_t>(m_width)).u16(static_cast<uint16_t>(m_height)).u32(TheGlobalData->m_iniCRC);
#if !RTS_WEB
		// The shell tells the page what the engine page tells it: the protocol of the servers and the rate of the logic.
		if (s_shell)
		{
			hello.u32(AuthoritativeClient::getProtocolVersion()).u32(static_cast<uint32_t>(LOGICFRAMES_PER_SECOND));
			// With -parentWindow, the game's window, which the shell takes into its own: its HWND, and its window of X11
			// under Wine.
			if (LobbyFrontend::isWindowEmbedded())
			{
				m_reportedX11Window = x11WindowOf(ApplicationHWnd);
				hello.u32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ApplicationHWnd))).u32(m_reportedX11Window);
			}
		}
#endif
		send(hello);
		// The lobby has a settings page of its own, outside of matches too.
		send(Message(TO_LOBBY_SETTINGS).text(readSettings()));
#if RTS_WEB
		AuthorityLog("the page is the lobby, the screen is %d x %d", m_width, m_height);
#else
		AuthorityLog("connected to the lobby on port %u, the screen is %d x %d", static_cast<unsigned>(m_port), m_width, m_height);
#endif
		return true;
	}

	/// Reads what arrived and handles complete messages. Returns false when the connection is gone.
	bool receive()
	{
#if RTS_WEB
		while (!m_fromPage.empty())
		{
			const std::vector<uint8_t> message = m_fromPage.front();
			m_fromPage.pop_front();
			handle(message[0], message.data() + 1, static_cast<uint32_t>(message.size() - 1));
		}
		return true;
#else
		size_t read = 0;
		char chunk[256 * 1024];
		while (read < MAX_READ_PER_UPDATE)
		{
			const int count = recv(m_socket, chunk, sizeof(chunk), 0);
			if (count == 0)
				return false;
			if (count < 0)
			{
				if (WSAGetLastError() == WSAEWOULDBLOCK)
					break;
				return false;
			}
			m_in.insert(m_in.end(), chunk, chunk + count);
			read += static_cast<size_t>(count);
		}

		size_t offset = 0;
		while (m_in.size() - offset >= 5)
		{
			const uint32_t length = readU32(&m_in[offset]);
			if (length == 0 || length > MAX_MESSAGE_SIZE)
				return false;
			if (m_in.size() - offset - 4 < length)
				break;
			handle(m_in[offset + 4], &m_in[offset + 5], length - 1);
			offset += 4 + length;
		}
		m_in.erase(m_in.begin(), m_in.begin() + static_cast<std::ptrdiff_t>(offset));
		return true;
#endif
	}

	void handle(uint8_t type, const uint8_t* payload, uint32_t size)
	{
		switch (type)
		{
			case TO_GAME_FRAME:
				applyFrame(payload, size);
				break;
			case TO_GAME_START_MATCH:
				startMatch(std::string(reinterpret_cast<const char*>(payload), size));
				break;
			case TO_GAME_QUIT:
				TheGameEngine->setQuitting(TRUE);
				break;
			case TO_GAME_LEAVE_MATCH:
				if (m_loading)
					m_leaveAfterLoad = true; // A load is not stopped halfway
				else if (m_inMatch)
					AuthoritativeClient::abandon();
				break;
			case TO_GAME_OVERLAY:
				if (size >= 1)
				{
					m_overlayAudible = payload[0] == 2;
					setOverlay(payload[0] != 0 && m_inMatch);
#if !RTS_WEB
					if (payload[0] == 0)
						handOverTheFront(false);
#endif
				}
				break;
			case TO_GAME_SETTINGS:
				applySettings(std::string(reinterpret_cast<const char*>(payload), size));
				// The page shows what the game took: a detail level sets the details.
				send(Message(TO_LOBBY_SETTINGS).text(readSettings()));
				break;
			case TO_GAME_SURRENDER:
				if (m_loading)
					m_surrenderAfterLoad = true;
				else if (m_inMatch)
				{
					setOverlay(false);
					AuthoritativeClient::surrender();
				}
				break;
			case TO_GAME_CHAT:
				if (m_inMatch && !m_loading)
					showChatLine(payload, size);
				break;
			case TO_GAME_VOTE:
				if (size >= 2 && m_inMatch && !m_loading)
					AuthoritativeClient::vote(payload[0], static_cast<int8_t>(payload[1]));
				break;
			case TO_GAME_MAPS_CHANGED:
				// TheSuperHackers @feature tedovichka 03/11/2026 As web_maps_changed of the browser port.
				if (TheMapCache != nullptr && !m_inMatch)
					TheMapCache->updateCache();
				break;
#if !RTS_WEB
			case TO_GAME_PLACE:
				// The game's window where the shell has it: over its page, in the shell's window.
				if (size >= 8 && LobbyFrontend::isWindowEmbedded() && ApplicationHWnd != nullptr)
				{
					const Int x = static_cast<int16_t>(readU16(payload));
					const Int y = static_cast<int16_t>(readU16(payload + 2));
					const Int width = readU16(payload + 4);
					const Int height = readU16(payload + 6);
					::SetWindowPos(ApplicationHWnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
					// Where it went, in the coordinates of Windows: a place off the shell's page shows here (9 Nov 2026,
					// the Linux shell sent the place of X11 and Wine put the game 531 pixels down).
					RECT placed = {};
					::GetWindowRect(ApplicationHWnd, &placed);
					AuthorityLog("the shell places the game's window at %d,%d %dx%d: it is at %d,%d %dx%d", x, y, width, height,
						static_cast<Int>(placed.left), static_cast<Int>(placed.top), static_cast<Int>(placed.right - placed.left),
						static_cast<Int>(placed.bottom - placed.top));
					m_placeWidth = width;
					m_placeHeight = height;
					m_placeWaitSaid = false;
					followPlace();
				}
				break;
			case TO_GAME_FOCUS:
				// The shell's window came back to the front while the match shows: the game takes the keys again.
				if (m_windowShown)
					takeFocus();
				break;
#endif
			case TO_GAME_PIXEL_RATIO:
				// The device pixels of a CSS pixel of the page, for what the game draws in the page's place under the shell.
				if (size >= 2)
				{
					const Real ratio = readU16(payload) / 100.0f;
					if (ratio >= 0.5f && ratio <= 4.0f && ratio != s_cssScale)
					{
						s_cssScale = ratio;
						AuthorityLog("the lobby's page draws %.2f pixels a CSS pixel", static_cast<double>(ratio));
					}
				}
				break;
		}
	}

public:
	void showWaiting(const AsciiString& lines)
	{
		if (!m_connected || !m_inMatch)
			return;
#if !RTS_WEB
		// Under the shell the lobby may cover the match with its page of the pause: it may take the front.
		if (s_shell)
		{
			setPauseStrip(std::string(lines.str()));
			if (!lines.isEmpty())
				::AllowSetForegroundWindow(ASFW_ANY);
		}
#endif
		send(Message(TO_LOBBY_WAITING).text(std::string(lines.str())));
		flush();
	}

#if RTS_WEB
	/// A message of the page, handled at once, between two frames: the lobby keeps the engine still
	/// while the player is in it, and its settings take effect all the same. Before the engine is up,
	/// in the first update.
	void receiveFromPage(uint8_t type, const uint8_t* payload, uint32_t size)
	{
		std::vector<uint8_t> message(1, type);
		message.insert(message.end(), payload, payload + size);
		m_fromPage.push_back(message);
		if (m_connected)
			receive();
	}

	/// The engine is up: the lobby hears of it at once, whether or not frames follow.
	void greet()
	{
		if (!m_connected)
			connect();
	}
#endif

	bool startMatch(std::string path)
	{
#if !RTS_WEB && !RTS_ANDROID && !RTS_MACOS
		// Wine maps the root of the Unix file system to drive Z. The Android app's engine runs on the system of its shell.
		if (!path.empty() && path[0] == '/')
			path = "Z:" + path;
#endif
		if (TheGameLogic->isInGame() || TheGameLogic->isLoadingMap())
		{
			matchEnded(MATCH_END_FAILED);
			return false;
		}
		AuthorityLog("the lobby starts a match with \"%s\"", path.c_str());
		AuthoritativeClient::request(path.c_str());
		if (AuthoritativeClient::startGame())
		{
			m_inMatch = true;
			m_coveringMatch = true;
			m_matchShown = false;
#if RTS_WEB
			// The page starts the engine of a recording's run at its detail level and silent (--detail, --mute); a run that
			// a game server plays is in this engine as it is.
			if (!AuthoritativeClient::isRecordedBenchmark())
				beginBenchmarkRun();
#else
			if (s_shell)
				beginBenchmarkRun();
#endif
			return true;
		}
		matchEnded(MATCH_END_FAILED);
		return false;
	}

private:

	// TheSuperHackers @feature tedovichka 04/11/2026 The benchmark of the native client, which the shell starts as a match
	// of its own (the config of a recording, AuthoritativeClient.h) in this engine, which goes on after it: as the engine
	// that the page of the browser starts for the run, it plays at the detail level the run asks for and without sound, and
	// the player's detail level and sound come back once it ends. Options.ini keeps the player's all along. The same for
	// the benchmark that a game server plays, in the browser too, whose engine does not start again for it.
	void beginBenchmarkRun()
	{
		resetBenchmarkStrip();
		if (!AuthoritativeClient::isBenchmark())
			return;
		m_benchmarkRun = true;
		m_settingsBeforeRun = readSettings();
		const Int detail = AuthoritativeClient::getBenchmarkDetail();
		if (detail >= STATIC_GAME_LOD_LOW && detail <= STATIC_GAME_LOD_VERY_HIGH && TheGameLODManager != nullptr)
		{
			TheGameLODManager->setStaticLODLevel(static_cast<StaticGameLODLevel>(detail));
			s_detailOfRun = TRUE;
		}
		if (TheAudio != nullptr)
		{
			for (int i = 0; i < BENCHMARK_SOUNDS; ++i)
				m_soundBeforeRun[i] = TheAudio->isOn(BENCHMARK_SOUND[i]);
			TheAudio->setOn(false, AudioAffect_All);
		}
		AuthorityLog("a benchmark: no sound, the detail level %s", TheGameLODManager != nullptr
			? TheGameLODManager->getStaticGameLODLevelName(TheGameLODManager->getStaticLODLevel()) : "?");
	}

	/// The strip of the shell's benchmark (drawBenchmarkStrip) as before any run.
	void resetBenchmarkStrip()
	{
		m_benchProgress = false;
		m_benchStopping = false;
		m_stopButton = StripButton();
	}

	void endBenchmarkRun()
	{
		resetBenchmarkStrip();
		if (!m_benchmarkRun)
			return;
		m_benchmarkRun = false;
		if (TheAudio != nullptr)
		{
			for (int i = 0; i < BENCHMARK_SOUNDS; ++i)
				TheAudio->setOn(m_soundBeforeRun[i], BENCHMARK_SOUND[i]);
		}
		if (s_detailOfRun)
		{
			s_detailOfRun = FALSE;
			applySettings(m_settingsBeforeRun);
		}
		AuthorityLog("the benchmark is over: the sound and the detail level %s of the player again", TheGameLODManager != nullptr
			? TheGameLODManager->getStaticGameLODLevelName(TheGameLODManager->getStaticLODLevel()) : "?");
	}

	void setOverlay(bool shown)
	{
		if (shown == m_overlay)
			return;
		m_overlay = shown;
		// The game's cursor may show an order. Over the lobby it is an arrow.
		if (shown)
			TheMouse->setCursor(Mouse::ARROW);
		AuthorityLog(shown ? "the lobby covers the match" : "back in the match");
	}

#if !RTS_WEB
	/// TheSuperHackers @bugfix tedovichka 09/11/2026 The resolution of the game at the size of its window, as the canvas
	/// of the browser has it (web_set_resolution of the web port): the engine draws at its resolution and Windows shows the
	/// picture stretched to its window, so a window of another size than the screen the shell started it with (a window not
	/// over the whole screen, a turned monitor) showed the game squeezed and the control bar pulled apart. Outside a match
	/// only, as the options of the game change it: a size that came in a match takes effect at its end.
	void followPlace()
	{
		if (m_placeWidth < 640 || m_placeHeight < 480 || TheDisplay == nullptr || TheGameLogic == nullptr || TheGlobalData == nullptr)
			return;
		const Int width = m_placeWidth;
		const Int height = m_placeHeight;
		if (TheGlobalData->m_xResolution == width && TheGlobalData->m_yResolution == height)
			return;
		if (m_inMatch || m_loading || TheGameLogic->isLoadingMap() || (TheGameLogic->isInGame() && !TheGameLogic->isInShellGame()))
		{
			if (!m_placeWaitSaid)
				AuthorityLog("the game's window is %dx%d, the resolution %dx%d until the match is over", width, height,
					TheGlobalData->m_xResolution, TheGlobalData->m_yResolution);
			m_placeWaitSaid = true;
			return;
		}
		if (!TheDisplay->setDisplayMode(width, height, TheDisplay->getBitDepth(), TheDisplay->getWindowed()))
		{
			AuthorityLog("the resolution %dx%d of the game's window did not take", width, height);
			m_placeWidth = 0;
			m_placeHeight = 0;
			return;
		}
		TheWritableGlobalData->m_xResolution = width;
		TheWritableGlobalData->m_yResolution = height;
		if (TheTacticalView != nullptr)
			TheTacticalView->forceRedraw();
		TheHeaderTemplateManager->onResolutionChanged();
		TheMouse->onResolutionChanged();
		TheShell->recreateWindowLayouts();
		TheInGameUI->recreateControlBar();
		TheInGameUI->refreshCustomUiResources();
		AuthorityLog("the resolution follows the game's window: %dx%d", width, height);
	}
#endif

	void matchEnded(MatchEnd reason, UnsignedInt serverChecksum = 0)
	{
		endBenchmarkRun();
		m_inMatch = false;
		m_stripText.clear();
		m_pauseAgree = false;
		m_agreeButton = StripButton();
		m_overlay = false;
		m_loading = false;
		m_coveringMatch = false;
		m_loadPercent = -1;
		m_leaveAfterLoad = false;
		m_surrenderAfterLoad = false;
		TheMouse->setCursor(Mouse::ARROW);
		Message ended(TO_LOBBY_MATCH_ENDED);
		ended.u8(static_cast<uint8_t>(reason));
		if (reason == MATCH_END_GAME_DATA)
			ended.u32(serverChecksum).u32(TheGlobalData->m_iniCRC);
		else if (reason == MATCH_END_FRAME_RATE)
			ended.u32(serverChecksum).u32(static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND));
		else if (reason == MATCH_END_PROTOCOL)
			ended.u32(serverChecksum).u32(AuthoritativeClient::getProtocolVersion());
#if !RTS_WEB
		else if (reason == MATCH_END_NORMAL && s_shell)
		{
			// The shell gives the lobby the reason of the engine page: after a lost connection it joins the match again.
			Int own = 0;
			const uint8_t how = AuthoritativeClient::takeConnectionLoss() ? MATCH_ENDED_CONNECTION_LOST
				: (own = AuthoritativeClient::takeOwnLeave()) != 0 ? (own == 2 ? MATCH_ENDED_SURRENDERED : MATCH_ENDED_LEFT)
				: MATCH_ENDED_BY_SERVER;
			ended.u8(how);
		}
		if (s_shell)
			showWindowWhileTheMatchShows();
#endif
		send(ended);
		if (reason == MATCH_END_GAME_DATA)
			AuthorityLog("back in the lobby: the server has the data of the game with the checksum %08X, ours %08X", serverChecksum, TheGlobalData->m_iniCRC);
		else if (reason == MATCH_END_FRAME_RATE)
			AuthorityLog("back in the lobby: the server steps %u frames of the logic a second, this engine %d", serverChecksum, LOGICFRAMES_PER_SECOND);
		else if (reason == MATCH_END_PROTOCOL)
			AuthorityLog("back in the lobby: the server speaks protocol %u, this engine %u: the site was updated", serverChecksum, AuthoritativeClient::getProtocolVersion());
		else
			AuthorityLog(reason == MATCH_END_FAILED ? "back in the lobby: the match could not start" : "back in the lobby");
	}

	void applyFrame(const uint8_t* payload, uint32_t size)
	{
		if (size < 12)
			return;
		const UnsignedInt fullWidth = readU16(payload);
		const UnsignedInt fullHeight = readU16(payload + 2);
		const UnsignedInt x = readU16(payload + 4);
		const UnsignedInt y = readU16(payload + 6);
		const UnsignedInt w = readU16(payload + 8);
		const UnsignedInt h = readU16(payload + 10);
		if (fullWidth == 0 || fullHeight == 0 || x + w > fullWidth || y + h > fullHeight || size - 12 != w * h * 4)
			return;

		if (m_buffer == nullptr || !m_buffer->valid() || m_buffer->width() != fullWidth || m_buffer->height() != fullHeight)
		{
			delete m_buffer;
			m_buffer = TheDisplay->createVideoBuffer();
			if (m_buffer == nullptr || !m_buffer->allocate(fullWidth, fullHeight))
			{
				delete m_buffer;
				m_buffer = nullptr;
				return;
			}
			m_hasFrame = false;
		}

		uint8_t* bits = static_cast<uint8_t*>(m_buffer->lock());
		if (bits == nullptr)
			return;
		const UnsignedInt pitch = m_buffer->pitch();
		const uint8_t* source = payload + 12;
		for (UnsignedInt row = 0; row < h; ++row)
		{
			uint8_t* target = bits + (m_buffer->yPos() + y + row) * pitch;
			const uint8_t* line = source + row * w * 4;
			copyRow(m_buffer, target, m_buffer->xPos() + x, line, w);
		}
		m_buffer->unlock();
		// The lobby sends the whole screen first, so from here on the buffer holds a complete picture.
		if (x == 0 && y == 0 && w == fullWidth && h == fullHeight && !m_hasFrame)
		{
			m_hasFrame = true;
			m_sawFrame = true;
			delete m_splash;
			m_splash = nullptr;
			AuthorityLog("the lobby picture arrived, %u x %u, buffer format %d", fullWidth, fullHeight, static_cast<int>(m_buffer->format()));
		}
	}

	static void copyRow(VideoBuffer* buffer, uint8_t* target, UnsignedInt x, const uint8_t* bgra, UnsignedInt count)
	{
		switch (buffer->format())
		{
			case VideoBuffer::TYPE_X8R8G8B8:
				std::memcpy(target + x * 4, bgra, count * 4);
				break;
			case VideoBuffer::TYPE_R8G8B8:
				for (UnsignedInt i = 0; i < count; ++i)
					std::memcpy(target + (x + i) * 3, bgra + i * 4, 3);
				break;
			case VideoBuffer::TYPE_R5G6B5:
				for (UnsignedInt i = 0; i < count; ++i)
				{
					const uint8_t* p = bgra + i * 4;
					const uint16_t pixel = static_cast<uint16_t>(((p[2] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[0] >> 3));
					std::memcpy(target + (x + i) * 2, &pixel, 2);
				}
				break;
			case VideoBuffer::TYPE_X1R5G5B5:
				for (UnsignedInt i = 0; i < count; ++i)
				{
					const uint8_t* p = bgra + i * 4;
					const uint16_t pixel = static_cast<uint16_t>(0x8000 | ((p[2] >> 3) << 10) | ((p[1] >> 3) << 5) | (p[0] >> 3));
					std::memcpy(target + (x + i) * 2, &pixel, 2);
				}
				break;
			default:
				break;
		}
	}

#if !RTS_WEB
	Bool mouseButton(HWND window, uint8_t button, bool down, LPARAM lParam)
	{
		Int x, y;
		toScreen(window, static_cast<Int>(static_cast<short>(LOWORD(lParam))), static_cast<Int>(static_cast<short>(HIWORD(lParam))), x, y);
		send(Message(TO_LOBBY_MOUSE_BUTTON).u8(button).u8(down ? 1 : 0).i16(x).i16(y));
		// The lobby keeps getting the mouse while a button is held, also outside the window.
		if (down)
			SetCapture(window);
		else
			ReleaseCapture();
		return TRUE;
	}

	/// The lobby draws at the size of the screen, which a scaled window may differ from.
	void toScreen(HWND window, Int clientX, Int clientY, Int& x, Int& y) const
	{
		RECT client;
		GetClientRect(window, &client);
		const Int clientWidth = client.right - client.left;
		const Int clientHeight = client.bottom - client.top;
		x = clientWidth > 0 ? clientX * m_width / clientWidth : clientX;
		y = clientHeight > 0 ? clientY * m_height / clientHeight : clientY;
	}
#endif

	void send(Message& message)
	{
		const std::vector<uint8_t>& bytes = message.finish();
#if RTS_WEB
		// Each message goes to the page at once, as its type and payload.
		web_frontend_send(bytes[4], bytes.data() + 5, static_cast<int>(bytes.size() - 5));
#else
		m_out.insert(m_out.end(), bytes.begin(), bytes.end());
#endif
	}

	void send(Message&& message) { send(message); }

	void flush()
	{
		// The page has each message already.
#if !RTS_WEB
		while (!m_out.empty())
		{
			const int count = ::send(m_socket, reinterpret_cast<const char*>(&m_out[0]), static_cast<int>(m_out.size()), 0);
			if (count <= 0)
				break; // Full, the rest goes next frame. A broken connection shows up when reading.
			m_out.erase(m_out.begin(), m_out.begin() + count);
		}
#endif
	}

	uint16_t m_port;
	SOCKET m_socket;
	bool m_connected;
	bool m_introDone;
	bool m_inMatch;
	bool m_overlay;
	Bool m_cursorFreedForLobby = FALSE; ///< The cursor of the game is free for the lobby that shows (Mouse::setCoveredByLobby)
	bool m_overlayAudible;  ///< The game is heard under the overlay, the settings page of the lobby
	bool m_loading;      ///< A match loads under the screen of the lobby
	Int m_loadPercent;   ///< What the lobby last heard of the load
	Bool m_quiet;        ///< The game is silent under the lobby
	Bool m_cursorShown;  ///< The arrow of the system shows for the lobby
	bool m_coveringMatch;    ///< From the start of a match until a while after its world came, the lobby covers it
	bool m_matchShown;
	UnsignedInt m_matchShownAt;
	bool m_leaveAfterLoad;
	bool m_surrenderAfterLoad;
	VideoBuffer* m_buffer;
	bool m_hasFrame;
	bool m_sawFrame;         ///< The first picture of the lobby came, the splash is over
	VideoBuffer* m_splash;   ///< The splash for the renderer, until the first picture of the lobby
	Int m_width;
	Int m_height;
	std::vector<uint8_t> m_in;
	std::vector<uint8_t> m_out;
	bool m_windowShown;  ///< Under the shell: the window of the game shows, with its match
	DisplayString* m_strip;      ///< Under the shell: the strip of a pause asked for, over the game
	UnicodeString m_stripText;
	uint32_t m_reportedX11Window;     ///< Under the shell and Wine: the window of X11 of the game's window, as the shell heard of it
	Int m_placeWidth = 0;             ///< Under the shell: the size of the game's window that the shell gave last (TO_GAME_PLACE)
	Int m_placeHeight = 0;
	bool m_placeWaitSaid = false;     ///< That the resolution waits for the end of the match is in the log
	bool m_benchmarkRun;              ///< Under the shell: the match is a benchmark, at a detail level of its own and silent
	std::string m_settingsBeforeRun;  ///< The player's settings before it, which it ends with
	Bool m_soundBeforeRun[BENCHMARK_SOUNDS]; ///< The switches of the sound before it: music, sound, 3D sound, speech
	DisplayString* m_benchText = nullptr;     ///< Under the shell: the line of the benchmark's strip (drawBenchmarkStrip)
	DisplayString* m_benchStopText = nullptr; ///< The word on its STOP
	UnicodeString m_benchLine;
	bool m_benchProgress = false;             ///< The run said how far it is: m_benchSeconds of m_benchOf, at m_benchFps
	Real m_benchSeconds = 0.0f;
	Real m_benchOf = 0.0f;
	Real m_benchFps = 0.0f;
	bool m_benchStopping = false;             ///< The player stopped it in the game (Esc or STOP), the shell ends it
	StripButton m_stopButton;                 ///< STOP of the benchmark's strip
	DisplayString* m_agreeText = nullptr;     ///< The word on AGREE of the pause strip
	bool m_pauseAgree = false;                ///< The pause strip has AGREE: another player asks, and this one may vote
	StripButton m_agreeButton;
#if RTS_WEB
	std::deque<std::vector<uint8_t>> m_fromPage;
#endif
};

Frontend* s_frontend = nullptr;

} // namespace

// ------------------------------------------------------------------------------------------------
void LobbyFrontend::request(const char* port)
{
	const long value = port != nullptr ? std::strtol(port, nullptr, 10) : 0;
	if (value <= 0 || value > 65535)
		return;
	delete s_frontend;
	s_frontend = new Frontend(static_cast<uint16_t>(value));
}

Bool LobbyFrontend::isActive()
{
	return s_frontend != nullptr;
}

#if !RTS_WEB
// TheSuperHackers @bugfix tedovichka 04/11/2026 Under the shell nobody sees the crash box: the engine's window stays
// hidden until a match shows, and a box waiting for its OK kept a crashed engine alive until the shell gave up waiting for
// it (3 minutes on v138). The reason goes to the output of the engine, which the shell keeps and passes to the page, and
// the engine ends at once (ReleaseCrash).
static void crashUnderShell(const char* message)
{
	std::fprintf(stderr, "Release crash: %s\n", message != nullptr ? message : "");
	std::fflush(stderr);
}
#endif

#if !RTS_WEB
/// A JSON string's characters: the quotes and the backslash escaped, the control characters left out, and a character
/// beyond ASCII a question mark (the device names its adapter in the code page of the system, not in UTF-8).
static std::string jsonText(const std::string& text)
{
	std::string out;
	for (const char c : text)
	{
		const unsigned char code = static_cast<unsigned char>(c);
		if (c == '"' || c == '\\')
			out += '\\';
		if (code >= 0x80)
			out += '?';
		else if (code >= 0x20 && code != 0x7F)
			out += c;
	}
	return out;
}

// TheSuperHackers @feature tedovichka 04/11/2026 The benchmark of the native client: its progress and its result go to the
// shell (14), the result with the graphics adapter that drew it, as the page adds the GPU of the browser.
static void benchmarkToShell(const char* json, Bool done)
{
	if (s_frontend == nullptr || json == nullptr)
		return;
	std::string text = json;
	if (done && text.find("\"error\"") == std::string::npos && !text.empty() && text[text.size() - 1] == '}')
		text.insert(text.size() - 1, ",\"gpu\":\"" + jsonText(s_graphicsAdapter) + "\"");
	s_frontend->sendBenchmark(text, done);
	if (!done)
		s_frontend->benchmarkProgress(json);
}
#endif

void LobbyFrontend::setGraphicsAdapter(const char* name)
{
	s_graphicsAdapter = name != nullptr ? name : "";
}

void LobbyFrontend::requestParentWindow(const char* parent)
{
#if !RTS_WEB
	if (parent == nullptr)
		return;
	if (std::strcmp(parent, "x11") == 0)
	{
		s_x11Window = TRUE;
		return;
	}
#if RTS_MACOS
	// TheSuperHackers @feature tedovichka 17/11/2026 The macOS app (macos/shell): its shell places the game's window on
	// the screen, over its page, as the shell of Linux places the window of X11 that Wine has for the game. The window is
	// one of the engine's process there too; the shell knows it by that process (macos/compat/windows.h).
	if (std::strcmp(parent, "mac") == 0)
	{
		s_x11Window = TRUE;
		return;
	}
#endif
	const HWND window = reinterpret_cast<HWND>(static_cast<uintptr_t>(std::strtoull(parent, nullptr, 10)));
	if (window != nullptr && ::IsWindow(window))
		s_parentWindow = window;
#endif
}

Bool LobbyFrontend::isWindowEmbedded()
{
#if RTS_WEB
	return FALSE;
#else
	return s_parentWindow != nullptr || s_x11Window;
#endif
}

HWND LobbyFrontend::getParentWindow()
{
#if RTS_WEB
	return nullptr;
#else
	return s_parentWindow;
#endif
}

Keyboard* LobbyFrontend::createKeyboard()
{
#if !RTS_WEB
	if (s_parentWindow != nullptr)
	{
		s_shellKeyboard = NEW ShellKeyboard;
		return s_shellKeyboard;
	}
#endif
	return nullptr;
}

void LobbyFrontend::requestShell()
{
#if !RTS_WEB
	s_shell = TRUE;
	DebugSetCrashHandler(crashUnderShell);
	AuthoritativeClient::setBenchmarkHook(benchmarkToShell);
	if (s_frontend != nullptr)
		s_frontend->becomeShell();
#endif
}

void LobbyFrontend::sendChat(const UnicodeString& text, Bool allies)
{
#if !RTS_WEB
	if (s_frontend != nullptr && s_shell)
		s_frontend->sendChatLine(text, allies);
#endif
}

// ------------------------------------------------------------------------------------------------
// TheSuperHackers @feature tedovichka 10/11/2026 What the game draws under the shell in the place of the page's HTML over
// the canvas of the browser, in the page's sizes (a CSS pixel as s_cssScale pixels), fonts and boxes.

Real LobbyFrontend::cssScale()
{
	return s_cssScale;
}

Int LobbyFrontend::cssPixels(Real cssLength)
{
	return static_cast<Int>(std::floor(cssLength * s_cssScale + 0.5f));
}

Int LobbyFrontend::cssFontSize(Real cssLength)
{
	// Points at 96 dots an inch (FontCharsClass::Create_GDI_Font): three quarters of the pixels.
	return MAX(6, static_cast<Int>(std::floor(cssLength * s_cssScale * 0.75f + 0.5f)));
}

#if !RTS_WEB
/// The fonts of the page that the engine carries (CommandersEngine.rc), for this process, once: TRUE when they loaded.
static Bool loadPageFonts()
{
#if RTS_ANDROID || RTS_MACOS
	// TheSuperHackers @build tedovichka 15/11/2026 The Android app carries no fonts of the page yet: the system's sans
	// draws in their place.
	return FALSE;
#else
	static Int loaded = -1;
	if (loaded >= 0)
		return loaded == 1;
	static const char* const NAMES[] = { "COMMANDERS_PLEX_REGULAR", "COMMANDERS_PLEX_SEMIBOLD", "COMMANDERS_PLEX_CONDENSED_BOLD" };
	loaded = 1;
	for (const char* name : NAMES)
	{
		HRSRC found = ::FindResourceA(nullptr, name, MAKEINTRESOURCEA(10)); // RT_RCDATA
		HGLOBAL data = found != nullptr ? ::LoadResource(nullptr, found) : nullptr;
		void* bytes = data != nullptr ? ::LockResource(data) : nullptr;
		DWORD fonts = 0;
		if (bytes == nullptr || ::AddFontMemResourceEx(bytes, ::SizeofResource(nullptr, found), nullptr, &fonts) == nullptr || fonts == 0)
		{
			AuthorityLog("the font %s of the lobby's page is not in the engine: Arial draws in its place", name);
			loaded = 0;
		}
	}
	if (loaded == 1)
		AuthorityLog("the fonts of the lobby's page are in the engine");
	return loaded == 1;
#endif
}
#endif

GameFont* LobbyFrontend::pageFont(PageFont font, Real cssSize)
{
	if (TheFontLibrary == nullptr)
		return nullptr;
	const Int size = cssFontSize(cssSize);
#if !RTS_WEB
	if (loadPageFonts())
	{
		// The families as Windows names them in the fonts (their name 1): the semibold is a family of its own, the condensed
		// bold the bold of its family.
		switch (font)
		{
			case PAGE_FONT_SEMIBOLD:
				return TheFontLibrary->getFont(AsciiString("IBM Plex Sans SmBld"), size, FALSE);
			case PAGE_FONT_BUTTON:
				return TheFontLibrary->getFont(AsciiString("IBM Plex Sans Cond"), size, TRUE);
			default:
				return TheFontLibrary->getFont(AsciiString("IBM Plex Sans"), size, FALSE);
		}
	}
#endif
	return TheFontLibrary->getFont(AsciiString("Arial"), size, font != PAGE_FONT_TEXT);
}

void LobbyFrontend::drawBox(Int x, Int y, Int width, Int height, Int radius, Int fill, Int border)
{
	if (TheDisplay == nullptr || width <= 0 || height <= 0)
		return;
	const bool edged = ((static_cast<UnsignedInt>(border) >> 24) & 0xFF) != 0;
	radius = MAX(0, MIN(radius, MIN(width, height) / 2));
	// How far in from its side the edge of a circle of radius r is on the row'th row of pixels from its top, at the middle
	// of the row.
	const auto inset = [](Int r, Int row) -> Int {
		if (r <= 0 || row >= r)
			return 0;
		const Real dy = static_cast<Real>(r - row) - 0.5f;
		return r - static_cast<Int>(std::floor(std::sqrt(static_cast<Real>(r * r) - dy * dy) + 0.5f));
	};
	const auto span = [](Int left, Int right, Int top, Int rows, Int color) {
		if (right > left && rows > 0)
			TheDisplay->drawFillRect(left, top, right - left, rows, static_cast<UnsignedInt>(color));
	};
	// The rows where the sides are straight go at once; the rows of the corners one by one, the border on each the part of
	// the outer circle outside the inner, a pixel in.
	const Int straightTop = MAX(radius, 1);
	const Int straightBottom = height - MAX(radius, 1);
	for (Int row = 0; row < height; ++row)
	{
		if (row == straightTop && straightBottom > straightTop)
		{
			const Int rows = straightBottom - straightTop;
			if (edged)
			{
				span(x, x + 1, y + row, rows, border);
				span(x + width - 1, x + width, y + row, rows, border);
				span(x + 1, x + width - 1, y + row, rows, fill);
			}
			else
				span(x, x + width, y + row, rows, fill);
			row = straightBottom - 1;
			continue;
		}
		const Int fromEdge = MIN(row, height - 1 - row);
		const Int outer = inset(radius, fromEdge);
		if (!edged)
			span(x + outer, x + width - outer, y + row, 1, fill);
		else if (fromEdge == 0)
			span(x + outer, x + width - outer, y + row, 1, border);
		else
		{
			const Int inner = MAX(outer + 1, 1 + inset(radius - 1, fromEdge - 1));
			span(x + outer, x + inner, y + row, 1, border);
			span(x + width - inner, x + width - outer, y + row, 1, border);
			span(x + inner, x + width - inner, y + row, 1, fill);
		}
	}
}

Bool LobbyFrontend::isShell()
{
#if RTS_WEB
	return FALSE;
#else
	return s_shell;
#endif
}

void LobbyFrontend::update()
{
	if (s_frontend != nullptr)
		s_frontend->update();
}

void LobbyFrontend::onIntroDone()
{
	if (s_frontend != nullptr)
		s_frontend->onIntroDone();
}

void LobbyFrontend::draw()
{
	if (s_frontend != nullptr)
		s_frontend->draw();
}

Bool LobbyFrontend::handleWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	return s_frontend != nullptr && s_frontend->handleWindowMessage(window, message, wParam, lParam);
}

Bool LobbyFrontend::showPage(Page page)
{
	return s_frontend != nullptr && s_frontend->showPage(page);
}

Bool LobbyFrontend::isOverlayShown()
{
	return s_frontend != nullptr && s_frontend->isOverlayShown();
}

Bool LobbyFrontend::isShown()
{
	return s_frontend != nullptr && s_frontend->isShown();
}

void LobbyFrontend::paintSplash(HDC dc, const RECT& rect)
{
#if !RTS_WEB && !RTS_ANDROID && !RTS_MACOS
	HBRUSH ground = ::CreateSolidBrush(RGB(13, 16, 21));
	::FillRect(dc, &rect, ground);
	::DeleteObject(ground);

	const HBITMAP picture = splashBitmap();
	BITMAP splash;
	if (picture != nullptr && ::GetObjectW(picture, sizeof(splash), &splash) != 0 && splash.bmHeight > 0)
	{
		const Int windowWidth = rect.right - rect.left;
		const Int windowHeight = rect.bottom - rect.top;
		Int width = splash.bmWidth * windowHeight / 2160;
		Int height = splash.bmHeight * windowHeight / 2160;
		// A narrow window takes the picture narrower too.
		if (width > windowWidth * 9 / 10)
		{
			height = height * (windowWidth * 9 / 10) / width;
			width = windowWidth * 9 / 10;
		}
		HDC source = ::CreateCompatibleDC(dc);
		HGDIOBJ previous = ::SelectObject(source, picture);
		::SetStretchBltMode(dc, HALFTONE);
		::SetBrushOrgEx(dc, 0, 0, nullptr);
		::StretchBlt(dc, rect.left + (windowWidth - width) / 2, rect.top + (windowHeight - height) / 2, width, height,
			source, 0, 0, splash.bmWidth, splash.bmHeight, SRCCOPY);
		::SelectObject(source, previous);
		::DeleteDC(source);
		return;
	}

	HFONT font = ::CreateFontW(-28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
		CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
	HGDIOBJ previous = ::SelectObject(dc, font);
	::SetBkMode(dc, TRANSPARENT);
	::SetTextColor(dc, RGB(233, 237, 242));
	RECT text = rect;
	::DrawTextW(dc, LOBBY_NAME, -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	::SelectObject(dc, previous);
	::DeleteObject(font);
#endif
}

void LobbyFrontend::loading(Int percent)
{
	if (s_frontend != nullptr)
		s_frontend->loading(percent);
}

void LobbyFrontend::loadingDone()
{
	if (s_frontend != nullptr)
		s_frontend->loadingDone();
}

void LobbyFrontend::showWaiting(const AsciiString& lines)
{
	if (s_frontend != nullptr)
		s_frontend->showWaiting(lines);
}

#if RTS_WEB
void LobbyFrontend::requestPage()
{
	delete s_frontend;
	s_frontend = new Frontend(0);
}

void LobbyFrontend::greetPage()
{
	if (s_frontend != nullptr)
		s_frontend->greet();
}

void LobbyFrontend::receiveFromPage(unsigned char type, const unsigned char* payload, unsigned int size)
{
	if (s_frontend != nullptr)
		s_frontend->receiveFromPage(type, payload, size);
}

Bool LobbyFrontend::startMatch(const char* configPath)
{
	return s_frontend != nullptr && s_frontend->startMatch(configPath != nullptr ? configPath : "");
}

void LobbyFrontend::keepDetailOfRun()
{
	s_detailOfRun = TRUE;
}
#endif

#endif // RTS_HAS_AUTHORITATIVE_SERVER
