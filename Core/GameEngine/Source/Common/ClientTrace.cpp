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

// TheSuperHackers @feature tedovichka 01/11/2026 The trace of what the client shows and plays, see
// ClientTrace.h.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/ClientTrace.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "Common/AudioAffect.h"
#include "Common/AudioEventInfo.h"
#include "Common/AudioEventRTS.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/BuildAssistant.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/FileSystem.h"
#include "Common/GameUtility.h"
#include "Common/MessageStream.h"
#include "Common/NameKeyGenerator.h"
#include "Common/ThingFactory.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Recorder.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "Common/ThingTemplate.h"
#include "GameClient/CommandXlat.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Drawable.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GameClient.h"
#include "GameClient/InGameUI.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/ProjectileStreamUpdate.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Squad.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Weapon.h"
#include "GameNetwork/NetworkDefs.h"
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include "GameNetwork/AuthoritativeClient.h"
#endif
#if RTS_ZEROHOUR
#include "GameLogic/Module/SpecialPowerModule.h"
#include "GameLogic/Module/StealthUpdate.h"
#endif

Bool ClientTrace::s_on = FALSE;

namespace
{

std::string s_path;
FILE* s_file = nullptr;
UnsignedInt s_endFrame = 0;
Int s_localSlot = -1;
Bool s_started = FALSE;
Bool s_ended = FALSE;
UnsignedInt s_lastFrame = 0;
std::vector<Coord3D> s_cameraTargets;
Int s_cameraIndex = -1;
Bool s_play = FALSE;
Bool s_serverRules = FALSE;
std::string s_actionsPath;

/// An action of the player that the trace plays, at a frame of the game.
struct TracedAction
{
	UnsignedInt frame;
	std::string verb;
	std::vector<std::string> args;
};
std::vector<TracedAction> s_actions;
size_t s_nextAction = 0;
/// The templates whose objects the trace writes every frame (watch), and those of which it writes
/// every frame how many there are and how far they reach (watchcount).
std::vector<std::string> s_watched;
std::vector<std::string> s_counted;
/// The templates of transports whose passengers the trace writes when their count changes (passengers), and the counts
/// it wrote last, by object.
std::vector<std::string> s_passengers;
std::map<UnsignedInt, UnsignedInt> s_passengerCounts;
/// The templates of which the trace writes whether each object is in a formation, as the client knows it, when that
/// changes (formed), and what it wrote last, by object.
std::vector<std::string> s_formed;
std::map<UnsignedInt, Bool> s_formedStates;
/// Every how many frames the trace writes what the player sees of the map and his groups (vision), or 0, and when it did last.
UnsignedInt s_visionEvery = 0;
UnsignedInt s_visionFrame = 0;
/// The templates whose construction and production the trace writes every drawn frame (progress), with the count
/// of drawn frames and the time since the trace started: how smoothly the clock of a factory and a structure that
/// rises move on the screen.
std::vector<std::string> s_progress;
UnsignedInt s_drawnFrames = 0;
std::chrono::steady_clock::time_point s_startTime;
std::string s_followPath;
std::string s_lastView;
std::string s_lastSelection;

/// The camera of the player at one frame, or at one click: as MSG_SET_REPLAY_CAMERA keeps it.
struct TracedView
{
	Coord3D position;
	Real angle;
	Real pitch;
	Real zoom;
	Coord3D camera;     ///< The 3D camera itself, which makes the picture exact
	Coord3D direction;
};

struct TracedClick
{
	UnsignedInt frame;
	char button;
	ICoord2D screen;
	TracedView view;
};

/// What the replay follows: the views of the trace of the player by frame, and the clicks.
std::vector<std::pair<UnsignedInt, TracedView> > s_followViews;
std::vector<TracedClick> s_followClicks;
size_t s_nextClick = 0;
UnsignedInt s_followEnd = 0;

/// How long the camera of the script stays at each place.
#define CAMERA_DWELL_FRAMES (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND * 10))
/// How often the trace writes what plays at the moment, and how loud.
#define LIVE_AUDIO_FRAMES (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND / 2))
/// How often the trace writes every drawable.
#define DRAWABLE_FRAMES (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND * 3))
/// How often a replay writes the CRC of the world: as often as the server of deterministic=1.
#define CRC_FRAMES (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND * 10))
/// How often the trace clicks at the drawables on the screen, and how many at most.
#define PICK_FRAMES (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND * 5))
const size_t PICKS_PER_PROBE = 24;

/// The world shows: the map is loaded, and a game of the server has its first view.
Bool worldShows()
{
	if (TheGameLogic == nullptr || !TheGameLogic->isInGame() || TheGameLogic->isLoadingMap())
		return FALSE;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (AuthoritativeClient::isPuppetActive())
		return AuthoritativeClient::isMatchShown();
#endif
	return TheTacticalView != nullptr;
}

const char* modeName()
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (AuthoritativeClient::isPuppetActive())
		return "puppet";
#endif
	if (TheRecorder != nullptr && TheRecorder->isPlaybackMode())
		return "replay";
	return "game";
}

/// Crossed a multiple of the period since the last frame of the trace: the frames of a game of the
/// server may jump when the client catches up.
Bool crossed(UnsignedInt frame, UnsignedInt period)
{
	return frame / period != s_lastFrame / period;
}

const char* VIEW_FORMAT = "p=%.2f,%.2f,%.2f a=%.5f pi=%.5f z=%.5f cp=%.2f,%.2f,%.2f cd=%.5f,%.5f,%.5f";
const char* VIEW_SCAN_FORMAT = "p=%f,%f,%f a=%f pi=%f z=%f cp=%f,%f,%f cd=%f,%f,%f";

void readView(TracedView& view)
{
	ViewLocation location;
	TheTacticalView->getLocation(&location);
	view.position = location.getPosition();
	view.angle = location.getAngle();
	view.pitch = location.getPitch();
	view.zoom = location.getZoom();
	view.camera = TheTacticalView->get3DCameraPosition();
	view.direction = TheTacticalView->get3DCameraDirection();
}

std::string viewText(const TracedView& v)
{
	char text[256];
	std::snprintf(text, sizeof(text), VIEW_FORMAT, v.position.x, v.position.y, v.position.z, v.angle, v.pitch, v.zoom,
		v.camera.x, v.camera.y, v.camera.z, v.direction.x, v.direction.y, v.direction.z);
	return text;
}

Bool parseView(const char* text, TracedView& v)
{
	return std::sscanf(text, VIEW_SCAN_FORMAT, &v.position.x, &v.position.y, &v.position.z, &v.angle, &v.pitch, &v.zoom,
		&v.camera.x, &v.camera.y, &v.camera.z, &v.direction.x, &v.direction.y, &v.direction.z) == 12;
}

/// The camera exactly as the player had it, the way GameLogic::onSetReplayCamera sets it.
void applyView(const TracedView& v)
{
	TheTacticalView->setPosition(v.position);
	TheTacticalView->setAngle(v.angle);
	TheTacticalView->setPitch(v.pitch);
	TheTacticalView->setZoom(v.zoom);
	TheTacticalView->setUserControlled(false);
	TheTacticalView->set3DCameraLookAt(v.camera, v.direction, 0.0f);
}

/// What a click at the point of the screen picks: what a selection takes, anything that can be
/// clicked at, and the ground.
std::string pickText(const ICoord2D& screen)
{
	ICoord2D point = screen;
	const Drawable* selectable = TheTacticalView->pickDrawable(&point, FALSE, PICK_TYPE_SELECTABLE);
	const Drawable* any = TheTacticalView->pickDrawable(&point, FALSE, PICK_TYPE_ALL_DRAWABLES);
	const Object* selectableObject = selectable != nullptr ? selectable->getObject() : nullptr;
	const Object* anyObject = any != nullptr ? any->getObject() : nullptr;
	Coord3D ground;
	const Bool onGround = TheTacticalView->screenToTerrain(&point, &ground);
	char text[160];
	std::snprintf(text, sizeof(text), "sel=%u all=%u ground=%s",
		selectableObject != nullptr ? static_cast<unsigned>(selectableObject->getID()) : 0u,
		anyObject != nullptr ? static_cast<unsigned>(anyObject->getID()) : 0u, onGround ? ClientTrace::position(&ground) : "-");
	return text;
}

