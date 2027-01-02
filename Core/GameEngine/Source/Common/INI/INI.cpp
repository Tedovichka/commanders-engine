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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: INI.cpp //////////////////////////////////////////////////////////////////////////////////
// Author: Colin Day, November 2001
// Desc:   INI Reader
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#define DEFINE_DEATH_NAMES

#include "Common/INI.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/INIException.h"
#include "Common/INIEdits.h"
#include "Common/INIRules.h"

#include "Common/DamageFX.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/LocalFileSystem.h"
#include "Common/GameAudio.h"
#include "Common/Science.h"
#include "Common/SpecialPower.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "Common/Xfer.h"
#include "Common/XferCRC.h"

#include "GameClient/Anim2D.h"
#include "GameClient/Color.h"
#include "GameClient/FXList.h"
#include "GameClient/GameText.h"
#include "GameClient/Image.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/Armor.h"
#include "GameLogic/ExperienceTracker.h"
#include "GameLogic/FPUControl.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/Weapon.h"

#if __cplusplus >= 201611L
#define USE_STD_FROM_CHARS_PARSING 1
#else
#define USE_STD_FROM_CHARS_PARSING 0
#endif

#if USE_STD_FROM_CHARS_PARSING
#include <charconv>
#include <cstdlib>
#include <string_view>
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE DATA ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

static Xfer *s_xfer = nullptr;

//-------------------------------------------------------------------------------------------------
// TheSuperHackers @feature tedovichka 22/12/2026 The check of the data (-checkINI), see INI::isChecking. Its report goes
// to the console, a line for each finding, as "INI check: <KIND> <file>:<line> [<block>]: <what>". The kinds that stop
// the game without the check: ERROR, UNKNOWN-BLOCK, MISSING-FILE, SUBSYSTEM. The others it goes past: UNKNOWN-FIELD
// (skipped), MISSING (a name of a thing that no INI defines, taken as none), DUPLICATE (the block skipped). FILE lines
// name each INI file read and where it came from, EDITED those the edits of a mod changed, LOOSE the files read from
// elsewhere for a mod (FileSystem::aliasLoose), UNUSED-EDIT the edits that changed nothing.
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
// TheSuperHackers @feature tedovichka 22/12/2026 The edits of a mod (mod.ini: Edits = <file>), applied to each INI file
// as it is read, see INIEdits.h.
//-------------------------------------------------------------------------------------------------
static IniEdits& theEdits()
{
	static IniEdits edits;
	return edits;
}

Bool INI::s_checking = FALSE;
static char s_checkReason[512] = "";

struct CheckCount
{
	const char* kind;
	Bool stops;
	Int count;
};
static CheckCount s_checkCounts[] =
{
	{ "ERROR", TRUE, 0 },
	{ "UNKNOWN-BLOCK", TRUE, 0 },
	{ "MISSING-FILE", TRUE, 0 },
	{ "SUBSYSTEM", TRUE, 0 },
	{ "UNKNOWN-FIELD", FALSE, 0 },
	{ "MISSING", FALSE, 0 },
	{ "DUPLICATE", FALSE, 0 },
	{ "FILE", FALSE, 0 },
	{ "EDITED", FALSE, 0 },
	{ "UNUSED-EDIT", FALSE, 0 },
	{ "LOOSE", FALSE, 0 },
};

static void writeCheckLine(const char* kind, const char* text)
{
	for (CheckCount& c : s_checkCounts)
		if (strcmp(c.kind, kind) == 0)
			++c.count;
	printf("INI check: %s %s\n", kind, text);
	fflush(stdout);
}

// The reason noted for the error being reported, else the one given; a note is used once.
static AsciiString takeCheckReason(const char* otherwise)
{
	AsciiString reason = s_checkReason[0] != '\0' ? s_checkReason : otherwise;
	s_checkReason[0] = '\0';
	return reason;
}

AsciiString INI::describeCurrentException()
{
	AsciiString what;
	try
	{
		throw;
	}
	catch (INIException& e)
	{
		what = e.mFailureMessage != nullptr ? e.mFailureMessage : "an INIException";
		what.trimEnd();
	}
	catch (decltype(INI_INVALID_DATA))
	{
		// Every error of the reader has this code.
		what = "a value or name that does not read";
	}
	catch (ErrorCode code)
	{
		what.format("error code 0x%08X", (UnsignedInt)code);
	}
	catch (...)
	{
		what = "an exception";
	}
	return takeCheckReason(what.str());
}

// A line of an INI file without the white space around it.
static AsciiString checkTrimmed(const char* line)
{
	AsciiString text = line;
	text.trim();
	return text;
}

// Where a file the INI reads comes from: a loose file of the game folder, or the archive that holds it.
static AsciiString fileOrigin(const AsciiString& filename)
{
	AsciiString from;
	if (TheLocalFileSystem != nullptr && !FileSystem::isHiddenLoose(filename.str()) && !FileSystem::isForeignLoose(filename.str())
		&& TheLocalFileSystem->doesFileExist(filename.str()))
		from = "the game folder, as a loose file";
	else if (TheArchiveFileSystem != nullptr)
		from = TheArchiveFileSystem->getArchiveNameForFile(filename);
	return from;
}

void INI::noteCheckReason(const char* format, ...)
{
	if (!s_checking)
		return;
	va_list args;
	va_start(args, format);
	vsnprintf(s_checkReason, sizeof(s_checkReason), format, args);
	va_end(args);
}

void INI::reportCheck(UnsignedInt lineNum, const char* kind, const char* format, ...)
{
	char what[2048];
	va_list args;
	va_start(args, format);
	vsnprintf(what, sizeof(what), format, args);
	va_end(args);
	char text[3072];
	snprintf(text, sizeof(text), "%s:%u [%s]: %s", m_filename.str(), lineNum, m_checkBlock.str(), what);
	writeCheckLine(kind, text);
}

void INI::reportMissingReference(const char* kind, const char* name)
{
	if (s_checking && name != nullptr && stricmp(name, "None") != 0)
		reportCheck(m_lineNum, "MISSING", "no INI defines the %s '%s' (taken as none): '%s'", kind, name, checkTrimmed(m_checkLine).str());
}

void INI::reportCheckOther(const char* kind, const char* format, ...)
{
	char text[2048];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	writeCheckLine(kind, text);
}

Int INI::finishCheck()
{
	for (const std::string& unused : theEdits().unused())
		reportCheckOther("UNUSED-EDIT", "the edit of line %s changed nothing", unused.c_str());
	AsciiString counts;
	Bool stops = FALSE;
	for (const CheckCount& c : s_checkCounts)
	{
		AsciiString one;
		one.format("%s%s %d", counts.isEmpty() ? "" : ", ", c.kind, c.count);
		counts.concat(one);
		if (c.stops && c.count > 0)
			stops = TRUE;
	}
	printf("INI check: done: %s; %s\n", counts.str(), stops ? "the game would stop" : "nothing that stops the game");
	fflush(stdout);
	return stops ? 3 : 0;
}

// The files of INI::addAfter, in the order of mod.ini.
struct AfterFile
{
	std::string key;
	std::string file;
	INILoadType loadType;
};
static std::vector<AfterFile> s_after;

// The name of a file of the game as loadFileDirectory gets it: no extension, one kind of slash, one case.
static std::string afterKey(const char* name)
{
	std::string key = name;
	for (char& c : key)
		c = c == '/' ? '\\' : (char)tolower((unsigned char)c);
	if (key.size() > 4 && key.compare(key.size() - 4, 4, ".ini") == 0)
		key.resize(key.size() - 4);
	return key;
}

void INI::addAfter(const char* gameFile, const char* file, INILoadType loadType)
{
	AfterFile after = { afterKey(gameFile), file, loadType };
	for (char& c : after.file)
		c = c == '/' ? '\\' : c;
	// The command line may be read more than once.
	for (const AfterFile& known : s_after)
	{
		if (known.key == after.key && known.file == after.file)
			return;
	}
	s_after.push_back(after);
}

void INI::addEdits(const char* source, const char* text, size_t size)
{
	std::vector<std::string> errors;
	theEdits().parse(std::string(text, size), errors);
	for (const std::string& error : errors)
	{
		printf("Edits of the INI files '%s': line %s\n", source, error.c_str());
		if (s_checking)
			reportCheckOther("ERROR", "%s:%s (an edit that does not read)", source, error.c_str());
	}
	fflush(stdout);
}

Bool INI::checkNextLineIsDeeper(UnsignedInt indent) const
{
	unsigned pos = m_readBufferNext;
	while (pos < m_readBufferUsed)
	{
		// White space as readLine makes it: every character from 1 to 32 but the end of the line.
		UnsignedInt lineIndent = 0;
		while (pos < m_readBufferUsed && m_readBuffer[pos] != '\n' && m_readBuffer[pos] > 0 && m_readBuffer[pos] <= ' ')
		{
			++pos;
			++lineIndent;
		}
		if (pos >= m_readBufferUsed)
			return FALSE;
		if (m_readBuffer[pos] == '\n' || m_readBuffer[pos] == ';')
		{
			// An empty line or a comment: the next one.
			while (pos < m_readBufferUsed && m_readBuffer[pos] != '\n')
				++pos;
			++pos;
			continue;
		}
		return lineIndent > indent;
	}
	return FALSE;
}

void INI::checkSkipBlock(UnsignedInt indent)
{
	while (!m_endOfFile)
	{
		readLine();
		if (m_checkLineIsEnd && m_checkIndent <= indent)
			return;
	}
}

void INI::checkRecover(UnsignedInt lineNum, UnsignedInt indent)
{
	if (m_lineNum == lineNum)
	{
		// Nothing read past the line: a block it opened is still ahead.
		if (checkNextLineIsDeeper(indent))
			checkSkipBlock(indent);
	}
	else if (!(m_checkLineIsEnd && m_checkIndent <= indent))
	{
		// Stopped inside the block the line opened.
		checkSkipBlock(indent);
	}
}

//-------------------------------------------------------------------------------------------------
/** This is the table of data types we can have in INI files.  To add a new data type
	* block make a new entry in this table and add an appropriate parsing function */