/// The clicks of the player at the world, which the windows of the interface did not take, and the
/// commands that the clicks and the keys give. Two of them: one before the selection, which
/// sees the clicks, and one at the end of the stream, which sees the commands.
class PlayerInputTranslator : public GameMessageTranslator
{
public:
	explicit PlayerInputTranslator(Bool commands) : m_commands(commands) {}

	virtual GameMessageDisposition translateGameMessage(const GameMessage* msg) override
	{
		if (!ClientTrace::isOn())
			return KEEP_MESSAGE;
		const GameMessage::Type type = msg->getType();
		if (m_commands)
		{
			if (type > GameMessage::MSG_BEGIN_NETWORK_MESSAGES && type < GameMessage::MSG_END_NETWORK_MESSAGES
				&& type != GameMessage::MSG_LOGIC_CRC && type != GameMessage::MSG_SET_REPLAY_CAMERA)
				ClientTrace::command("CMD", msg);
			return KEEP_MESSAGE;
		}
		char button = 0;
		if (type == GameMessage::MSG_RAW_MOUSE_LEFT_CLICK)
			button = 'l';
		else if (type == GameMessage::MSG_RAW_MOUSE_LEFT_DOUBLE_CLICK)
			button = 'd';
		else if (type == GameMessage::MSG_RAW_MOUSE_RIGHT_BUTTON_UP)
			button = 'r';
		if (button != 0)
		{
			const ICoord2D screen = msg->getArgument(0)->pixel;
			TracedView view;
			readView(view);
			const DrawableID overID = TheInGameUI->getMousedOverDrawableID();
			const Drawable* over = TheGameClient->findDrawableByID(overID);
			const Object* overObject = over != nullptr ? over->getObject() : nullptr;
			ClientTrace::line("CLICK b=%c sx=%d sy=%d %s over=%u n=%d %s", button, screen.x, screen.y, pickText(screen).c_str(),
				overObject != nullptr ? static_cast<unsigned>(overObject->getID()) : 0u, TheInGameUI->getSelectCount(),
				viewText(view).c_str());
		}
		return KEEP_MESSAGE;
	}

private:
	Bool m_commands;
};

// The message stream owns its translators and deletes them when they leave it or when it goes.
TranslatorID s_clickTranslatorID = 0;
TranslatorID s_commandTranslatorID = 0;
Bool s_translatorsAttached = FALSE;

/// The trace of the player, which the replay follows: its views and its clicks.
void loadFollowedTrace()
{
	FILE* file = std::fopen(s_followPath.c_str(), "r");
	if (file == nullptr)
	{
		ClientTrace::line("FOLLOW missing=%s", s_followPath.c_str());
		return;
	}
	char buffer[1024];
	while (std::fgets(buffer, sizeof(buffer), file) != nullptr)
	{
		unsigned frame = 0;
		Int read = 0;
		char tag[16];
		if (std::sscanf(buffer, "%u %15s %n", &frame, tag, &read) < 2)
			continue;
		const char* rest = buffer + read;
		if (std::strcmp(tag, "VIEW") == 0)
		{
			TracedView view;
			if (parseView(rest, view))
				s_followViews.push_back(std::make_pair(static_cast<UnsignedInt>(frame), view));
		}
		else if (std::strcmp(tag, "END") == 0)
			s_followEnd = frame;
		else if (std::strcmp(tag, "CLICK") == 0)
		{
			TracedClick click;
			click.frame = frame;
			const char* view = std::strstr(rest, "p=");
			if (std::sscanf(rest, "b=%c sx=%d sy=%d", &click.button, &click.screen.x, &click.screen.y) == 3
				&& view != nullptr && parseView(view, click.view))
				s_followClicks.push_back(click);
		}
	}
	std::fclose(file);
	// The replay ends with the game of the player, before its own end: the score screen of a replay
	// expects the observer, not the player whom the test shows.
	UnsignedInt end = s_followEnd;
	if (TheRecorder != nullptr && TheRecorder->getPlaybackFrameCount() > 1 && (end == 0 || end >= TheRecorder->getPlaybackFrameCount()))
		end = TheRecorder->getPlaybackFrameCount() - 1;
	if (end > 0 && (s_endFrame == 0 || end < s_endFrame))
		s_endFrame = end;
	ClientTrace::line("FOLLOW views=%u clicks=%u end=%u", static_cast<unsigned>(s_followViews.size()),
		static_cast<unsigned>(s_followClicks.size()), static_cast<unsigned>(s_endFrame));
}

/// The view of the player at the frame: the last one up to it.
const TracedView* followedView(UnsignedInt frame)
{
	if (s_followViews.empty())
		return nullptr;
	std::vector<std::pair<UnsignedInt, TracedView> >::const_iterator it = std::upper_bound(s_followViews.begin(),
		s_followViews.end(), frame, [](UnsignedInt f, const std::pair<UnsignedInt, TracedView>& v) { return f < v.first; });
	if (it != s_followViews.begin())
		--it;
	return &it->second;
}

/// The clicks of the player up to this frame, each with the camera of its moment.
void replayClicks(UnsignedInt frame)
{
	while (s_nextClick < s_followClicks.size() && s_followClicks[s_nextClick].frame <= frame)
	{
		const TracedClick& click = s_followClicks[s_nextClick++];
		applyView(click.view);
		ClientTrace::line("CLICKAT b=%c sx=%d sy=%d %s clickFrame=%u", click.button, click.screen.x, click.screen.y,
			pickText(click.screen).c_str(), static_cast<unsigned>(click.frame));
	}
}

void loadActions()
{
	FILE* file = std::fopen(s_actionsPath.c_str(), "r");
	if (file == nullptr)
	{
		ClientTrace::line("ACTIONS missing=%s", s_actionsPath.c_str());
		return;
	}
	char buffer[512];
	while (std::fgets(buffer, sizeof(buffer), file) != nullptr)
	{
		TracedAction action;
		char* word = std::strtok(buffer, " \t\r\n");
		if (word == nullptr || word[0] == '#')
			continue;
		// "<seconds>s" counts in seconds of the game, a bare number in frames of the logic.
		char* end = nullptr;
		const double when = std::strtod(word, &end);
		action.frame = end != nullptr && *end == 's'
			? static_cast<UnsignedInt>(when * LOGICFRAMES_PER_SECOND + 0.5)
			: static_cast<UnsignedInt>(std::strtoul(word, nullptr, 10));
		if ((word = std::strtok(nullptr, " \t\r\n")) == nullptr)
			continue;
		action.verb = word;
		while ((word = std::strtok(nullptr, " \t\r\n")) != nullptr)
			action.args.push_back(word);
		s_actions.push_back(action);
	}
	std::fclose(file);
	std::stable_sort(s_actions.begin(), s_actions.end(), [](const TracedAction& a, const TracedAction& b) { return a.frame < b.frame; });
	ClientTrace::line("ACTIONS n=%u", static_cast<unsigned>(s_actions.size()));
}

/// The player selects one object, as a click at it does: the interface and the selection of the game.
void selectObject(const std::string& name)
{
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (!object->isLocallyControlled() || object->isEffectivelyDead() || object->getDrawable() == nullptr
			|| object->getTemplate()->getName().compare(name.c_str()) != 0)
			continue;
		TheInGameUI->deselectAllDrawables();
		TheInGameUI->selectDrawable(object->getDrawable());
		GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_CREATE_SELECTED_GROUP);
		msg->appendBooleanArgument(TRUE);
		msg->appendObjectIDArgument(object->getID());
		ClientTrace::line("ACTION select t=%s id=%u", name.c_str(), static_cast<unsigned>(object->getID()));
		return;
	}
	ClientTrace::line("ACTION select t=%s id=0", name.c_str());
}

/// The player presses a button of the command bar: only one that the bar shows and enables takes
/// the click, which then goes the way of a click of the mouse.
void pressButton(const std::string& name)
{
	const CommandButton* button = TheControlBar->findCommandButton(AsciiString(name.c_str()));
	// The visible button of the command: a hidden one keeps the command it had for a selection before.
	GameWindow* window = nullptr;
	for (Int i = 0; button != nullptr && i < MAX_COMMANDS_PER_SET && (window == nullptr || window->winIsHidden()); ++i)
	{
		AsciiString windowName;
		windowName.format("ControlBar.wnd:ButtonCommand%02d", i + 1);
		GameWindow* candidate = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey(windowName.str()));
		if (candidate != nullptr && GadgetButtonGetData(candidate) == button && (window == nullptr || !candidate->winIsHidden()))
			window = candidate;
	}
	const Bool shown = window != nullptr && !window->winIsHidden();
	const Bool enabled = shown && window->winGetEnabled();
	// Why the bar disabled it, for the first selected object: the upgrade the command needs, the
	// special power and its timer.
	Drawable* selected = TheInGameUI->getFirstSelectedDrawable();
	Object* object = selected != nullptr ? selected->getObject() : nullptr;
	Int upgraded = -1;
	Int ready = -1;
	UnsignedInt readyFrame = 0;
	Real percent = -1.0f;
	if (button != nullptr && object != nullptr)
	{
		const Player* player = object->getControllingPlayer();
		if (button->getUpgradeTemplate() != nullptr && player != nullptr)
			upgraded = (player->hasUpgradeComplete(button->getUpgradeTemplate()) || object->hasUpgrade(button->getUpgradeTemplate())) ? 1 : 0;
		const SpecialPowerModuleInterface* power = button->getSpecialPowerTemplate() != nullptr
			? object->getSpecialPowerModule(button->getSpecialPowerTemplate()) : nullptr;
		if (power != nullptr)
		{
			ready = power->isReady() ? 1 : 0;
			readyFrame = power->getReadyFrame();
			percent = power->getPercentReady();
		}
	}
	Int status = -1;
	if (enabled)
		status = static_cast<Int>(TheControlBar->processContextSensitiveButtonClick(window, GBM_SELECTED));
	if (button != nullptr && !shown)
	{
		// What the bar shows instead: the commands of its visible buttons.
		std::string bar;
		for (Int i = 0; i < MAX_COMMANDS_PER_SET; ++i)
		{
			AsciiString windowName;
			windowName.format("ControlBar.wnd:ButtonCommand%02d", i + 1);
			GameWindow* candidate = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey(windowName.str()));
			const CommandButton* shownButton = candidate != nullptr && !candidate->winIsHidden() ? (const CommandButton*)GadgetButtonGetData(candidate) : nullptr;
			if (shownButton != nullptr)
				bar += std::to_string(i + 1) + ":" + shownButton->getName().str() + " ";
		}
		ClientTrace::line("ACTION bar of %s type=%d: %s", name.c_str(), static_cast<Int>(button->getCommandType()), bar.c_str());
	}
	ClientTrace::line("ACTION button name=%s known=%d shown=%d enabled=%d status=%d upgraded=%d ready=%d readyFrame=%u percent=%.5f",
		name.c_str(), button != nullptr ? 1 : 0, shown ? 1 : 0, enabled ? 1 : 0, status, upgraded, ready, readyFrame, static_cast<double>(percent));
}

/// The selected dozer builds a structure, as placing it with the mouse does.
void buildStructure(const std::string& name, Real x, Real y)
{
	const ThingTemplate* thing = TheThingFactory->findTemplate(AsciiString(name.c_str()));
	if (thing == nullptr)
	{
		ClientTrace::line("ACTION build t=%s unknown=1", name.c_str());
		return;
	}
	// What the click of the player asks too: whether the selected dozer can make the structure now,
	// and the nearest place to the one of the scenario where a click could put it.
	Drawable* selected = TheInGameUI->getFirstSelectedDrawable();
	Object* dozer = selected != nullptr ? selected->getObject() : nullptr;
	const Int canMake = dozer != nullptr ? static_cast<Int>(TheBuildAssistant->canMakeUnit(dozer, thing)) : -1;
	Coord3D at;
	at.x = x;
	at.y = y;
	at.z = TheTerrainLogic->getGroundHeight(x, y);
	Int moved = -1;
	const Real STEP = 40.0f;
	for (Int ring = 0; ring <= 10 && moved < 0 && dozer != nullptr; ++ring)
	{
		const Int count = ring == 0 ? 1 : 16;
		for (Int k = 0; k < count; ++k)
		{
			const Real angle = 2.0f * PI * static_cast<Real>(k) / static_cast<Real>(count);
			Coord3D place;
			place.x = x + ring * STEP * Cos(angle);
			place.y = y + ring * STEP * Sin(angle);
			place.z = TheTerrainLogic->getGroundHeight(place.x, place.y);
			// The checks of the placement under the mouse (InGameUI): the server too refuses the shroud.
			const UnsignedInt options = BuildAssistant::USE_QUICK_PATHFIND | BuildAssistant::TERRAIN_RESTRICTIONS
				| BuildAssistant::CLEAR_PATH | BuildAssistant::NO_OBJECT_OVERLAP | BuildAssistant::SHROUD_REVEALED
				| BuildAssistant::IGNORE_STEALTHED;
			if (TheBuildAssistant->isLocationLegalToBuild(&place, thing, 0.0f, options, dozer, dozer->getControllingPlayer()) == LBC_OK)
			{
				at = place;
				moved = static_cast<Int>(ring * STEP);
				break;
			}
		}
	}
	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_DOZER_CONSTRUCT);
	msg->appendIntegerArgument(thing->getTemplateID());
	msg->appendLocationArgument(at);
	msg->appendRealArgument(0.0f);
	// canmake: 0 is CANMAKE_OK; moved: how far the legal place is, -1 when none was found near.
	ClientTrace::line("ACTION build t=%s at=%s canmake=%d moved=%d", name.c_str(), ClientTrace::position(&at), canMake, moved);
}

/// A left click of the player at the ground, as with the mouse where nothing is under it: the command
/// of a button that waits for its target takes it, like a special power, else the selected objects
/// get what the click means for them, like a new course for a Spectre Gunship.
void clickGround(Real x, Real y)
{
	Coord3D at;
	at.set(x, y, TheTerrainLogic->getGroundHeight(x, y));
#if RTS_LINUX_SERVER
	// The Linux game server has no translators of the input of a player; its trace clicks nothing.
	ClientTrace::line("ACTION click at=%s msg=none", ClientTrace::position(&at));
#else
	CommandTranslator translator;
	const GameMessage::Type type = translator.evaluateContextCommand(nullptr, &at, CommandTranslator::DO_COMMAND);
	TheInGameUI->clearAttackMoveToMode();
	ClientTrace::line("ACTION click at=%s msg=%s", ClientTrace::position(&at), GameMessage::getCommandTypeAsString(type));
#endif
}

/// The click of the button of the Tedovichka Patch that garrisons the buildings around a point evenly, while it waits
/// for its point (GUICommandTranslator), at the first object of the player of a template.
void garrisonAt(const std::string& name)
{
	const CommandButton* pending = TheInGameUI->getGUICommand();
	Object* at = nullptr;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr && at == nullptr; object = object->getNextObject())
		if (object->isLocallyControlled() && object->getTemplate()->getName().compare(name.c_str()) == 0)
			at = object;
	if (pending == nullptr || pending->getCommandType() != GUI_COMMAND_GARRISON_EVENLY || at == nullptr)
	{
		ClientTrace::line("ACTION garrisonat t=%s pending=%d found=%d", name.c_str(), pending != nullptr ? 1 : 0, at != nullptr ? 1 : 0);
		return;
	}
	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_DO_GARRISON_EVENLY);
	msg->appendLocationArgument(*at->getPosition());
	TheInGameUI->setGUICommand(nullptr);
	ClientTrace::line("ACTION garrisonat t=%s at=%s", name.c_str(), ClientTrace::position(at->getPosition()));
}

/// The selected objects fire the weapon of a command button at the ground, as the click at it does
/// while the button waits for its target (doFireWeaponCommand): the wall of fire of a Dragon Tank.
void fireWeaponAt(const std::string& name, Real x, Real y)
{
	const CommandButton* button = TheControlBar->findCommandButton(AsciiString(name.c_str()));
	if (button == nullptr || button->getCommandType() != GUI_COMMAND_FIRE_WEAPON)
	{
		ClientTrace::line("ACTION weapon name=%s unknown=1", name.c_str());
		return;
	}
	Coord3D at;
	at.set(x, y, TheTerrainLogic->getGroundHeight(x, y));
	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_DO_WEAPON_AT_LOCATION);
	msg->appendIntegerArgument(button->getWeaponSlot());
	msg->appendLocationArgument(at);
	msg->appendIntegerArgument(button->getMaxShotsToFire());
	msg->appendObjectIDArgument(INVALID_ID);
	ClientTrace::line("ACTION weapon name=%s at=%s slot=%d shots=%d", name.c_str(), ClientTrace::position(&at),
		static_cast<Int>(button->getWeaponSlot()), button->getMaxShotsToFire());
}