//-------------------------------------------------------------------------------------------------
extern void parseReallyLowMHz( INI* ini);		// yeah, so sue me (srj)
struct BlockParse
{
	const char *token;
	INIBlockParse parse;
};
static const BlockParse theTypeTable[] =
{
	{ "AIData",                         INI::parseAIDataDefinition },
	{ "Animation",                      INI::parseAnim2DDefinition },
	{ "Armor",                          INI::parseArmorDefinition },
	{ "AudioEvent",                     INI::parseAudioEventDefinition },
	{ "AudioSettings",                  INI::parseAudioSettingsDefinition },
	{ "BenchProfile",                   INI::parseBenchProfile },
	{ "Bridge",                         INI::parseTerrainBridgeDefinition },
	{ "Campaign",                       INI::parseCampaignDefinition },
	{ "ChallengeGenerals",              INI::parseChallengeModeDefinition },
	{ "CommandButton",                  INI::parseCommandButtonDefinition },
	{ "CommandMap",                     INI::parseMetaMapDefinition },
	{ "CommandSet",                     INI::parseCommandSetDefinition },
	{ "ControlBarResizer",              INI::parseControlBarResizerDefinition },
	{ "ControlBarScheme",               INI::parseControlBarSchemeDefinition },
	{ "CrateData",                      INI::parseCrateTemplateDefinition },
	{ "Credits",                        INI::parseCredits },
	{ "DamageFX",                       INI::parseDamageFXDefinition },
	{ "DialogEvent",                    INI::parseDialogDefinition },
	{ "DrawGroupInfo",                  INI::parseDrawGroupNumberDefinition },
	{ "DynamicGameLOD",                 INI::parseDynamicGameLODDefinition },
	{ "EvaEvent",                       INI::parseEvaEvent },
	{ "FXList",                         INI::parseFXListDefinition },
	{ "GameData",                       INI::parseGameDataDefinition },
	{ "HeaderTemplate",                 INI::parseHeaderTemplateDefinition },
	{ "InGameUI",                       INI::parseInGameUIDefinition },
	{ "LODPreset",                      INI::parseLODPreset },
	{ "Language",                       INI::parseLanguageDefinition },
	{ "Locomotor",                      INI::parseLocomotorTemplateDefinition },
	{ "MapCache",                       INI::parseMapCacheDefinition },
	{ "MapData",                        INI::parseMapDataDefinition },
	{ "MappedImage",                    INI::parseMappedImageDefinition },
	{ "MiscAudio",                      INI::parseMiscAudio },
	{ "Mouse",                          INI::parseMouseDefinition },
	{ "MouseCursor",                    INI::parseMouseCursorDefinition },
	{ "MultiplayerColor",               INI::parseMultiplayerColorDefinition },
	{ "MultiplayerSettings",            INI::parseMultiplayerSettingsDefinition },
	{ "MultiplayerStartingMoneyChoice", INI::parseMultiplayerStartingMoneyChoiceDefinition },
	{ "MusicTrack",                     INI::parseMusicTrackDefinition },
	{ "Object",                         INI::parseObjectDefinition },
	{ "ObjectCreationList",             INI::parseObjectCreationListDefinition },
	{ "ObjectReskin",                   INI::parseObjectReskinDefinition },
	{ "OnlineChatColors",               INI::parseOnlineChatColorDefinition },
	{ "ParticleSystem",                 INI::parseParticleSystemDefinition },
	{ "PlayerTemplate",                 INI::parsePlayerTemplateDefinition },
	{ "Rank",                           INI::parseRankDefinition },
	{ "ReallyLowMHz",                   parseReallyLowMHz },
	{ "Road",                           INI::parseTerrainRoadDefinition },
	{ "Science",                        INI::parseScienceDefinition },
	{ "ScriptAction",                   ScriptEngine::parseScriptAction },
	{ "ScriptCondition",                ScriptEngine::parseScriptCondition },
	{ "ShellMenuScheme",                INI::parseShellMenuSchemeDefinition },
	{ "SpecialPower",                   INI::parseSpecialPowerDefinition },
	{ "StaticGameLOD",                  INI::parseStaticGameLODDefinition },
	{ "Terrain",                        INI::parseTerrainDefinition },
	{ "Upgrade",                        INI::parseUpgradeDefinition },
	{ "Video",                          INI::parseVideoDefinition },
	{ "WaterSet",                       INI::parseWaterSettingDefinition },
	{ "WaterTransparency",              INI::parseWaterTransparencyDefinition },
	{ "Weapon",                         INI::parseWeaponTemplateDefinition },
	{ "Weather",                        INI::parseWeatherDefinition },
	{ "WebpageURL",                     INI::parseWebpageURLDefinition },
	{ "WindowTransition",               INI::parseWindowTransitions },
};


///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE FUNCTIONS //////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
Bool INI::isValidINIFilename( const char *filename )
{
	if( filename == nullptr )
		return FALSE;

	return endsWithNoCase(filename, ".ini");
}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PUBLIC FUNCTIONS ///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
INI::INI()
{

	m_readBuffer = nullptr;
	m_readBufferNext = 0;
	m_readBufferUsed = 0;
	m_filename					= "None";
	m_loadType					= INI_LOAD_INVALID;
	m_lineNum						= 0;
	m_buffer[0]					= 0;
	m_endOfFile					= FALSE;
#ifdef DEBUG_CRASHING
	m_curBlockStart[0]	= 0;
#endif
	m_checkLine[0] = 0;
	m_checkIndent = 0;
	m_checkLineIsEnd = FALSE;

}

//-------------------------------------------------------------------------------------------------
UnsignedInt INI::loadFileDirectory( AsciiString fileDirName, INILoadType loadType, Xfer *pXfer, LoadFlags loadFlags )
{
	UnsignedInt filesRead = 0;

	AsciiString iniDir = fileDirName;
	AsciiString iniFile = fileDirName;

	char ext[] = ".ini";

	if (iniDir.endsWithNoCase(ext))
	{
		iniDir.truncateBy(ARRAY_SIZE(ext)-1);
	}

	if (!iniFile.endsWithNoCase(ext))
	{
		iniFile.concat(ext);
	}

	if (TheFileSystem->doesFileExist(iniFile.str()))
	{
		filesRead += load(iniFile, loadType, pXfer);
	}

	// Load any additional ini files from a "filename" directory and its subdirectories.
	filesRead += loadDirectory(iniDir, loadType, pXfer, loadFlags & ~LoadFlags_ExpectFileFound);

	// The files of a mod that go after this one.
	const std::string key = afterKey(fileDirName.str());
	for (const AfterFile& after : s_after)
	{
		if (after.key == key)
			filesRead += load(after.file.c_str(), after.loadType, pXfer);
	}

	// Expect to open and load at least one file.
	const Bool expectFileFound = (loadFlags & LoadFlags_ExpectFileFound) != 0;
	if (expectFileFound && filesRead == 0)
	{
		if (s_checking)
		{
			reportCheckOther("MISSING-FILE", "%s: neither the file nor any *.ini in %s\\", iniFile.str(), iniDir.str());
			return 0;
		}
		throw INI_CANT_OPEN_FILE;
	}

	return filesRead;
}

//-------------------------------------------------------------------------------------------------
/** Load all INI files in the specified directory (and subdirectories if indicated).
	* If we are to load subdirectories, we will load them *after* we load all the
	* files in the current directory */