/// The player uses the special power of that button at a point, as a click with the button does from the bar of the
/// general's powers: from the first object of the player that has the power, at the first object of the player of a
/// template moved by dx, dy (the target of a paradrop near the command center, whatever start the player has).
void usePowerAt(const std::string& name, const std::string& anchorName, Real dx, Real dy)
{
	const CommandButton* button = TheControlBar->findCommandButton(AsciiString(name.c_str()));
	const SpecialPowerTemplate* power = button != nullptr ? button->getSpecialPowerTemplate() : nullptr;
	Object* source = nullptr;
	Object* anchor = nullptr;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr && power != nullptr; object = object->getNextObject())
	{
		if (!object->isLocallyControlled() || object->isEffectivelyDead())
			continue;
		if (source == nullptr && object->getSpecialPowerModule(power) != nullptr)
			source = object;
		if (anchor == nullptr && object->getTemplate()->getName().compare(anchorName.c_str()) == 0)
			anchor = object;
	}
	if (source == nullptr || anchor == nullptr)
	{
		ClientTrace::line("ACTION power name=%s known=%d source=%u near=%u", name.c_str(), power != nullptr ? 1 : 0,
			source != nullptr ? static_cast<unsigned>(source->getID()) : 0u, anchor != nullptr ? static_cast<unsigned>(anchor->getID()) : 0u);
		return;
	}
	Coord3D at = *anchor->getPosition();
	at.x += dx;
	at.y += dy;
	at.z = TheTerrainLogic->getGroundHeight(at.x, at.y);
	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_DO_SPECIAL_POWER_AT_LOCATION);
	msg->appendIntegerArgument(power->getID());
	msg->appendLocationArgument(at);
#if !(RTS_GENERALS && RETAIL_COMPATIBLE_NETWORKING)
	msg->appendRealArgument(INVALID_ANGLE); // as CommandXlat: the angle of a construction special only
#endif
	msg->appendObjectIDArgument(INVALID_ID);
	msg->appendIntegerArgument(button->getOptions());
	msg->appendObjectIDArgument(source->getID());
	ClientTrace::line("ACTION power name=%s known=1 source=%u near=%u at=%s", name.c_str(), static_cast<unsigned>(source->getID()),
		static_cast<unsigned>(anchor->getID()), ClientTrace::position(&at));
}

/// The player selects all its objects of a template, as a double click at one of them does; with add, adds them to
/// the selection, as a double click with the key that adds does.
void selectAll(const std::string& name, Bool add)
{
	if (!add)
		TheInGameUI->deselectAllDrawables();
	GameMessage* msg = nullptr;
	Int count = 0;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (!object->isLocallyControlled() || object->isEffectivelyDead() || object->getDrawable() == nullptr
			|| object->getTemplate()->getName().compare(name.c_str()) != 0)
			continue;
		TheInGameUI->selectDrawable(object->getDrawable());
		if (msg == nullptr)
		{
			msg = TheMessageStream->appendMessage(GameMessage::MSG_CREATE_SELECTED_GROUP);
			msg->appendBooleanArgument(add ? FALSE : TRUE);
		}
		msg->appendObjectIDArgument(object->getID());
		++count;
	}
	ClientTrace::line("ACTION %s t=%s n=%d", add ? "selectadd" : "selectall", name.c_str(), count);
}

/// A force attack of the selected objects at the ground, as a click with the key of the force attack.
void forceFire(Real x, Real y)
{
	Coord3D at;
	at.set(x, y, TheTerrainLogic->getGroundHeight(x, y));
#if RTS_LINUX_SERVER
	ClientTrace::line("ACTION forcefire at=%s msg=none", ClientTrace::position(&at));
#else
	CommandTranslator translator;
	const GameMessage::Type type = translator.evaluateForceAttack(nullptr, &at, CommandTranslator::DO_COMMAND);
	ClientTrace::line("ACTION forcefire at=%s msg=%s", ClientTrace::position(&at), GameMessage::getCommandTypeAsString(type));
#endif
}

/// A beacon of the player at the point, as the button of the beacon and a click at the ground give.
void placeBeacon(Real x, Real y)
{
	Coord3D at;
	at.set(x, y, TheTerrainLogic->getGroundHeight(x, y));
	GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_PLACE_BEACON);
	msg->appendLocationArgument(at);
	ClientTrace::line("ACTION beacon at=%s", ClientTrace::position(&at));
}

/// What the player sees of the map: its cells in the shroud, in the fog and in sight, the structures of his enemies by how
/// they show, and the units of his groups of Ctrl and a number.
void writeVision()
{
	Player* local = ThePlayerList->getLocalPlayer();
	if (local == nullptr)
		return;
	const Int player = local->getPlayerIndex();
	const Int width = ThePartitionManager->getCellCountX();
	const Int height = ThePartitionManager->getCellCountY();
	Int shrouded = 0;
	Int fogged = 0;
	for (Int y = 0; y < height; ++y)
	{
		for (Int x = 0; x < width; ++x)
		{
			const CellShroudStatus status = ThePartitionManager->getShroudStatusForPlayer(player, x, y);
			shrouded += status == CELLSHROUD_SHROUDED ? 1 : 0;
			fogged += status == CELLSHROUD_FOGGED ? 1 : 0;
		}
	}
	Int hidden = 0;
	Int remembered = 0;
	Int seen = 0;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (!object->isKindOf(KINDOF_STRUCTURE) || local->getRelationship(object->getTeam()) != ENEMIES)
			continue;
		const ObjectShroudStatus status = object->getShroudedStatus(player);
		++(status == OBJECTSHROUD_SHROUDED ? hidden : status == OBJECTSHROUD_FOGGED ? remembered : seen);
	}
	std::string groups;
	for (Int i = 0; i < NUM_HOTKEY_SQUADS; ++i)
	{
		Squad* squad = local->getHotkeySquad(i);
		const size_t units = squad != nullptr ? squad->getAllObjects().size() : 0;
		if (units == 0)
			continue;
		char text[32];
		std::snprintf(text, sizeof(text), "%s%d:%u", groups.empty() ? "" : ",", i, static_cast<unsigned>(units));
		groups += text;
	}
	ClientTrace::line("VISION border=%d cells=%dx%d shroud=%d fog=%d sight=%d enemy=%d/%d/%d groups=%s", TheTerrainLogic->getActiveBoundary(),
		width, height, shrouded, fogged, width * height - shrouded - fogged, hidden, remembered, seen, groups.empty() ? "-" : groups.c_str());
}

/// Every frame: each drawable of the watched templates, as it is drawn, and how many there are of the
/// counted ones and where. The snapshots of DRAW come every three seconds, too seldom for a turret
/// that sweeps, a body that shakes or fires that live a few seconds.
void writeWatched()
{
	// The passengers of each transport of the passengers templates, when their count changes (PASSENGERS).
	for (size_t i = 0; i < s_passengers.size(); ++i)
	{
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			if (object->getTemplate()->getName().compare(s_passengers[i].c_str()) != 0)
				continue;
			const ContainModuleInterface* contain = object->getContain();
			const UnsignedInt count = contain != nullptr ? contain->getContainCount() : 0u;
			const UnsignedInt id = static_cast<UnsignedInt>(object->getID());
			const std::map<UnsignedInt, UnsignedInt>::const_iterator before = s_passengerCounts.find(id);
			if (before != s_passengerCounts.end() && before->second == count)
				continue;
			s_passengerCounts[id] = count;
			ClientTrace::line("PASSENGERS id=%u t=%s n=%u", id, s_passengers[i].c_str(), count);
		}
	}
	// Whether each object of the formed templates is in a formation, when that changes (FORMED).
	for (size_t i = 0; i < s_formed.size(); ++i)
	{
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			if (object->getTemplate()->getName().compare(s_formed[i].c_str()) != 0)
				continue;
			const Bool formed = object->getFormationID() != NO_FORMATION_ID;
			const UnsignedInt id = static_cast<UnsignedInt>(object->getID());
			const std::map<UnsignedInt, Bool>::const_iterator before = s_formedStates.find(id);
			if (before != s_formedStates.end() && before->second == formed)
				continue;
			s_formedStates[id] = formed;
			ClientTrace::line("FORMED id=%u t=%s f=%d", id, s_formed[i].c_str(), formed ? 1 : 0);
		}
	}
	const UnsignedInt visionFrame = ClientTrace::frame();
	if (s_visionEvery != 0 && (visionFrame < s_visionFrame || visionFrame >= s_visionFrame + s_visionEvery))
	{
		s_visionFrame = visionFrame;
		writeVision();
	}
	if (s_watched.empty() && s_counted.empty())
		return;
	struct Extent
	{
		Int count;
		Coord3D lo;
		Coord3D hi;
	};
	std::vector<Extent> extents(s_counted.size());
	for (size_t i = 0; i < extents.size(); ++i)
		extents[i].count = 0;
	for (Drawable* draw = TheGameClient->firstDrawable(); draw != nullptr; draw = draw->getNextDrawable())
	{
		const AsciiString& name = draw->getTemplate()->getName();
		const Coord3D* at = draw->getPosition();
		for (size_t i = 0; i < s_counted.size(); ++i)
		{
			if (name.compare(s_counted[i].c_str()) != 0)
				continue;
			Extent& extent = extents[i];
			if (extent.count++ == 0)
			{
				extent.lo = *at;
				extent.hi = *at;
			}
			extent.lo.x = std::min(extent.lo.x, at->x);
			extent.lo.y = std::min(extent.lo.y, at->y);
			extent.lo.z = std::min(extent.lo.z, at->z);
			extent.hi.x = std::max(extent.hi.x, at->x);
			extent.hi.y = std::max(extent.hi.y, at->y);
			extent.hi.z = std::max(extent.hi.z, at->z);
		}
		if (std::find(s_watched.begin(), s_watched.end(), std::string(name.str())) == s_watched.end())
			continue;
		const Object* object = draw->getObject();
		// an: the angle of the body; tl: its pitch and roll from the logic, su: those that the suspension of
		// the locomotor adds as it is drawn, and its lift; all in degrees.
		const Matrix3D* transform = draw->getTransformMatrix();
		const Real forwardZ = transform->Get_X_Vector().Z;
		const Real pitch = -WWMath::Asin(WWMath::Clamp(forwardZ, -1.0f, 1.0f));
		const Real roll = WWMath::Atan2(transform->Get_Y_Vector().Z, transform->Get_Z_Vector().Z);
		Real suspensionPitch = 0.0f;
		Real suspensionRoll = 0.0f;
		Real lift = 0.0f;
		draw->getPhysicsTilt(suspensionPitch, suspensionRoll, lift);
		Real turretAngle = 0.0f;
		Real turretPitch = 0.0f;
		const AIUpdateInterface* ai = object != nullptr ? object->getAI() : nullptr;
		const Bool turret = ai != nullptr && ai->getTurretRotAndPitch(TURRET_MAIN, &turretAngle, &turretPitch);
		Int points = -1;
		static const NameKeyType streamKey = TheNameKeyGenerator->nameToKey("ProjectileStreamUpdate");
		ProjectileStreamUpdate* streamUpdate = object != nullptr ? static_cast<ProjectileStreamUpdate*>(object->findUpdateModule(streamKey)) : nullptr;
		if (streamUpdate != nullptr)
		{
			Vector3 all[MAX_PROJECTILE_STREAM];
			Int count = 0;
			streamUpdate->getAllPoints(all, &count);
			points = 0;
			for (Int i = 0; i < count; ++i)
				points += all[i].X != 0.0f || all[i].Y != 0.0f ? 1 : 0;
		}
		const Real degrees = 180.0f / PI;
		// im: what the instance matrix of the drawable adds as it is drawn, - for none: its move x, y and z, and its
		// pitch and roll in degrees, like the sway of a chute, the bob of a boat or a structure that collapses.
		char instance[96] = "-";
		if (!draw->isInstanceIdentity())
		{
			const Matrix3D* matrix = draw->getInstanceMatrix();
			const Real instancePitch = -WWMath::Asin(WWMath::Clamp(matrix->Get_X_Vector().Z, -1.0f, 1.0f));
			const Real instanceRoll = WWMath::Atan2(matrix->Get_Y_Vector().Z, matrix->Get_Z_Vector().Z);
			std::snprintf(instance, sizeof(instance), "%.2f,%.2f,%.2f,%.2f,%.2f", static_cast<double>(matrix->Get_X_Translation()),
				static_cast<double>(matrix->Get_Y_Translation()), static_cast<double>(matrix->Get_Z_Translation()),
				static_cast<double>(instancePitch * degrees), static_cast<double>(instanceRoll * degrees));
		}
		ClientTrace::line("WATCH id=%u t=%s at=%s an=%.2f tl=%.2f,%.2f su=%.2f,%.2f,%.2f tu=%.2f tp=%.2f pts=%d im=%s",
			object != nullptr ? static_cast<unsigned>(object->getID()) : 0u, name.str(), ClientTrace::position(at),
			static_cast<double>(draw->getOrientation() * degrees), static_cast<double>(pitch * degrees), static_cast<double>(roll * degrees),
			static_cast<double>(suspensionPitch * degrees), static_cast<double>(suspensionRoll * degrees), static_cast<double>(lift),
			turret ? static_cast<double>(turretAngle * degrees) : -999.0, turret ? static_cast<double>(turretPitch * degrees) : -999.0, points,
			instance);
	}
	for (size_t i = 0; i < extents.size(); ++i)
	{
		if (extents[i].count > 0)
			ClientTrace::line("WATCHN t=%s n=%d lo=%s hi=%s", s_counted[i].c_str(), extents[i].count,
				ClientTrace::position(&extents[i].lo), ClientTrace::position(&extents[i].hi));
	}
}

/// The construction percent of each object of the progress templates, which the height of a structure that
/// rises follows, and the percent of the first entry of its production queue, which the clock of its button shows.
/// Every drawn frame: rf counts them, ms is the time since the trace started.
void writeProgress()
{
	++s_drawnFrames;
	if (s_progress.empty())
		return;
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s_startTime).count();
	for (Drawable* draw = TheGameClient->firstDrawable(); draw != nullptr; draw = draw->getNextDrawable())
	{
		const AsciiString& name = draw->getTemplate()->getName();
		if (std::find(s_progress.begin(), s_progress.end(), std::string(name.str())) == s_progress.end())
			continue;
		Object* object = draw->getObject();
		if (object == nullptr)
			continue;
		ProductionUpdateInterface* production = object->getProductionUpdateInterface();
		const ProductionEntry* entry = production != nullptr ? production->firstProduction() : nullptr;
		ClientTrace::line("PROGRESS rf=%u ms=%.1f id=%u t=%s cp=%.3f pp=%.3f pid=%d", static_cast<unsigned>(s_drawnFrames), ms,
			static_cast<unsigned>(object->getID()), name.str(), static_cast<double>(object->getConstructionPercent()),
			entry != nullptr ? static_cast<double>(entry->getPercentComplete()) : -1.0, entry != nullptr ? static_cast<Int>(entry->getProductionID()) : -1);
	}
}

/// The player buys a science with the points of the rank, as a button of the general's window does.
void purchaseScience(const std::string& name)
{
	const ScienceType science = TheScienceStore->getScienceFromInternalName(AsciiString(name.c_str()));
	const Player* local = ThePlayerList->getLocalPlayer();
	const Bool capable = science != SCIENCE_INVALID && local != nullptr && local->isCapableOfPurchasingScience(science);
	if (science != SCIENCE_INVALID)
	{
		GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_PURCHASE_SCIENCE);
		msg->appendIntegerArgument(science);
	}
	ClientTrace::line("ACTION science t=%s known=%d capable=%d", name.c_str(), science != SCIENCE_INVALID ? 1 : 0, capable ? 1 : 0);
}