//-------------------------------------------------------------------------------------------------
UnsignedInt INI::loadDirectory( AsciiString dirName, INILoadType loadType, Xfer *pXfer, LoadFlags loadFlags )
{
	UnsignedInt filesRead = 0;

	// sanity
	if( dirName.isEmpty() )
		throw INI_INVALID_DIRECTORY;

	const Bool subdirs = (loadFlags & LoadFlags_SearchSubDirs) != 0;
	FilenameList filenameList;
	dirName.concat('\\');
	TheFileSystem->getFileListInDirectory(dirName, "*.ini", filenameList, subdirs);
	// Load the INI files in the dir now, in a sorted order.  This keeps things the same between machines
	// in a network game.
	FilenameList::const_iterator it = filenameList.begin();
	while (it != filenameList.end())
	{
		AsciiString tempname;
		tempname = (*it).str() + dirName.getLength();

		if (getFirstPathSeparator(tempname.str()) == nullptr) {
			// this file doesn't reside in a subdirectory, load it first.
			filesRead += load( *it, loadType, pXfer );
		}
		++it;
	}

	it = filenameList.begin();
	while (it != filenameList.end())
	{
		AsciiString tempname;
		tempname = (*it).str() + dirName.getLength();

		if (getFirstPathSeparator(tempname.str()) != nullptr) {
			filesRead += load( *it, loadType, pXfer );
		}
		++it;
	}

	// Expect to open and load at least one file.
	const Bool expectFileFound = (loadFlags & LoadFlags_ExpectFileFound) != 0;
	if (expectFileFound && filesRead == 0)
	{
		if (s_checking)
		{
			reportCheckOther("MISSING-FILE", "no *.ini in %s", dirName.str());
			return 0;
		}
		throw INI_CANT_OPEN_FILE;
	}

	return filesRead;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::prepFile( AsciiString filename, INILoadType loadType )
{
	// if we have a file open already -- we can't do another one
	if( m_readBuffer != nullptr )
	{

		DEBUG_CRASH(( "INI::load, cannot open file '%s', file already open", filename.str() ));
		throw INI_FILE_ALREADY_OPEN;

	}

	// open the file
	File* file = TheFileSystem->openFile(filename.str(), File::READ);
	if( file == nullptr )
	{

		DEBUG_CRASH(( "INI::load, cannot open file '%s'", filename.str() ));
		throw INI_CANT_OPEN_FILE;

	}

	m_readBufferNext = 0;
	m_readBufferUsed = file->size();
	m_readBuffer = file->readEntireAndClose();

	// TheSuperHackers @feature tedovichka 22/12/2026 The edits of a mod for this file (see INIEdits.h), before the text is read.
	if (!theEdits().empty() && theEdits().appliesTo(filename.str()))
	{
		int changed = 0;
		const std::string edited = theEdits().apply(filename.str(), std::string(m_readBuffer, m_readBufferUsed), changed);
		if (changed > 0)
		{
			delete[] m_readBuffer;
			m_readBuffer = NEW char[edited.size() + 1];
			memcpy(m_readBuffer, edited.data(), edited.size());
			m_readBufferUsed = (unsigned)edited.size();
		}
		if (s_checking && changed > 0)
			reportCheckOther("EDITED", "%s: %d lines changed by the edits of the mod", filename.str(), changed);
	}

	// save our filename
	m_filename = filename;

	// save our load type
	m_loadType = loadType;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::unPrepFile()
{
	// delete the buffer
	delete[] m_readBuffer;
	m_readBuffer = nullptr;
	m_readBufferNext = 0;
	m_readBufferUsed = 0;

	m_filename = "None";
	m_loadType = INI_LOAD_INVALID;
	m_lineNum = 0;
	m_endOfFile = FALSE;
	s_xfer = nullptr;
}

//-------------------------------------------------------------------------------------------------
static INIBlockParse findBlockParse(const char* token)
{
	for (size_t i = 0; i < ARRAY_SIZE(theTypeTable); ++i)
	{
		if (strcmp(theTypeTable[i].token, token) == 0)
		{
			return theTypeTable[i].parse;
		}
	}

	return nullptr;
}

//-------------------------------------------------------------------------------------------------
static INIFieldParseProc findFieldParse(const FieldParse* parseTable, const char* token, int& offset, const void*& userData)
{
	const FieldParse* parse = parseTable;
	for (; parse->token; ++parse)
	{
		if (strcmp( parse->token, token ) == 0)
		{
			offset = parse->offset;
			userData = parse->userData;
			return parse->parse;
		}
	}

	if (!parse->token && parse->parse)
	{
		offset = parse->offset;
		userData = token;
		return parse->parse;
	}
	else
	{
		return nullptr;
	}
}

//-------------------------------------------------------------------------------------------------
/** Load and parse an INI file */
//-------------------------------------------------------------------------------------------------
UnsignedInt INI::load( AsciiString filename, INILoadType loadType, Xfer *pXfer )
{
	setFPMode(); // so we have consistent Real values for GameLogic -MDC

	s_xfer = pXfer;
	if (s_checking)
	{
		if (!TheFileSystem->doesFileExist(filename.str()))
		{
			reportCheckOther("MISSING-FILE", "%s", filename.str());
			return 0;
		}
		const AsciiString from = fileOrigin(filename);
		reportCheckOther("FILE", "%s from %s", filename.str(), from.isEmpty() ? "an unknown place" : from.str());
	}
	prepFile(filename, loadType);

	try
	{

		// read all lines in the file
		DEBUG_ASSERTCRASH( m_endOfFile == FALSE, ("INI::load, EOF at the beginning!") );
		while( m_endOfFile == FALSE )
		{
			// read this line
			readLine();

			AsciiString currentLine = m_buffer;
			const UnsignedInt blockLineNum = m_lineNum;
			const UnsignedInt blockIndent = m_checkIndent;

			// the first word is the type of data we're processing
			const char *token = strtok( m_buffer, getSeps() );
			if( token )
			{
				INIBlockParse parse = findBlockParse(token);
				if (parse)
				{
					#ifdef DEBUG_CRASHING
					static_assert(ARRAY_SIZE(m_curBlockStart) >= ARRAY_SIZE(m_buffer), "Incorrect array size");
					strcpy(m_curBlockStart, m_buffer);
					#endif
					if (s_checking)
					{
						m_checkBlock = checkTrimmed(currentLine.str());
						s_checkReason[0] = '\0';
					}
					try {
						(*parse)( this );

					} catch (...) {
						DEBUG_CRASH(("Error parsing block '%s' in INI file '%s'", token, m_filename.str()) );
						if (s_checking)
						{
							// A block of the top level always has a body up to its End.
							const AsciiString what = describeCurrentException();
							reportCheck(m_lineNum, "ERROR", "the block stops at line %u: %s", m_lineNum, what.str());
							if (m_lineNum == blockLineNum || !(m_checkLineIsEnd && m_checkIndent <= blockIndent))
								checkSkipBlock(blockIndent);
							m_checkBlock.clear();
							continue;
						}
						// TheSuperHackers @feature tedovichka 04/11/2026 The error says where the file came from: a loose
						// file of the game folder, or the archive that holds it, as the archive of a mod left there.
						const AsciiString from = fileOrigin(m_filename);
						char buff[1024];
						snprintf(buff, ARRAY_SIZE(buff), "Error parsing INI file '%s'%s%s (Line: '%s')\n",
							m_filename.str(), from.isEmpty() ? "" : " of ", from.str(), currentLine.str());

						throw INIException(buff);
					}
					#ifdef DEBUG_CRASHING
						strcpy(m_curBlockStart, "NO_BLOCK");
					#endif
					if (s_checking)
					{
						// A block that its parser left unread, as a weapon defined twice: past its body.
						if (m_lineNum == blockLineNum && checkNextLineIsDeeper(blockIndent))
						{
							reportCheck(blockLineNum, "DUPLICATE", "the block is not read (defined before?), skipped");
							checkSkipBlock(blockIndent);
						}
						m_checkBlock.clear();
					}
				}
				else
				{
					DEBUG_CRASH( ("[LINE: %d - FILE: '%s'] Unknown block '%s'",
														 getLineNum(), getFilename().str(), token ) );
					if (s_checking)
					{
						m_checkBlock = checkTrimmed(currentLine.str());
						reportCheck(blockLineNum, "UNKNOWN-BLOCK", "'%s' is no block of this game", token);
						checkRecover(blockLineNum, blockIndent);
						m_checkBlock.clear();
						continue;
					}
					throw INI_UNKNOWN_TOKEN;
				}

			}

		}
	}
	catch (...)
	{
		unPrepFile();

		// propagate the exception.
		throw;
	}

	unPrepFile();

	// TheSuperHackers @info tedovichka 15/11/2026 COMMANDERS_INI_TRACE in the environment: the data checksum after each INI
	// file that it covers, on the output, to find where the checksums of two builds part (the Android app's arm64 against
	// the Linux server's x86_64).
	if (pXfer != nullptr && pXfer->getXferMode() == XFER_CRC)
	{
		static const bool trace = getenv("COMMANDERS_INI_TRACE") != nullptr;
		if (trace)
			printf("INI CRC %08X after %s, %d lines\n", static_cast<unsigned>(static_cast<XferCRC*>(pXfer)->getCRC()), filename.str(),
				getLineNum());
	}

	return 1;
}

#if RTS_LINUX_SERVER
//-------------------------------------------------------------------------------------------------
// TheSuperHackers @build tedovichka 01/11/2026 The Linux server cuts the colors of the chat of
// GameSpy, the menus of the shell and the web pages, and reads past their blocks up to their End.
//-------------------------------------------------------------------------------------------------
void INI::parseOnlineChatColorDefinition( INI* ini )
{
	for (;;)
	{
		ini->readLine();
		const char* field = strtok( ini->m_buffer, INI::getSeps() );
		if( ini->isEOF() || ( field != nullptr && stricmp( field, getEndToken() ) == 0 ) )
			return;
	}
}

void INI::parseShellMenuSchemeDefinition( INI* ini ) { parseOnlineChatColorDefinition( ini ); }
void INI::parseWebpageURLDefinition( INI* ini ) { parseOnlineChatColorDefinition( ini ); }
#endif

//-------------------------------------------------------------------------------------------------
/** Read a line from the already open file.  Any comments will be removed and
	* therefore ignored from any given line
	* 
	* TheSuperHackers @performance xezon 18/01/2026 The file contents are now read directly from a
	* full File Ram buffer into the INI Line Buffer without a third buffer in between.
	*/
//-------------------------------------------------------------------------------------------------
void INI::readLine()
{
	// sanity
	DEBUG_ASSERTCRASH( m_readBuffer, ("readLine(), read buffer is null") );

	if (m_endOfFile)
	{
		*m_buffer = 0;
	}
	else
	{
		// read up till the newline or semicolon character, or until out of space
		char *p = m_buffer;
		while (p != m_buffer+INI_MAX_CHARS_PER_LINE)
		{
			// test end of read buffer
			if (m_readBufferNext==m_readBufferUsed)
			{
				m_endOfFile = true;
				*p = 0;
				break;
			}

			// get next character
			*p = m_readBuffer[m_readBufferNext++];

			// check for new line
			if (*p == '\n')
			{
				*p = 0;
				break;
			}

			DEBUG_ASSERTCRASH(*p != '\t', ("tab characters are not allowed in INI files (%s). please check your editor settings. Line Number %d", m_filename.str(), getLineNum()));

			// if this is a semicolon, that represents the start of a comment
			if (*p == ';')
			{
				*p = 0;
			}

			// make whitespace characters actual spaces
			else if (*p > 0 && *p < 32)
			{
				*p = ' ';
			}

			p++;
		}

		*p = 0;

		// increase our line count
		m_lineNum++;

		// check for at the max
		if ( p == m_buffer+INI_MAX_CHARS_PER_LINE )
		{
			DEBUG_CRASH( ("Buffer too small (%d) and was truncated, increase INI_MAX_CHARS_PER_LINE", INI_MAX_CHARS_PER_LINE) );
		}
	}

	if (s_checking)
	{
		// The line as it was, its indent and whether it ends a block, for the check's report and its way past an error.
		strcpy(m_checkLine, m_buffer);
		const char* c = m_buffer;
		while (*c == ' ')
			++c;
		m_checkIndent = (UnsignedInt)(c - m_buffer);
		m_checkLineIsEnd = strnicmp(c, getEndToken(), 3) == 0 && (c[3] == '\0' || c[3] == ' ' || c[3] == '=');
	}

	if (s_xfer)
	{
		// COMMANDERS_INI_TRACE=lines: each line that the data checksum covers, with the file (see INI::load).
		static const bool traceLines = getenv("COMMANDERS_INI_TRACE") != nullptr && strcmp(getenv("COMMANDERS_INI_TRACE"), "lines") == 0;
		if (traceLines)
			printf("INI LINE %s:%d [%s]\n", m_filename.str(), m_lineNum, m_buffer);
		s_xfer->xferUser( m_buffer, sizeof( char ) * strlen( m_buffer ) );
		//DEBUG_LOG(("Xfer val is now 0x%8.8X in %s, line %s", ((XferCRC *)s_xfer)->getCRC(), m_filename.str(), m_buffer));
	}
}

//-------------------------------------------------------------------------------------------------
/** Parse UnsignedByte from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseUnsignedByte( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	Int value = scanInt(token);
	if (value < 0 || value > 255)
	{
		DEBUG_CRASH(("Bad value INI::parseUnsignedByte"));
		throw ERROR_BUG;
	}
	*(Byte *)store = (Byte)value;
}

//-------------------------------------------------------------------------------------------------
/** Parse signed short from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseShort( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	Int value = scanInt(token);
	if (value < -32768 || value > 32767)
	{
		DEBUG_CRASH(("Bad value INI::parseShort"));
		throw ERROR_BUG;
	}
	*(Short *)store = (Short)value;
}

//-------------------------------------------------------------------------------------------------
/** Parse unsigned short from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseUnsignedShort( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	Int value = scanInt(token);
	if (value < 0 || value > 65535)
	{
		DEBUG_CRASH(("Bad value INI::parseUnsignedShort"));
		throw ERROR_BUG;
	}
	*(UnsignedShort *)store = (UnsignedShort)value;
}

//-------------------------------------------------------------------------------------------------
/** Parse integer from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseInt( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	*(Int *)store = scanInt(token);

}

//-------------------------------------------------------------------------------------------------
/** Parse unsigned integer from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseUnsignedInt( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	*(UnsignedInt *)store = scanUnsignedInt(token);

}

//-------------------------------------------------------------------------------------------------
/** Parse real from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseReal( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	*(Real *)store = scanReal(token);

}

//-------------------------------------------------------------------------------------------------
/** Parse real from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parsePositiveNonZeroReal( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	*(Real *)store = scanReal(token);
	if (*(Real *)store <= 0.0f)
	{
		DEBUG_CRASH(("invalid Real value %f -- expected > 0",*(Real*)store));
		throw INI_INVALID_DATA;
	}

}

//-------------------------------------------------------------------------------------------------
/** Parse a degree value (0 to 360) and store the radian value of that degree
	* in a Real */
//-------------------------------------------------------------------------------------------------
void INI::parseAngleReal( INI *ini, void * /*instance*/,
																			void *store, const void *userData )
{
	const char *token = ini->getNextToken();

	const Real RADS_PER_DEGREE = PI / 180.0f;
	*(Real *)store = scanReal( token ) * RADS_PER_DEGREE;

}

//-------------------------------------------------------------------------------------------------
/** Parse an angular velocity in degrees-per-sec and store the rads-per-frame value of that degree
	* in a Real */
//-------------------------------------------------------------------------------------------------
void INI::parseAngularVelocityReal( INI *ini, void * /*instance*/,
																			void *store, const void *userData )
{
	const char *token = ini->getNextToken();

	// scan the int and convert to radian and store as a real
	*(Real *)store = ConvertAngularVelocityInDegreesPerSecToRadsPerFrame(scanReal( token ));

}

//-------------------------------------------------------------------------------------------------
/** Parse Bool from buffer and assign at location 'store'.  The buffer token must
	* be in the form of a string "Yes" or "No" (case is ignored) */
//-------------------------------------------------------------------------------------------------
void INI::parseBool( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	*(Bool*)store = INI::scanBool(ini->getNextToken());
}

//-------------------------------------------------------------------------------------------------
/** Parse Bool from buffer; if true, or in MASK, otherwise and out MASK. The buffer token must
	* be in the form of a string "Yes" or "No" (case is ignored) */
//-------------------------------------------------------------------------------------------------
void INI::parseBitInInt32( INI *ini, void *instance, void *store, const void* userData )
{
	UnsignedInt* s = (UnsignedInt*)store;
	UnsignedInt mask = (UnsignedInt)(uintptr_t)userData;

	if (INI::scanBool(ini->getNextToken()))
		*s |= mask;
	else
		*s &= ~mask;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
/*static*/ Bool INI::scanBool(const char* token)
{
	// translate string yes/no into TRUE/FALSE
	if( stricmp( token, "yes" ) == 0 )
		return TRUE;
	else if( stricmp( token, "no" ) == 0 )
		return FALSE;
	else
	{
		DEBUG_CRASH(("invalid boolean token %s -- expected Yes or No",token));
		throw INI_INVALID_DATA;
		return false;	// keep compiler happy
	}

}

//-------------------------------------------------------------------------------------------------
/** Parse an *ASCII* string from buffer and assign at location 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseAsciiString( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	AsciiString* asciiString = (AsciiString *)store;
	*asciiString = ini->getNextAsciiString();
}

//-------------------------------------------------------------------------------------------------
/** Parse an *ASCII* string from buffer and assign at location 'store'. Has better support for quoted strings.
We don't really need this function, but parseString() is broken and we want to leave it broken to
maintain existing code.
 */
//-------------------------------------------------------------------------------------------------
void INI::parseQuotedAsciiString( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	AsciiString* asciiString = (AsciiString *)store;
	*asciiString = ini->getNextQuotedAsciiString();
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::parseAsciiStringVector( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	std::vector<AsciiString>* asv = (std::vector<AsciiString>*)store;
	asv->clear();
	for (const char *token = ini->getNextTokenOrNull(); token; token = ini->getNextTokenOrNull())
	{
		asv->push_back(token);
	}
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::parseAsciiStringVectorAppend( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	std::vector<AsciiString>* asv = (std::vector<AsciiString>*)store;
	// nope, don't clear. duh.
	// asv->clear();
	for (const char *token = ini->getNextTokenOrNull(); token; token = ini->getNextTokenOrNull())
	{
		asv->push_back(token);
	}
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
/* static */void INI::parseScienceVector( INI *ini, void * /*instance*/, void *store, const void *userData )
{
	ScienceVec* asv = (ScienceVec*)store;
	asv->clear();
	for (const char *token = ini->getNextTokenOrNull(); token; token = ini->getNextTokenOrNull())
	{
		if (stricmp(token, "None") == 0)
		{
			asv->clear();
			return;
		}
		asv->push_back(INI::scanScience( token ));
	}
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
AsciiString INI::getNextQuotedAsciiString()
{
	AsciiString result;
	char buff[INI_MAX_CHARS_PER_LINE];
	buff[0] = '\0';

	const char *token = getNextTokenOrNull();	// if null, just leave an empty string
	if (token != nullptr)
	{
		if (token[0] != '\"')
		{
			// if token is simply "
			result.set( token );	// Start following the "
		}
		else
		{	int strLen=0;
			Bool done=FALSE;
			if ((strLen=strlen(token)) > 1)
			{
				strlcpy(buff, &token[1], ARRAY_SIZE(buff));	//skip the starting quote
				//Check for end of quoted string.  Checking here fixes cases where quoted string on same line with other data.
				if (buff[strLen-2]=='"')	//skip ending quote if present
				{	buff[strLen-2]='\0';
					done=TRUE;
				}
			}

			if (!done)
			{
				token = getNextToken(getSepsQuote());

				if (strlen(token) > 1 && token[1] != '\t')
				{
					strlcat(buff, " ", ARRAY_SIZE(buff));
					strlcat(buff, token, ARRAY_SIZE(buff));
				}
				else
				{	Int buflen=strlen(buff);
					if (buff[buflen-1]=='\"')
						buff[buflen-1]='\0';
				}
			}
			result.set(buff);
		}
	}
	return result;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
AsciiString INI::getNextAsciiString()
{
	AsciiString result;

	const char *token = getNextTokenOrNull();	// if null, just leave an empty string
	if (token != nullptr)
	{
		if (token[0] != '\"')
		{
			// if token is simply "
			result.set( token );	// Start following the "
		}
		else
		{
			static char buff[INI_MAX_CHARS_PER_LINE];
			buff[0] = 0;
			if (strlen(token) > 1)
			{
				strlcpy(buff, &token[1], ARRAY_SIZE(buff));
			}

			token = getNextTokenOrNull(getSepsQuote());
			if (token) {
				if (strlen(token) > 1 && token[1] != '\t')
				{
					strlcat(buff, " ", ARRAY_SIZE(buff));
				}
				strlcat(buff, token, ARRAY_SIZE(buff));
				result.set(buff);
			} else {
				Int len = strlen(buff);
				if (len && buff[len-1] == '"') {
					// strip off trailing quote jba. [2/12/2003]
					buff[len-1] = 0;
				}
				result.set(buff);
			}
		}
	}
	return result;
}

//-------------------------------------------------------------------------------------------------
/** Parse a string label, get the *translated* actual text from the label and store
	* into a *UNICODE* string. */
//-------------------------------------------------------------------------------------------------
void INI::parseAndTranslateLabel( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	// translate
	UnicodeString translated = TheGameText->fetch( token );
	if( translated.isEmpty() )
		throw INI_INVALID_DATA;

	// save the translated text
	UnicodeString *theString = (UnicodeString *)store;
	theString->set( translated.str() );

}

//-------------------------------------------------------------------------------------------------
/** Parse a string label assumed as an image as part of the image collection.  Translate
	* to an image pointer for storage */
//-------------------------------------------------------------------------------------------------
void INI::parseMappedImage( INI *ini, void * /*instance*/, void *store, const void *userData )
{
	const char *token = ini->getNextToken();

	if( TheMappedImageCollection )
	{
		typedef const Image* ConstImagePtr;
		*(ConstImagePtr*)store = TheMappedImageCollection->findImageByName( token );
	}

	//KM: If we are in the worldbuilder, we want to parse commandbuttons for informational purposes,
	//but we don't care about the images -- because we never access them. In RTS/GUIEdit, they always
	//exist -- and in those cases, it will never call this code anyways because it'll throw long before.
	//else
	//	throw INI_UNKNOWN_ERROR;

}

// ------------------------------------------------------------------------------------------------
/** Parse a string label assumed as a Anim2D template name.  Translate that name to an
	* actual template pointer for storage */
// ------------------------------------------------------------------------------------------------
/*static*/ void INI::parseAnim2DTemplate( INI *ini, void *instance, void *store, const void *userData )
{
	const char *token = ini->getNextToken();

	if( TheAnim2DCollection )
	{
		Anim2DTemplate **anim2DTemplate = (Anim2DTemplate **)store;
		*anim2DTemplate = TheAnim2DCollection->findTemplate( AsciiString( token ) );
	}
	else
	{

		DEBUG_CRASH(( "INI::parseAnim2DTemplate - TheAnim2DCollection is null" ));
		throw INI_UNKNOWN_ERROR;

	}

}

//-------------------------------------------------------------------------------------------------
/** Parse a percent in int or real form such as "23%" or "95.4%" and assign
	* to location 'store' as a number from 0.0 to 1.0 */
//-------------------------------------------------------------------------------------------------
void INI::parsePercentToReal( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken(ini->getSepsPercent());
	Real *theReal = (Real *)store;
	*theReal = scanPercentToReal(token);

}

//-------------------------------------------------------------------------------------------------
/** 'store' points to an 32 bit unsigned integer.  We will zero that integer, parse each token
	* in the buffer, if the token is in the userData table of strings, we will set the
	* according bit flag for it */
//-------------------------------------------------------------------------------------------------
void INI::parseBitString8( INI* ini, void * /*instance*/, void *store, const void* userData )
{
	UnsignedInt tmp = *(Byte*)store;
	INI::parseBitString32(ini, nullptr, &tmp, userData);
	if (tmp & 0xffffff00)
	{
		DEBUG_CRASH(("Bad bitstring list INI::parseBitString8"));
		throw ERROR_BUG;
	}
	*(Byte*)store = (Byte)tmp;
}

//-------------------------------------------------------------------------------------------------
/** 'store' points to an 32 bit unsigned integer.  We will zero that integer, parse each token
	* in the buffer, if the token is in the userData table of strings, we will set the
	* according bit flag for it */
//-------------------------------------------------------------------------------------------------
void INI::parseBitString32( INI* ini, void * /*instance*/, void *store, const void* userData )
{
	ConstCharPtrArray flagList = (ConstCharPtrArray)userData;
	UnsignedInt *bits = (UnsignedInt *)store;

	if( flagList == nullptr || flagList[ 0 ] == nullptr)
	{
		DEBUG_ASSERTCRASH( flagList, ("INTERNAL ERROR! parseBitString32: No flag list provided!") );
		throw INI_INVALID_NAME_LIST;
	}

	Bool foundNormal = false;
	Bool foundAddOrSub = false;

	// loop through all tokens
	for (const char *token = ini->getNextTokenOrNull(); token; token = ini->getNextTokenOrNull())
	{
		if (stricmp(token, "NONE") == 0)
		{
			if (foundNormal || foundAddOrSub)
			{
				DEBUG_CRASH(("you may not mix normal and +- ops in bitstring lists"));
				throw INI_INVALID_NAME_LIST;
			}
			*bits = 0;
			break;
		}

		if (token[0] == '+')
		{
			if (foundNormal)
			{
				DEBUG_CRASH(("you may not mix normal and +- ops in bitstring lists"));
				throw INI_INVALID_NAME_LIST;
			}
			Int bitIndex = INI::scanIndexList(token+1, flagList);	// this throws if the token is not found
			*bits |= (1 << bitIndex);
			foundAddOrSub = true;
		}
		else if (token[0] == '-')
		{
			if (foundNormal)
			{
				DEBUG_CRASH(("you may not mix normal and +- ops in bitstring lists"));
				throw INI_INVALID_NAME_LIST;
			}
			Int bitIndex = INI::scanIndexList(token+1, flagList);	// this throws if the token is not found
			*bits &= ~(1 << bitIndex);
			foundAddOrSub = true;
		}
		else
		{
			if (foundAddOrSub)
			{
				DEBUG_CRASH(("you may not mix normal and +- ops in bitstring lists"));
				throw INI_INVALID_NAME_LIST;
			}

			if (!foundNormal)
				*bits = 0;

			Int bitIndex = INI::scanIndexList(token, flagList);	// this throws if the token is not found
			*bits |= (1 << bitIndex);
			foundNormal = true;
		}
	}
}

//-------------------------------------------------------------------------------------------------
/** Parse a color in the form of
	*
	* RGB_COLOR = R:100 G:114 B:245
	* and store in "RGBColor" structure pointed to by 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseRGBColor( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char* names[3] = { "R", "G", "B" };
	Int colors[3];
	for( Int i = 0; i < 3; i++ )
	{
		colors[i] = scanInt(ini->getNextSubToken(names[i]));
		if( colors[ i ] < 0 )
			throw INI_INVALID_DATA;
		if( colors[ i ] > 255 )
			throw INI_INVALID_DATA;
	}

	// assign the color components to the "RGBColor" pointer at 'store'
	RGBColor *theColor = (RGBColor *)store;
	theColor->red		= (Real)colors[ 0 ] / 255.0f;
	theColor->green = (Real)colors[ 1 ] / 255.0f;
	theColor->blue	= (Real)colors[ 2 ] / 255.0f;

}

//-------------------------------------------------------------------------------------------------
/** Parse a color in the form of
	*
	* RGB_COLOR = R:100 G:114 B:245 [A:233]
	* and store in "RGBAColorInt" structure pointed to by 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseRGBAColorInt( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char* names[4] = { "R", "G", "B", "A" };
	Int colors[4];
	for( Int i = 0; i < 4; i++ )
	{
		const char* token = ini->getNextTokenOrNull(ini->getSepsColon());
		if (token == nullptr)
		{
			if (i < 3)
			{
				throw INI_INVALID_DATA;
			}
			else
			{
				// it's ok for A to be omitted.
				colors[i] = 255;
			}
		}
		else
		{
			// if present, the token must match.
			if (stricmp(token, names[i]) != 0)
			{
				throw INI_INVALID_DATA;
			}
			colors[i] = scanInt(ini->getNextToken(ini->getSepsColon()));
		}
		if( colors[ i ] < 0 )
			throw INI_INVALID_DATA;
		if( colors[ i ] > 255 )
			throw INI_INVALID_DATA;
	}

	//
	// assign the color components to the "RGBColorInt" pointer at 'store', keep
	// the numbers as between 0 and 255
	//
	RGBAColorInt *theColor = (RGBAColorInt *)store;
	theColor->red		= colors[ 0 ];
	theColor->green = colors[ 1 ];
	theColor->blue	= colors[ 2 ];
	theColor->alpha = colors[ 3 ];

}

//-------------------------------------------------------------------------------------------------
/** Parse a color in the form of
	*
	* RGB_COLOR = R:100 G:114 B:245 [A:233]
	* and store in "Color" structure pointed to by 'store' */
//-------------------------------------------------------------------------------------------------
void INI::parseColorInt( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char* names[4] = { "R", "G", "B", "A" };
	Int colors[4];
	for( Int i = 0; i < 4; i++ )
	{
		const char* token = ini->getNextTokenOrNull(ini->getSepsColon());
		if (token == nullptr)
		{
			if (i < 3)
			{
				throw INI_INVALID_DATA;
			}
			else
			{
				// it's ok for A to be omitted.
				colors[i] = 255;
			}
		}
		else
		{
			// if present, the token must match.
			if (stricmp(token, names[i]) != 0)
			{
				throw INI_INVALID_DATA;
			}
			colors[i] = scanInt(ini->getNextToken(ini->getSepsColon()));
		}
		if( colors[ i ] < 0 )
			throw INI_INVALID_DATA;
		if( colors[ i ] > 255 )
			throw INI_INVALID_DATA;
	}

	//
	// assign the color components to the "Color" pointer at 'store', keep
	// the numbers as between 0 and 255
	//
	Color *theColor = (Color *)store;
	*theColor = GameMakeColor(colors[0], colors[1], colors[2], colors[3]);

}

//-------------------------------------------------------------------------------------------------
/** Parse a 3D coordinate of reals in the form of:
	* FIELD_NAME = X:400 Y:-214.3 Z:8.6 */
//-------------------------------------------------------------------------------------------------
void INI::parseCoord3D( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	Coord3D *theCoord = (Coord3D *)store;

	theCoord->x = scanReal(ini->getNextSubToken("X"));
	theCoord->y = scanReal(ini->getNextSubToken("Y"));
	theCoord->z = scanReal(ini->getNextSubToken("Z"));

}

//-------------------------------------------------------------------------------------------------
/** Parse a 2D coordinate of reals in the form of:
	* FIELD_NAME = X:400 Y:-214.3 */
//-------------------------------------------------------------------------------------------------
void INI::parseCoord2D( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	Coord2D *theCoord = (Coord2D *)store;

	theCoord->x = scanReal(ini->getNextSubToken("X"));
	theCoord->y = scanReal(ini->getNextSubToken("Y"));

}

//-------------------------------------------------------------------------------------------------
/** Parse a 2D coordinate of Ints in the form of:
	* FIELD_NAME = X:400 Y:-214 */
//-------------------------------------------------------------------------------------------------
void INI::parseICoord2D( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	ICoord2D *theCoord = (ICoord2D *)store;

	theCoord->x = scanInt(ini->getNextSubToken("X"));
	theCoord->y = scanInt(ini->getNextSubToken("Y"));

}

//-------------------------------------------------------------------------------------------------
/** Parse an audio event and assign to the 'AudioEventRTS*' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseDynamicAudioEventRTS( INI *ini, void * /*instance*/, void *store, const void* userData )
{
	const char *token = ini->getNextToken();
	RefCountPtr<DynamicAudioEventRTS>* theSound = (RefCountPtr<DynamicAudioEventRTS>*)store;

	// translate the string into a sound
	if (stricmp(token, "NoSound") == 0)
	{
		theSound->Clear();
	}
	else
	{
		if (*theSound == nullptr)
			*theSound = Create_No_Add_Ref(newInstance(DynamicAudioEventRTS));
		(*theSound)->setEventName(AsciiString(token));
	}

	if (*theSound)
		TheAudio->getInfoForAudioEvent(theSound->Peek());
}

//-------------------------------------------------------------------------------------------------
/** Parse an audio event and assign to the 'AudioEventRTS*' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseAudioEventRTS( INI *ini, void * /*instance*/, void *store, const void* userData )
{
	const char *token = ini->getNextToken();

	AudioEventRTS *theSound = (AudioEventRTS*)store;

	// translate the string into a sound
	if (stricmp(token, "NoSound") != 0) {
		theSound->setEventName(AsciiString(token));
	}

	TheAudio->getInfoForAudioEvent(theSound);
}

//-------------------------------------------------------------------------------------------------
/** Parse an ThingTemplate and assign to the 'ThingTemplate *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseThingTemplate( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	if (!TheThingFactory)
	{
		DEBUG_CRASH(("TheThingFactory not inited yet"));
		throw ERROR_BUG;
	}

	typedef const ThingTemplate *ConstThingTemplatePtr;
	ConstThingTemplatePtr* theThingTemplate = (ConstThingTemplatePtr*)store;

	if (stricmp(token, "None") == 0)
	{
		*theThingTemplate = nullptr;
	}
	else
	{
		const ThingTemplate *tt = TheThingFactory->findTemplate(token);	// could be null!
		DEBUG_ASSERTCRASH(tt, ("ThingTemplate %s not found!",token));
		if (tt == nullptr)
			ini->reportMissingReference("Object", token);
		// assign it, even if null!
		*theThingTemplate = tt;
	}

}

//-------------------------------------------------------------------------------------------------
/** Parse an ArmorTemplate and assign to the 'ArmorTemplate *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseArmorTemplate( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	typedef const ArmorTemplate *ConstArmorTemplatePtr;
	ConstArmorTemplatePtr* theArmorTemplate = (ConstArmorTemplatePtr*)store;

	if (stricmp(token, "None") == 0)
	{
		*theArmorTemplate = nullptr;
	}
	else
	{
		const ArmorTemplate *tt = TheArmorStore->findArmorTemplate(token);	// could be null!
		DEBUG_ASSERTCRASH(tt, ("ArmorTemplate %s not found!",token));
		if (tt == nullptr)
			ini->reportMissingReference("Armor", token);
		// assign it, even if null!
		*theArmorTemplate = tt;
	}

}

//-------------------------------------------------------------------------------------------------
/** Parse an WeaponTemplate and assign to the 'WeaponTemplate *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseWeaponTemplate( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	typedef const WeaponTemplate *ConstWeaponTemplatePtr;
	ConstWeaponTemplatePtr* theWeaponTemplate = (ConstWeaponTemplatePtr*)store;

	const WeaponTemplate *tt = TheWeaponStore->findWeaponTemplate(token);	// could be null!
	DEBUG_ASSERTCRASH(tt || stricmp(token, "None") == 0, ("WeaponTemplate %s not found!",token));
	if (tt == nullptr)
		ini->reportMissingReference("Weapon", token);
	// assign it, even if null!
	*theWeaponTemplate = tt;

}

//-------------------------------------------------------------------------------------------------
/** Parse an FXList and assign to the 'FXList *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseFXList( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	typedef const FXList *ConstFXListPtr;
	ConstFXListPtr* theFXList = (ConstFXListPtr*)store;

	const FXList *fxl = TheFXListStore->findFXList(token);	// could be null!
	DEBUG_ASSERTCRASH(fxl != nullptr || stricmp(token, "None") == 0, ("FXList %s not found!",token));
	if (fxl == nullptr)
		ini->reportMissingReference("FXList", token);
	// assign it, even if null!
	*theFXList = fxl;

}

//-------------------------------------------------------------------------------------------------
/** Parse a particle system and assign to 'ParticleSystemTemplate *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseParticleSystemTemplate( INI *ini, void * /*instance*/, void *store, const void *userData )
{
	const char *token = ini->getNextToken();

	const ParticleSystemTemplate *pSystemT = TheParticleSystemManager->findTemplate( AsciiString( token ) );
	DEBUG_ASSERTCRASH( pSystemT || stricmp( token, "None" ) == 0, ("ParticleSystem %s not found!",token) );
	if (pSystemT == nullptr)
		ini->reportMissingReference("ParticleSystem", token);

	typedef const ParticleSystemTemplate* ConstParticleSystemTemplatePtr;
	ConstParticleSystemTemplatePtr* theParticleSystemTemplate = (ConstParticleSystemTemplatePtr*)store;

	*theParticleSystemTemplate = pSystemT;

}

//-------------------------------------------------------------------------------------------------
/** Parse an DamageFX and assign to the 'DamageFX *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseDamageFX( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	typedef const DamageFX *ConstDamageFXPtr;
	ConstDamageFXPtr* theDamageFX = (ConstDamageFXPtr*)store;

	if (stricmp(token, "None") == 0)
	{
		*theDamageFX = nullptr;
	}
	else
	{
		const DamageFX *fxl = TheDamageFXStore->findDamageFX(token);	// could be null!
		DEBUG_ASSERTCRASH(fxl, ("DamageFX %s not found!",token));
		if (fxl == nullptr)
			ini->reportMissingReference("DamageFX", token);
		// assign it, even if null!
		*theDamageFX = fxl;
	}

}

//-------------------------------------------------------------------------------------------------
/** Parse an ObjectCreationList and assign to the 'ObjectCreationList *' at store */
//-------------------------------------------------------------------------------------------------
void INI::parseObjectCreationList( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	typedef const ObjectCreationList *ConstObjectCreationListPtr;
	ConstObjectCreationListPtr* theObjectCreationList = (ConstObjectCreationListPtr*)store;

	const ObjectCreationList *ocl = TheObjectCreationListStore->findObjectCreationList(token);	// could be null!
	DEBUG_ASSERTCRASH(ocl || stricmp(token, "None") == 0, ("ObjectCreationList %s not found!",token));
	if (ocl == nullptr)
		ini->reportMissingReference("ObjectCreationList", token);
	// assign it, even if null!
	*theObjectCreationList = ocl;

}

//-------------------------------------------------------------------------------------------------
/** Parse a upgrade template string and store as template pointer */
//-------------------------------------------------------------------------------------------------
void INI::parseUpgradeTemplate( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	if (!TheUpgradeCenter)
	{
		DEBUG_CRASH(("TheUpgradeCenter not inited yet"));
		throw ERROR_BUG;
	}

	const UpgradeTemplate *uu = TheUpgradeCenter->findUpgrade( token );
	DEBUG_ASSERTCRASH( uu || stricmp( token, "None" ) == 0, ("Upgrade %s not found!",token) );
	if (uu == nullptr)
		ini->reportMissingReference("Upgrade", token);

	typedef const UpgradeTemplate* ConstUpgradeTemplatePtr;
	ConstUpgradeTemplatePtr* theUpgradeTemplate = (ConstUpgradeTemplatePtr *)store;
	*theUpgradeTemplate = uu;
}

//-------------------------------------------------------------------------------------------------
/** Parse a special power template string and store as template pointer */
//-------------------------------------------------------------------------------------------------
void INI::parseSpecialPowerTemplate( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();

	if (!TheSpecialPowerStore)
	{
		DEBUG_CRASH(("TheSpecialPowerStore not inited yet"));
		throw ERROR_BUG;
	}

	const SpecialPowerTemplate *sPowerT = TheSpecialPowerStore->findSpecialPowerTemplate( AsciiString( token ) );
	if( !sPowerT && stricmp( token, "None" ) != 0 )
	{
		DEBUG_CRASH( ("[LINE: %d in '%s'] Specialpower %s not found!", ini->getLineNum(), ini->getFilename().str(), token) );
		ini->reportMissingReference("SpecialPower", token);
	}

	typedef const SpecialPowerTemplate* ConstSpecialPowerTemplatePtr;
	ConstSpecialPowerTemplatePtr* theSpecialPowerTemplate = (ConstSpecialPowerTemplatePtr *)store;
	*theSpecialPowerTemplate = sPowerT;
}

//-------------------------------------------------------------------------------------------------
/** Parse a science string and store as science type */
//-------------------------------------------------------------------------------------------------
/* static */void INI::parseScience( INI *ini, void * /*instance*/, void *store, const void *userData )
{
	const char *token = ini->getNextToken();

	if (!TheScienceStore)
	{
		DEBUG_CRASH(("TheScienceStore not inited yet"));
		throw ERROR_BUG;
	}

	*((ScienceType *)store) = INI::scanScience(token);

}

//-------------------------------------------------------------------------------------------------
/** Parse a single string token, check for that token in the index list
	* of names provided and store the index into that list.
	*
	* NOTE: Is is assumed that we are going to store the index into
	*				a 4 byte integer.  This works well for INT and ENUM definitions */
//-------------------------------------------------------------------------------------------------
void INI::parseIndexList( INI* ini, void * /*instance*/, void *store, const void* userData )
{
	ConstCharPtrArray nameList = (ConstCharPtrArray)userData;
	*(Int *)store = scanIndexList(ini->getNextToken(), nameList);
}

//-------------------------------------------------------------------------------------------------
/** Parse a single string token, check for that token in the index list
	* of names provided and store the index into that list.
	*
	* NOTE: Is is assumed that we are going to store the index into
	*				a 4 byte integer.  This works well for INT and ENUM definitions */
//-------------------------------------------------------------------------------------------------
void INI::parseByteSizedIndexList( INI* ini, void * /*instance*/, void *store, const void* userData )
{
	ConstCharPtrArray nameList = (ConstCharPtrArray)userData;
	Int value = scanIndexList(ini->getNextToken(), nameList);
	if (value < 0 || value > 255)
	{
		DEBUG_CRASH(("Bad index list INI::parseByteSizedIndexList"));
		throw ERROR_BUG;
	}
	*(Byte *)store = (Byte)value;
}

//-------------------------------------------------------------------------------------------------
/** Parse a single string token, check for that token in the index list
	* of names provided and store the associated value into that list.
	*
	* NOTE: Is is assumed that we are going to store the index into
	*				a 4 byte integer.  This works well for INT and ENUM definitions */
//-------------------------------------------------------------------------------------------------
void INI::parseLookupList( INI* ini, void * /*instance*/, void *store, const void* userData )
{
	ConstLookupListRecArray lookupList = (ConstLookupListRecArray)userData;
	*(Int *)store = scanLookupList(ini->getNextToken(), lookupList);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE FUNCTIONS //////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////


//-------------------------------------------------------------------------------------------------
void MultiIniFieldParse::add(const FieldParse* f, UnsignedInt e)
{
	if (m_count < MAX_MULTI_FIELDS)
	{
		m_fieldParse[m_count] = f;
		m_extraOffset[m_count] = e;
		++m_count;
	}
	else
	{
		DEBUG_CRASH(("too many multi-fields in INI::initFromINIMultiProc"));
		throw ERROR_BUG;
	}
}

//-------------------------------------------------------------------------------------------------
void INI::initFromINI( void *what, const FieldParse* parseTable )
{
	MultiIniFieldParse p;
	p.add(parseTable);
	initFromINIMulti(what, p);
}

//-------------------------------------------------------------------------------------------------
void INI::initFromINIMultiProc( void *what, BuildMultiIniFieldProc proc )
{
	MultiIniFieldParse p;
	(*proc)(p);
	initFromINIMulti(what, p);
}

//-------------------------------------------------------------------------------------------------
void INI::initFromINIMulti( void *what, const MultiIniFieldParse& parseTableList )
{
	Bool done = FALSE;

	if( what == nullptr )
	{
		DEBUG_CRASH( ("INI::initFromINI - Invalid parameters supplied!") );
		throw INI_INVALID_PARAMS;
	}

	// read each of the data fields
	while( !done )
	{

		// read next line
		readLine();
		const UnsignedInt fieldLineNum = m_lineNum;
		const UnsignedInt fieldIndent = m_checkIndent;
		const AsciiString fieldLine = s_checking ? checkTrimmed(m_checkLine) : AsciiString::TheEmptyString;

		// check for end token
		const char* field = strtok( m_buffer, INI::getSeps() );
		if( field )
		{

			if( stricmp( field, getEndToken() ) == 0 )
			{
				done = TRUE;
			}
			else
			{
				Bool found = false;
				for (int ptIdx = 0; ptIdx < parseTableList.getCount(); ++ptIdx)
				{
					int offset = 0;
					const void* userData = nullptr;
					INIFieldParseProc parse = findFieldParse(parseTableList.getNthFieldParse(ptIdx), field, offset, userData);
					if (parse)
					{
						// parse this block and check for parse errors
						if (s_checking)
							s_checkReason[0] = '\0';
						try {

						(*parse)( this, what, (char *)what + offset + parseTableList.getNthExtraOffset(ptIdx), userData );

						} catch (...) {
							DEBUG_CRASH( ("[LINE: %d - FILE: '%s'] Error reading field '%s' of block '%s'",
																 INI::getLineNum(), INI::getFilename().str(), field, m_curBlockStart) );

							if (s_checking)
							{
								const AsciiString what = describeCurrentException();
								reportCheck(fieldLineNum, "ERROR", "'%s' does not read: %s", fieldLine.str(), what.str());
								checkRecover(fieldLineNum, fieldIndent);
								found = true;
								break;
							}


							char buff[1024];
							snprintf(buff, ARRAY_SIZE(buff), "[LINE: %d - FILE: '%s'] Error reading field '%s'\n",
								INI::getLineNum(), INI::getFilename().str(), field);
							throw INIException(buff);
						}

						found = true;
						break;

					}
				}

				if (!found)
				{
					DEBUG_CRASH( ("[LINE: %d - FILE: '%s'] Unknown field '%s' in block '%s'",
														 INI::getLineNum(), INI::getFilename().str(), field, m_curBlockStart) );
					if (s_checking)
					{
						if (checkNextLineIsDeeper(fieldIndent))
						{
							// Its lines would be unknown fields too, and its End would end the block above.
							reportCheck(fieldLineNum, "ERROR", "unknown field '%s' opens a block, which ends the block above early: '%s'",
								field, fieldLine.str());
							checkSkipBlock(fieldIndent);
						}
						else
							reportCheck(fieldLineNum, "UNKNOWN-FIELD", "'%s' is no field here, the game skips it: '%s'", field, fieldLine.str());
					}
				}

			}

		}

		// sanity check for reaching end of file with no closing end token
		if( done == FALSE && INI::isEOF() == TRUE )
		{

			done = TRUE;
			DEBUG_CRASH( ("Error parsing block '%s', in INI file '%s'.  Missing '%s' token",
												 m_curBlockStart, getFilename().str(), getEndToken()) );
			if (s_checking)
			{
				reportCheck(m_lineNum, "ERROR", "the file ends before the End of the block");
				break;
			}
			throw INI_MISSING_END_TOKEN;

		}

	}

}

//-------------------------------------------------------------------------------------------------
/*static*/ const char* INI::getNextToken(const char* seps)
{
	const char *token = ::strtok(nullptr, seps);
	if (!token)
	{
		noteCheckReason("a value is missing");
		throw INI_INVALID_DATA;
	}
	return token;
}

//-------------------------------------------------------------------------------------------------
/*static*/ const char* INI::getNextTokenOrNull(const char* seps)
{
	const char *token = ::strtok(nullptr, seps);
	return token;
}

//-------------------------------------------------------------------------------------------------
/*static*/ ScienceType INI::scanScience(const char* token)
{
	try
	{
		return TheScienceStore->friend_lookupScience( token );
	}
	catch (...)
	{
		noteCheckReason("no INI defines the science '%s'", token);
		throw;
	}
}

#if USE_STD_FROM_CHARS_PARSING

template <typename Type>
Type scanType(const char* tokenString)
{
	std::string_view token(tokenString);
	DEBUG_ASSERTCRASH(!token.empty(), ("token is not expected to be empty"));

	// Unlike sscanf, std::from_chars cannot parse "+".
	// Skip it for from_chars while preserving the original token for the fallback.
	const size_t tokenOffset = (token[0] == '+');
	if (tokenOffset && token.size() > 1 && token[1] == '-')
		throw INI_INVALID_DATA;

	// Unlike sscanf, std::from_chars cannot parse "-" as unsigned integer.
	std::conditional_t<std::is_integral_v<Type>, Int64, Type> result{};
	const auto [ptr, ec] = std::from_chars(token.data() + tokenOffset, token.data() + token.size(), result);

	// Preserve legacy range handling with defined strto* conversions.
	if (ec == std::errc::result_out_of_range)
	{
		char* end;
		Type value;
		if constexpr (std::is_floating_point_v<Type>)
			value = std::strtof(tokenString, &end);
		else if constexpr (std::is_signed_v<Type>)
			value = static_cast<Type>(std::strtoll(tokenString, &end, 10));
		else
			value = static_cast<Type>(std::strtoull(tokenString, &end, 10));

		if (end == tokenString)
			throw INI_INVALID_DATA;

		return value;
	}

	if (ec != std::errc{})
	{
		throw INI_INVALID_DATA;
	}

	return static_cast<Type>(result);
}

#endif

//-------------------------------------------------------------------------------------------------
/*static*/ Int INI::scanInt(const char* token)
{
#if USE_STD_FROM_CHARS_PARSING == 1
	return scanType<Int>(token);
#else
	Int value;
	if (sscanf( token, "%d", &value ) != 1)
		throw INI_INVALID_DATA;

#if USE_STD_FROM_CHARS_PARSING == -1
	if (value != scanType<Int>(token))
		throw INI_INVALID_DATA;
#endif

	return value;
#endif
}

//-------------------------------------------------------------------------------------------------
/*static*/ UnsignedInt INI::scanUnsignedInt(const char* token)
{
#if USE_STD_FROM_CHARS_PARSING == 1
	return scanType<UnsignedInt>(token);
#else
	UnsignedInt value;
	if (sscanf( token, "%u", &value ) != 1)	// unsigned int is %u, not %d
		throw INI_INVALID_DATA;

#if USE_STD_FROM_CHARS_PARSING == -1
	if (value != scanType<UnsignedInt>(token))
		throw INI_INVALID_DATA;
#endif

	return value;
#endif
}

//-------------------------------------------------------------------------------------------------
/*static*/ Real INI::scanReal(const char* token)
{
#if USE_STD_FROM_CHARS_PARSING == 1
	return scanType<Real>(token);
#else
	Real value;
	if (sscanf( token, "%f", &value ) != 1)
		throw INI_INVALID_DATA;

#if USE_STD_FROM_CHARS_PARSING == -1
	if (value != scanType<Real>(token))
		throw INI_INVALID_DATA;
#endif

	return value;
#endif
}

//-------------------------------------------------------------------------------------------------
/*static*/ Real INI::scanPercentToReal(const char* token)
{
	return scanReal(token) / 100.0f;
}

//-------------------------------------------------------------------------------------------------
/*static*/ Int INI::scanDamageTypeOrSkip(const char* token, const char* filename)
{
	const Int index = iniFindName(DamageTypeFlags::getBitNames(), token);
	if (index < 0)
		printf("INI file '%s': '%s' is no damage type, its entry is skipped\n", filename != nullptr ? filename : "", token != nullptr ? token : "");
	return index;
}

//-------------------------------------------------------------------------------------------------
/*static*/ Int INI::scanIndexList(const char* token, ConstCharPtrArray nameList)
{
	if( nameList == nullptr || nameList[ 0 ] == nullptr )
	{

		DEBUG_CRASH( ("INTERNAL ERROR! scanIndexList, invalid name list") );
		throw INI_INVALID_NAME_LIST;

	}

	// search for matching name
	Int count = 0;
	for(ConstCharPtrArray name = nameList; *name; name++, count++ )
	{
		if( stricmp( *name, token ) == 0 )
		{
			return count;
		}
	}

	DEBUG_CRASH(("token %s is not a valid member of the index list",token));
	noteCheckReason("'%s' is no name of this list", token);
	throw INI_INVALID_DATA;
	return 0;	// never executed, but keeps compiler happy

}
//-------------------------------------------------------------------------------------------------
/*static*/ Int INI::scanLookupList(const char* token, ConstLookupListRecArray lookupList)
{
	if( lookupList == nullptr || lookupList[ 0 ].name == nullptr )
	{
		DEBUG_CRASH( ("INTERNAL ERROR! scanLookupList, invalid name list") );
		throw INI_INVALID_NAME_LIST;
	}

	// search for matching name
	for( const LookupListRec* lookup = &lookupList[0]; lookup->name; lookup++ )
	{
		if( stricmp( lookup->name, token ) == 0 )
		{
			return lookup->value;
		}
	}

	DEBUG_CRASH(("token %s is not a valid member of the lookup list",token));
	noteCheckReason("'%s' is no name of this list", token);
	throw INI_INVALID_DATA;
	return 0;	// never executed, but keeps compiler happy

}

//-------------------------------------------------------------------------------------------------
const char* INI::getNextSubToken(const char* expected)
{
	const char* token = getNextToken(getSepsColon());
	if (stricmp(token, expected) != 0)
		throw INI_INVALID_DATA;
	return getNextToken(getSepsColon());
}

//-------------------------------------------------------------------------------------------------
/**
 * Parse a "random variable".
 * The format is "FIELD = low high [distribution]".
 */
void INI::parseGameClientRandomVariable( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	GameClientRandomVariable *var = static_cast<GameClientRandomVariable *>(store);

	const char* token;

	token = ini->getNextToken();
	Real low = INI::scanReal(token);

	token = ini->getNextToken();
	Real high = INI::scanReal(token);

	// if omitted, assume uniform
	GameClientRandomVariable::DistributionType type = GameClientRandomVariable::UNIFORM;
	token = ini->getNextTokenOrNull();
	if (token)
		type = (GameClientRandomVariable::DistributionType)INI::scanIndexList(token, GameClientRandomVariable::DistributionTypeNames);

	// set the range of the random variable
	var->setRange( low, high, type );
}

//-------------------------------------------------------------------------------------------------
// parse a duration in msec and convert to duration in frames
void INI::parseDurationReal( INI *ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	Real val = scanReal(ini->getNextToken());
	*(Real *)store = ConvertDurationFromMsecsToFrames(val);
}

//-------------------------------------------------------------------------------------------------
// parse a duration in msec and convert to duration in integral number of frames, (unsignedint) rounding UP
void INI::parseDurationUnsignedInt( INI *ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	UnsignedInt val = scanUnsignedInt(ini->getNextToken());
	*(UnsignedInt *)store = (UnsignedInt)WWMath::Ceilf(ConvertDurationFromMsecsToFrames((Real)val));
}

// ------------------------------------------------------------------------------------------------
// parse a duration in msec and convert to duration in integral number of frames, (unsignedshort) rounding UP
void INI::parseDurationUnsignedShort( INI *ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	UnsignedInt val = scanUnsignedInt(ini->getNextToken());
	*(UnsignedShort *)store = (UnsignedShort)WWMath::Ceilf(ConvertDurationFromMsecsToFrames((Real)val));
}

//-------------------------------------------------------------------------------------------------
// parse acceleration in (dist/sec) and convert to (dist/frame)
void INI::parseVelocityReal( INI *ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	Real val = scanReal(token);
	*(Real *)store = ConvertVelocityInSecsToFrames(val);
}

//-------------------------------------------------------------------------------------------------
// parse acceleration in (dist/sec^2) and convert to (dist/frame^2)
void INI::parseAccelerationReal( INI *ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	const char *token = ini->getNextToken();
	Real val = scanReal(token);
	*(Real *)store = ConvertAccelerationInSecsToFrames(val);
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::parseVeterancyLevelFlags(INI* ini, void* /*instance*/, void* store, const void* /*userData*/)
{
	VeterancyLevelFlags flags = VETERANCY_LEVEL_FLAGS_ALL;
	for (const char* token = ini->getNextToken(); token; token = ini->getNextTokenOrNull())
	{
		if (stricmp(token, "ALL") == 0)
		{
			flags = VETERANCY_LEVEL_FLAGS_ALL;
			continue;
		}
		else if (stricmp(token, "NONE") == 0)
		{
			flags = VETERANCY_LEVEL_FLAGS_NONE;
			continue;
		}
		else if (token[0] == '+')
		{
			VeterancyLevel dt = (VeterancyLevel)INI::scanIndexList(token+1, TheVeterancyNames);
			flags = setVeterancyLevelFlag(flags, dt);
			continue;
		}
		else if (token[0] == '-')
		{
			VeterancyLevel dt = (VeterancyLevel)INI::scanIndexList(token+1, TheVeterancyNames);
			flags = clearVeterancyLevelFlag(flags, dt);
			continue;
		}
		else
		{
			throw INI_UNKNOWN_TOKEN;
		}
	}
	*(VeterancyLevelFlags*)store = flags;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::parseSoundsList( INI* ini, void *instance, void *store, const void* /*userData*/ )
{
	std::vector<AsciiString> *vec = (std::vector<AsciiString>*) store;
	vec->clear();

	constexpr const char* Seps = " \t,=";
	for (const char* token = ini->getNextTokenOrNull(Seps); token; token = ini->getNextTokenOrNull(Seps))
	{
		vec->push_back(token);
	}
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::parseDamageTypeFlags(INI* ini, void* /*instance*/, void* store, const void* /*userData*/)
{
	DamageTypeFlags flags = DAMAGE_TYPE_FLAGS_ALL;

	for (const char* token = ini->getNextToken(); token; token = ini->getNextTokenOrNull())
	{
		if (stricmp(token, "ALL") == 0)
		{
			flags = DAMAGE_TYPE_FLAGS_ALL;
			continue;
		}
		if (stricmp(token, "NONE") == 0)
		{
			flags = DAMAGE_TYPE_FLAGS_NONE;
			continue;
		}
		if (token[0] == '+')
		{
			const Int dt = scanDamageTypeOrSkip(token+1, ini->getFilename().str());
			if (dt >= 0)
				flags = setDamageTypeFlag(flags, (DamageType)dt);
			continue;
		}
		if (token[0] == '-')
		{
			const Int dt = scanDamageTypeOrSkip(token+1, ini->getFilename().str());
			if (dt >= 0)
				flags = clearDamageTypeFlag(flags, (DamageType)dt);
			continue;
		}
		throw INI_UNKNOWN_TOKEN;
	}
	*(DamageTypeFlags*)store = flags;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
void INI::parseDeathTypeFlags(INI* ini, void* /*instance*/, void* store, const void* /*userData*/)
{
	DeathTypeFlags flags = DEATH_TYPE_FLAGS_ALL;
	for (const char* token = ini->getNextToken(); token; token = ini->getNextTokenOrNull())
	{
		if (stricmp(token, "ALL") == 0)
		{
			flags = DEATH_TYPE_FLAGS_ALL;
			continue;
		}
		if (stricmp(token, "NONE") == 0)
		{
			flags = DEATH_TYPE_FLAGS_NONE;
			continue;
		}
		if (token[0] == '+')
		{
			DeathType dt = (DeathType)INI::scanIndexList(token+1, TheDeathNames);
			flags = setDeathTypeFlag(flags, dt);
			continue;
		}
		if (token[0] == '-')
		{
			DeathType dt = (DeathType)INI::scanIndexList(token+1, TheDeathNames);
			flags = clearDeathTypeFlag(flags, dt);
			continue;
		}
		throw INI_UNKNOWN_TOKEN;
	}
	*(DeathTypeFlags*)store = flags;
}

//-------------------------------------------------------------------------------------------------
// parse the line and return whether the given line is a Block declaration of the form
// [whitespace] blockType [whitespace] blockName [EOL]
// both blockType and blockName are case insensitive
Bool INI::isDeclarationOfType( AsciiString blockType, AsciiString blockName, char *bufferToCheck )
{
	if (!bufferToCheck || blockType.isEmpty() || blockName.isEmpty())
		return false;

	const char* tempBuff = bufferToCheck;

	while (isspace(*tempBuff))
		++tempBuff;

	const int blockTypeLength = blockType.getLength();
	if (strnicmp(tempBuff, blockType.str(), blockTypeLength) != 0)
		return false;

	tempBuff += blockTypeLength;

	if (!isspace(*tempBuff++))
		return false;

	while (isspace(*tempBuff))
		++tempBuff;

	const int blockNameLength = blockName.getLength();
	if (strnicmp(tempBuff, blockName.str(), blockNameLength) != 0)
		return false;

	tempBuff += blockNameLength;

	while (isspace(*tempBuff))
		++tempBuff;

	if (*tempBuff != '\0')
		return false;

	return true;
}

//-------------------------------------------------------------------------------------------------
// parse the line and return whether the given line is a Block declaration of the form
// [whitespace] end [EOL]
Bool INI::isEndOfBlock( char *bufferToCheck )
{
	Bool retVal = true;
	if (!bufferToCheck) {
		return false;
	}

	// DO NOT RETURN EARLY FROM THIS FUNCTION (beyond this point)
	// we have to restore the bufferToCheck to its previous state before returning, so
	// it is important to get through all the checks.

	static const char* endString = "End";
	int endStringLength = strlen(endString);
	char restoreChar;
	char *tempBuff = bufferToCheck;


	while (isspace(*tempBuff)) {
		++tempBuff;
	}

	if (strlen(tempBuff) > endStringLength) {
		restoreChar = tempBuff[endStringLength];
		tempBuff[endStringLength] = 0;

		if (stricmp(endString, tempBuff) != 0) {
			retVal = false;
		}

		tempBuff[endStringLength] = restoreChar;
		tempBuff = tempBuff + endStringLength;
	} else {
		retVal = false;
	}

	while (*tempBuff && retVal) {
		retVal = isspace(*tempBuff);
		++tempBuff;
	}

	return retVal;
}