/// What the player has selected on the screen, when it changes: the ids and the templates.
void writeSelection()
{
	std::vector<std::pair<unsigned, std::string> > selected;
	const DrawableList* drawables = TheInGameUI->getAllSelectedDrawables();
	for (DrawableListCIt it = drawables->begin(); it != drawables->end(); ++it)
	{
		const Object* object = (*it)->getObject();
		if (object != nullptr)
			selected.push_back(std::make_pair(static_cast<unsigned>(object->getID()), std::string(object->getTemplate()->getName().str())));
	}
	std::sort(selected.begin(), selected.end());
	std::string ids;
	std::string names;
	for (size_t i = 0; i < selected.size(); ++i)
	{
		char id[16];
		std::snprintf(id, sizeof(id), "%s%u", i == 0 ? "" : ",", selected[i].first);
		ids += id;
		names += (i == 0 ? "" : ",") + selected[i].second;
	}
	std::string text = (ids.empty() ? std::string("-") : ids) + " t=" + (names.empty() ? std::string("-") : names);
	if (text == s_lastSelection)
		return;
	ClientTrace::line("SELECTION n=%u ids=%s", static_cast<unsigned>(selected.size()), text.c_str());
	s_lastSelection.swap(text);
}

void runActions(UnsignedInt frame)
{
	while (s_nextAction < s_actions.size() && s_actions[s_nextAction].frame <= frame)
	{
		const TracedAction& action = s_actions[s_nextAction++];
		const Bool watching = action.verb == "watch" || action.verb == "watchcount" || action.verb == "progress" || action.verb == "passengers"
			|| action.verb == "formed" || action.verb == "vision";
		// A replay has the commands of the player from the game; it only watches as the client did.
		if (!watching && TheRecorder != nullptr && TheRecorder->isPlaybackMode())
			continue;
		if (action.verb == "select" && action.args.size() == 1)
			selectObject(action.args[0]);
		else if (action.verb == "button" && action.args.size() == 1)
			pressButton(action.args[0]);
		else if (action.verb == "build" && action.args.size() == 3)
			buildStructure(action.args[0], static_cast<Real>(std::atof(action.args[1].c_str())),
				static_cast<Real>(std::atof(action.args[2].c_str())));
		else if (action.verb == "click" && action.args.size() == 2)
			clickGround(static_cast<Real>(std::atof(action.args[0].c_str())), static_cast<Real>(std::atof(action.args[1].c_str())));
		else if (action.verb == "science" && action.args.size() == 1)
			purchaseScience(action.args[0]);
		else if (action.verb == "selectall" && action.args.size() == 1)
			selectAll(action.args[0], FALSE);
		else if (action.verb == "selectadd" && action.args.size() == 1)
			selectAll(action.args[0], TRUE);
		else if (action.verb == "garrisonat" && action.args.size() == 1)
			garrisonAt(action.args[0]);
		else if (action.verb == "forcefire" && action.args.size() == 2)
			forceFire(static_cast<Real>(std::atof(action.args[0].c_str())), static_cast<Real>(std::atof(action.args[1].c_str())));
		else if (action.verb == "beacon" && action.args.size() == 2)
			placeBeacon(static_cast<Real>(std::atof(action.args[0].c_str())), static_cast<Real>(std::atof(action.args[1].c_str())));
		else if (action.verb == "weapon" && action.args.size() == 3)
			fireWeaponAt(action.args[0], static_cast<Real>(std::atof(action.args[1].c_str())), static_cast<Real>(std::atof(action.args[2].c_str())));
		else if (action.verb == "power" && action.args.size() == 4)
			usePowerAt(action.args[0], action.args[1], static_cast<Real>(std::atof(action.args[2].c_str())),
				static_cast<Real>(std::atof(action.args[3].c_str())));
		else if (action.verb == "vision" && action.args.size() == 1)
			s_visionEvery = static_cast<UnsignedInt>(std::max(std::atoi(action.args[0].c_str()), 1));
		else if (watching && action.args.size() == 1)
		{
			(action.verb == "watch" ? s_watched : action.verb == "progress" ? s_progress : action.verb == "passengers" ? s_passengers
				: action.verb == "formed" ? s_formed : s_counted).push_back(action.args[0]);
			ClientTrace::line("ACTION %s t=%s", action.verb.c_str(), action.args[0].c_str());
		}
		else
			ClientTrace::line("ACTION unknown=%s", action.verb.c_str());
	}
}

void startTrace()
{
	s_file = std::fopen(s_path.c_str(), "w");
	if (s_file == nullptr)
	{
		s_path.clear();
		return;
	}
	ClientTrace::s_on = TRUE;
	s_started = TRUE;
	s_startTime = std::chrono::steady_clock::now();

	// A replay shows the game as the observer, unless the test wants it as one of the players: then
	// the shroud and the sounds are those of a normal game of that player.
	if (s_localSlot >= 0 && TheRecorder != nullptr && TheRecorder->isPlaybackMode())
	{
		Player* player = ThePlayerList->getPlayerFromSlotIndex(s_localSlot);
		if (player != nullptr)
			rts::changeLocalPlayer(player);
	}

	for (Int slot = 1; slot <= MAX_SLOTS; ++slot)
	{
		AsciiString name;
		name.format("Player_%d_Start", slot);
		const Waypoint* start = TheTerrainLogic->getWaypointByName(name);
		if (start != nullptr)
			s_cameraTargets.push_back(*start->getLocation());
	}
	if (s_cameraTargets.empty())
	{
		Coord3D center;
		center.zero();
		s_cameraTargets.push_back(center);
	}

	Player* local = ThePlayerList->getLocalPlayer();
	AsciiString localName;
	if (local != nullptr)
		localName.translate(local->getPlayerDisplayName());
	// frames=server: the frames of the server, which began with the wait for the players; the test
	// turns them into those of the game.
	Bool serverFrames = FALSE;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	serverFrames = AuthoritativeClient::isPuppetActive() && AuthoritativeClient::getGameFrame() == 0;
#endif
	// Which data the game loaded: the size of an INI file that the Community Patch changes tells the
	// patch from the data of the game.
	FileInfo dataInfo;
	const Int dataSize = TheFileSystem->getFileInfo("Data\\INI\\Object\\ChinaVehicle.ini", &dataInfo) ? dataInfo.sizeLow : -1;
	ClientTrace::line("START mode=%s frames=%s fps=%d mod=%s data=ChinaVehicle.ini:%d local=%s localIndex=%d map=%s cameras=%u camera=%s xres=%d yres=%d", modeName(),
		serverFrames ? "server" : "game", static_cast<Int>(LOGICFRAMES_PER_SECOND),
		TheGlobalData->m_modDir.isEmpty() ? "-" : TheGlobalData->m_modDir.str(), dataSize,
		localName.isEmpty() ? "-" : localName.str(), local != nullptr ? local->getPlayerIndex() : -1,
		TheGlobalData->m_mapName.str(), static_cast<unsigned>(s_cameraTargets.size()),
		s_play ? "player" : (!s_followPath.empty() ? "follow" : "script"), TheGlobalData->m_xResolution, TheGlobalData->m_yResolution);

	// The commands that the actions of a scenario give: what the interface of each game made of them.
	if ((s_play || !s_actionsPath.empty()) && !s_translatorsAttached)
	{
		// After the windows of the interface, which take the clicks at them, before the selection.
		s_clickTranslatorID = TheMessageStream->attachTranslator(MSGNEW("GameClientSubsystem") PlayerInputTranslator(FALSE), 45);
		s_commandTranslatorID = TheMessageStream->attachTranslator(MSGNEW("GameClientSubsystem") PlayerInputTranslator(TRUE), 999999000);
		s_translatorsAttached = TRUE;
	}
	if (!s_followPath.empty())
		loadFollowedTrace();
	if (!s_actionsPath.empty())
		loadActions();
}

void endTrace(const char* why)
{
	ClientTrace::line("END why=%s", why);
	if (s_translatorsAttached)
	{
		TheMessageStream->removeTranslator(s_clickTranslatorID);
		TheMessageStream->removeTranslator(s_commandTranslatorID);
		s_translatorsAttached = FALSE;
	}
	std::fclose(s_file);
	s_file = nullptr;
	ClientTrace::s_on = FALSE;
	s_ended = TRUE;
	TheGameEngine->setQuitting(TRUE);
}

/// The camera of the script: the start of each player in turn, from the same height, angle and
/// pitch in both ways of playing.
void updateCamera(UnsignedInt frame)
{
	const Int index = static_cast<Int>((frame / CAMERA_DWELL_FRAMES) % s_cameraTargets.size());
	const Coord3D& target = s_cameraTargets[static_cast<size_t>(index)];
	TheTacticalView->setAngleToDefault();
	TheTacticalView->setPitchToDefault();
	TheTacticalView->setZoomToDefault();
	TheTacticalView->lookAt(&target);
	if (index != s_cameraIndex)
	{
		s_cameraIndex = index;
		ClientTrace::line("CAM index=%d at=%s", index, ClientTrace::position(&target));
	}
}

void writeDrawables()
{
	Int count = 0;
	for (Drawable* draw = TheGameClient->firstDrawable(); draw != nullptr; draw = draw->getNextDrawable())
		++count;
	ClientTrace::line("DRAWS n=%d", count);
	for (Drawable* draw = TheGameClient->firstDrawable(); draw != nullptr; draw = draw->getNextDrawable())
	{
		const Object* object = draw->getObject();
		UnsignedInt64 condition[2];
		draw->getModelConditionFlags().toUnsignedInt64s(condition, 2);
		// h: hidden, also when stealthed and not detected; o: under the shroud.
		const Bool hidden = draw->isDrawableEffectivelyHidden() || draw->getStealthLook() == STEALTHLOOK_INVISIBLE;
		// tu: the angle of the main turret to the body in degrees, -1 without one.
		Real turretAngle = 0.0f;
		Real turretPitch = 0.0f;
		const AIUpdateInterface* ai = object != nullptr ? object->getAI() : nullptr;
		const Int turret = ai != nullptr && ai->getTurretRotAndPitch(TURRET_MAIN, &turretAngle, &turretPitch)
			? REAL_TO_INT_FLOOR(turretAngle * 180.0f / PI + 720.5f) % 360 : -1;
		// pts: the projectiles that the line of a stream goes through, like the flames of a Dragon Tank.
		char stream[16] = "";
		static const NameKeyType streamKey = TheNameKeyGenerator->nameToKey("ProjectileStreamUpdate");
		ProjectileStreamUpdate* streamUpdate = object != nullptr ? static_cast<ProjectileStreamUpdate*>(object->findUpdateModule(streamKey)) : nullptr;
		if (streamUpdate != nullptr)
		{
			Vector3 points[MAX_PROJECTILE_STREAM];
			Int pointCount = 0;
			streamUpdate->getAllPoints(points, &pointCount);
			Int drawn = 0;
			for (Int i = 0; i < pointCount; ++i)
				drawn += points[i].X != 0.0f || points[i].Y != 0.0f ? 1 : 0;
			std::snprintf(stream, sizeof(stream), " pts=%d", drawn);
		}
		// ic: the icons over a living object, as Drawable::drawIconUI chooses them: H healing in the last
		// three seconds, E enthusiastic and S subliminal near a propaganda tower.
		char icons[8] = "";
		if (object != nullptr && !object->isEffectivelyDead())
		{
			std::string letters;
			const BodyModuleInterface* body = object->getBodyModule();
			const UnsignedInt* healed = body != nullptr ? body->getLastHealingTimestamp() : nullptr;
			const UnsignedInt now = TheGameLogic->getFrame();
			if (healed != nullptr && body->getHealth() != body->getMaxHealth() && now > LOGICFRAMES_PER_SECOND * 3
				&& now - *healed <= LOGICFRAMES_PER_SECOND * 3 && !object->isKindOf(KINDOF_NO_HEAL_ICON))
				letters += 'H';
			if (object->testWeaponBonusCondition(WEAPONBONUSCONDITION_ENTHUSIASTIC))
				letters += 'E';
			if (object->testWeaponBonusCondition(WEAPONBONUSCONDITION_SUBLIMINAL))
				letters += 'S';
			if (!letters.empty())
				std::snprintf(icons, sizeof(icons), " ic=%s", letters.c_str());
		}
		ClientTrace::line("DRAW id=%u t=%s at=%s c=%016llx%016llx h=%d o=%d op=%.2f tu=%d%s%s",
			object != nullptr ? static_cast<unsigned>(object->getID()) : 0u, draw->getTemplate()->getName().str(),
			ClientTrace::position(draw->getPosition()), static_cast<unsigned long long>(condition[1]),
			static_cast<unsigned long long>(condition[0]), hidden ? 1 : 0,
			draw->getFullyObscuredByShroud() ? 1 : 0, static_cast<double>(draw->getEffectiveOpacity()), turret, stream, icons);
	}
}

/// The fog of the player over the map, a cell every step units, row by row from the low corner:
/// 0 the ground is seen, 1 fogged, 2 never seen.
void writeShroud()
{
	const Player* player = rts::getObservedOrLocalPlayer();
	if (player == nullptr || ThePartitionManager == nullptr)
		return;
	Region3D extent;
	TheTerrainLogic->getExtent(&extent);
	const Real width = extent.hi.x - extent.lo.x;
	const Real height = extent.hi.y - extent.lo.y;
	const Real step = std::max(50.0f, std::max(width, height) / 100.0f);
	const Int cols = static_cast<Int>(width / step);
	const Int rows = static_cast<Int>(height / step);
	if (cols <= 0 || rows <= 0)
		return;
	std::string cells;
	cells.reserve(static_cast<size_t>(cols * rows));
	for (Int row = 0; row < rows; ++row)
	{
		for (Int col = 0; col < cols; ++col)
		{
			Coord3D at;
			at.x = extent.lo.x + (col + 0.5f) * step;
			at.y = extent.lo.y + (row + 0.5f) * step;
			at.z = 0.0f;
			const CellShroudStatus status = ThePartitionManager->getShroudStatusForPlayer(player->getPlayerIndex(), &at);
			cells.push_back(status == CELLSHROUD_CLEAR ? '0' : (status == CELLSHROUD_FOGGED ? '1' : '2'));
		}
	}
	ClientTrace::line("SHROUD cols=%d rows=%d step=%.0f x=%.0f y=%.0f d=%s", cols, rows, static_cast<double>(step),
		static_cast<double>(extent.lo.x), static_cast<double>(extent.lo.y), cells.c_str());
}

/// A click at the middle of each selectable drawable on the screen: what it picks. The same camera
/// in both ways of playing puts the same objects at the same points of the screen.
void probePicks()
{
	std::vector<std::pair<UnsignedInt, ICoord2D> > targets;
	for (Drawable* draw = TheGameClient->firstDrawable(); draw != nullptr; draw = draw->getNextDrawable())
	{
		const Object* object = draw->getObject();
		if (object == nullptr || !object->isSelectable() || draw->isDrawableEffectivelyHidden() || draw->getFullyObscuredByShroud())
			continue;
		Coord3D middle = *draw->getPosition();
		middle.z += object->getGeometryInfo().getMaxHeightAbovePosition() * 0.5f;
		ICoord2D screen;
		if (TheTacticalView->worldToScreen(&middle, &screen))
			targets.push_back(std::make_pair(static_cast<UnsignedInt>(object->getID()), screen));
	}
	std::sort(targets.begin(), targets.end(),
		[](const std::pair<UnsignedInt, ICoord2D>& a, const std::pair<UnsignedInt, ICoord2D>& b) { return a.first < b.first; });
	const size_t step = targets.size() > PICKS_PER_PROBE ? targets.size() / PICKS_PER_PROBE : 1;
	for (size_t i = 0; i < targets.size(); i += step)
	{
		ICoord2D screen = targets[i].second;
		const Drawable* picked = TheTacticalView->pickDrawable(&screen, FALSE, PICK_TYPE_SELECTABLE);
		const Object* pickedObject = picked != nullptr ? picked->getObject() : nullptr;
		ClientTrace::line("PICK want=%u got=%u sx=%d sy=%d", static_cast<unsigned>(targets[i].first),
			pickedObject != nullptr ? static_cast<unsigned>(pickedObject->getID()) : 0u, screen.x, screen.y);
	}
}

const char* soundTypeName(AudioType type)
{
	switch (type)
	{
		case AT_Music: return "music";
		case AT_Streaming: return "speech";
		case AT_SoundEffect: return "sound";
	}
	return "unknown";
}

const char* soundResultName(Int result)
{
	switch (result)
	{
		case AHSV_Error: return "error";
		case AHSV_NoSound: return "nosound";
		case AHSV_Muted: return "muted";
		case AHSV_NotForLocal: return "notforlocal";
	}
	return result >= AHSV_FirstHandle ? "queued" : "other";
}

} // namespace

void ClientTrace::requestFile(const char* path)
{
	s_path = path != nullptr ? path : "";
}

Bool ClientTrace::isRequested()
{
	return !s_path.empty();
}

void ClientTrace::requestEndFrame(UnsignedInt frame)
{
	s_endFrame = frame;
}

void ClientTrace::requestLocalSlot(Int slot)
{
	s_localSlot = slot;
}

void ClientTrace::replayStarts()
{
	if (s_path.empty() || s_localSlot < 0)
		return;
	Player* player = ThePlayerList->getPlayerFromSlotIndex(s_localSlot);
	if (player != nullptr)
		rts::changeLocalPlayer(player);
}

void ClientTrace::requestActions(const char* path)
{
	s_actionsPath = path != nullptr ? path : "";
}

void ClientTrace::requestServerRules()
{
	s_serverRules = TRUE;
}

Bool ClientTrace::playsServerReplay()
{
	return !s_path.empty() && s_serverRules;
}

void ClientTrace::replayLoading()
{
	if (s_path.empty() || !s_serverRules)
		return;
	// The same rules as AuthoritativeServer.cpp sets for its games, with deterministic=1.
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	Pathfinder::setAuthoritativeServer(TRUE);
	Pathfinder::setDeterministic(TRUE);
#endif
#if RTS_ZEROHOUR && !RETAIL_COMPATIBLE_CRC
	AI::setPrioritySearch(TRUE, FALSE);
	StealthUpdate::setBoundedWake(TRUE, FALSE);
#endif
}

void ClientTrace::requestPlay()
{
	s_play = TRUE;
}

void ClientTrace::requestFollow(const char* path)
{
	s_followPath = path != nullptr ? path : "";
}

UnsignedInt ClientTrace::frame()
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (AuthoritativeClient::isPuppetActive())
	{
		const UnsignedInt game = AuthoritativeClient::getGameFrame();
		return game != 0 ? game : AuthoritativeClient::getViewFrame();
	}
#endif
	return TheGameLogic != nullptr ? TheGameLogic->getFrame() : 0;
}

void ClientTrace::line(const char* format, ...)
{
	if (s_file == nullptr)
		return;
	std::fprintf(s_file, "%u ", static_cast<unsigned>(frame()));
	va_list args;
	va_start(args, format);
	std::vfprintf(s_file, format, args);
	va_end(args);
	std::fputc('\n', s_file);
}

const char* ClientTrace::position(const Coord3D* position)
{
	static char text[4][64];
	static Int next = 0;
	char* out = text[next];
	next = (next + 1) % 4;
	if (position == nullptr)
		std::snprintf(out, sizeof(text[0]), "-");
	else
		std::snprintf(out, sizeof(text[0]), "%.0f,%.0f,%.0f", static_cast<double>(position->x), static_cast<double>(position->y),
			static_cast<double>(position->z));
	return out;
}

void ClientTrace::update()
{
	if (s_path.empty() || s_ended)
		return;
	if (!s_started)
	{
		if (worldShows())
			startTrace();
		return;
	}
	if (!TheGameLogic->isInGame())
	{
		endTrace("gameover");
		return;
	}

	const UnsignedInt now = frame();
	if (!s_followPath.empty())
	{
		replayClicks(now);
		const TracedView* view = followedView(now);
		if (view != nullptr)
			applyView(*view);
	}
	else if (!s_play)
		updateCamera(now);
	writeProgress();
	if (now == s_lastFrame)
		return;
	runActions(now);
	writeSelection();
	writeWatched();
	if (s_play)
	{
		// The camera of the player, once a frame of the game, when it moved.
		TracedView view;
		readView(view);
		std::string text = viewText(view);
		if (text != s_lastView)
		{
			line("VIEW %s", text.c_str());
			s_lastView.swap(text);
		}
	}
	if (crossed(now, LIVE_AUDIO_FRAMES))
	{
		line("LIVE listener=%s sound=%.2f sound3d=%.2f music=%.2f speech=%.2f", position(TheAudio->getListenerPosition()),
			static_cast<double>(TheAudio->getVolume(AudioAffect_Sound)), static_cast<double>(TheAudio->getVolume(AudioAffect_Sound3D)),
			static_cast<double>(TheAudio->getVolume(AudioAffect_Music)), static_cast<double>(TheAudio->getVolume(AudioAffect_Speech)));
		TheAudio->traceLiveAudio();
	}
	// The CRC of the world, at the frames at which the server logs it. Only a replay has the world.
	if (TheRecorder != nullptr && TheRecorder->isPlaybackMode() && now % CRC_FRAMES == 0)
		line("CRC crc=%08x", static_cast<unsigned>(TheGameLogic->getCRC(CRC_RECALC)));
	if (crossed(now, DRAWABLE_FRAMES))
	{
		writeDrawables();
		writeShroud();
	}
	if (crossed(now, PICK_FRAMES))
		probePicks();
	s_lastFrame = now;

	if (s_endFrame > 0 && now >= s_endFrame)
		endTrace("frames");
}

void ClientTrace::soundAdded(const AudioEventRTS* event, Int result)
{
	if (!s_on || event == nullptr)
		return;
	AudioEventRTS copy(*event);
	const AudioEventInfo* info = copy.getAudioEventInfo();
	const char* owner = "none";
	const Coord3D* at = nullptr;
	UnsignedInt ownerID = 0;
	AsciiString ownerTemplate("-");
	switch (copy.getOwnerType())
	{
		case OT_Positional:
			owner = "pos";
			at = copy.getPosition();
			break;
		case OT_Object:
		{
			owner = "obj";
			ownerID = static_cast<UnsignedInt>(copy.getObjectID());
			const Object* object = TheGameLogic->findObjectByID(copy.getObjectID());
			if (object != nullptr)
			{
				at = object->getPosition();
				ownerTemplate = object->getTemplate()->getName();
			}
			break;
		}
		case OT_Drawable:
		{
			owner = "draw";
			const Drawable* draw = TheGameClient->findDrawableByID(copy.getDrawableID());
			if (draw != nullptr)
			{
				at = draw->getPosition();
				ownerTemplate = draw->getTemplate()->getName();
				if (draw->getObject() != nullptr)
					ownerID = static_cast<UnsignedInt>(draw->getObject()->getID());
			}
			break;
		}
		case OT_Dead:
			owner = "dead";
			break;
		default:
			break;
	}
	line("SND name=%s type=%s world=%d owner=%s id=%u t=%s at=%s player=%d res=%s", copy.getEventName().str(),
		info != nullptr ? soundTypeName(info->m_soundType) : "unknown", info != nullptr && BitIsSet(info->m_type, ST_WORLD) ? 1 : 0,
		owner, static_cast<unsigned>(ownerID), ownerTemplate.str(), position(at), copy.getPlayerIndex(), soundResultName(result));
}

void ClientTrace::command(const char* tag, const GameMessage* msg)
{
	if (!s_on || msg == nullptr)
		return;
	// The type and the first arguments, enough to tell the commands apart.
	char args[160];
	size_t used = 0;
	args[0] = 0;
	const Int count = std::min<Int>(msg->getArgumentCount(), 3);
	for (Int i = 0; i < count && used < sizeof(args) - 40; ++i)
	{
		const GameMessageArgumentType* arg = msg->getArgument(i);
		Int written = 0;
		switch (msg->getArgumentDataType(i))
		{
			case ARGUMENTDATATYPE_INTEGER: written = std::snprintf(args + used, sizeof(args) - used, " i=%d", arg->integer); break;
			case ARGUMENTDATATYPE_OBJECTID: written = std::snprintf(args + used, sizeof(args) - used, " o=%u", static_cast<unsigned>(arg->objectID)); break;
			case ARGUMENTDATATYPE_LOCATION: written = std::snprintf(args + used, sizeof(args) - used, " at=%s", position(&arg->location)); break;
			case ARGUMENTDATATYPE_BOOLEAN: written = std::snprintf(args + used, sizeof(args) - used, " b=%d", arg->boolean ? 1 : 0); break;
			default: break;
		}
		if (written > 0)
			used += static_cast<size_t>(written);
	}
	line("%s type=%s player=%d n=%d%s", tag, msg->getCommandAsString(), msg->getPlayerIndex(), static_cast<int>(msg->getArgumentCount()), args);
}

void ClientTrace::message(const UnicodeString& text)
{
	if (!s_on)
		return;
	AsciiString ascii;
	ascii.translate(text);
	line("MSG %s", ascii.str());
}
