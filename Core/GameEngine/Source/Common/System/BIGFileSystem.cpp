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

//////// BIGFileSystem.cpp ///////////////////////////
// Bryan Cleveland, August 2002
/////////////////////////////////////////////////////////////

#include "PreRTS.h"

#include "Common/BIGFileSystem.h"
#include "Common/CommandLine.h"

#include "Common/AudioAffect.h"
#include "Common/ArchiveFile.h"
#include "Common/file.h"
#include "Common/GameAudio.h"
#include "Common/GameMemory.h"
#include "Common/FileSystem.h"
#include "Common/LocalFileSystem.h"

#include <algorithm>
#include <set>
#include <string>

#if RTS_ZEROHOUR
#include "Common/Registry.h"
#endif

#include "Utility/endian_compat.h"
#include "Common/GameLog.h"


static const char BIGFileIdentifier[] = { 'B', 'I', 'G', 'F' };

struct BIGFileHeader {
	char identifier[sizeof(BIGFileIdentifier)];
	UnsignedInt archiveFileSize; // little endian, retail reads it as Int so 2 GB max
	UnsignedInt numFiles; // big endian
	UnsignedInt firstEntryOffset; // big endian
};

struct BIGFileEntryHeader {
	UnsignedInt fileOffset; // big endian
	UnsignedInt fileSize; // big endian
};

static_assert(sizeof(BIGFileHeader) == 16, "Incorrect BIG header size");
static_assert(sizeof(BIGFileEntryHeader) == 8, "Incorrect BIG entry header size");

// Returns the length of the string, or -1 if it is truncated or does not fit the buffer.
static Int readNullTerminatedString(File *fp, char *buffer, Int bufferSize) {
	for (Int i = 0; i < bufferSize; ++i) {
		if (fp->read(buffer + i, 1) != 1) {
			return -1;
		}
		if (buffer[i] == 0) {
			return i;
		}
	}
	return -1;
}

BIGFileSystem::BIGFileSystem() : ArchiveFileSystem() {
}

BIGFileSystem::~BIGFileSystem() {
}

// Whether the folders of the games are searched now (init), whose archives isGameArchive chooses.
static Bool s_gameFolders = FALSE;

void BIGFileSystem::init() {
	DEBUG_ASSERTCRASH(TheLocalFileSystem != nullptr, ("TheLocalFileSystem must be initialized before TheArchiveFileSystem."));
	if (TheLocalFileSystem == nullptr) {
		return;
	}

	// TheSuperHackers @feature tedovichka 04/11/2026 The mod.ini of -mod before the archives of the game: those it hides
	// are not loaded.
	const AsciiString modDir = CommandLine::findModFolder();
	if (modDir.isNotEmpty())
		CommandLine::readModConfig(modDir);

	s_gameFolders = TRUE;
	loadArchiveFilesFromDirectory("", "*.big");

#if RTS_ZEROHOUR
    // load original Generals assets
    AsciiString installPath;
    GetStringFromGeneralsRegistry("", "InstallPath", installPath );
    //@todo this will need to be ramped up to a crash for release
    DEBUG_ASSERTCRASH(!installPath.isEmpty(), ("Be 1337! Go install Generals!"));
    if (!installPath.isEmpty())
      loadArchiveFilesFromDirectory(installPath, "*.big");
#endif
	s_gameFolders = FALSE;

	// TheSuperHackers @feature tedovichka 04/11/2026 A mod that hides archives of the game (its mod.ini, read above)
	// replaces them: its archives load now, with the game's, so that its GameData.ini is the one read, as GenLauncher
	// puts C&C World War II into the game folder. Any other mod loads after GameData.ini, as in retail.
	if (FileSystem::hidesArchives() && modDir.isNotEmpty())
	{
		TheWritableGlobalData->m_modDir = modDir;
		loadMods();
	}
}

void BIGFileSystem::reset() {
}

void BIGFileSystem::update() {
}

void BIGFileSystem::postProcessLoad() {
}

ArchiveFile * BIGFileSystem::openArchiveFile(const Char *filename) {
	File *fp = TheLocalFileSystem->openFile(filename, File::READ | File::BINARY);
	AsciiString archiveFileName;
	archiveFileName = filename;
	archiveFileName.toLower();
	UnsignedInt archiveFileSize = 0;
	UnsignedInt numLittleFiles = 0;
	BIGFileHeader header;

	DEBUG_LOG(("BIGFileSystem::openArchiveFile - opening BIG file %s", filename));

	if (fp == nullptr) {
		DEBUG_CRASH(("Could not open archive file %s for parsing", filename));
		return nullptr;
	}

	AsciiString asciibuf;
	char buffer[_MAX_PATH];
	if (fp->read(&header, sizeof(header)) != sizeof(header) || memcmp(header.identifier, BIGFileIdentifier, sizeof(BIGFileIdentifier)) != 0) {
		DEBUG_CRASH(("Error reading BIG file header in file %s", filename));
		fp->close();
		fp = nullptr;
		return nullptr;
	}

	archiveFileSize = letoh(header.archiveFileSize);
	numLittleFiles = betoh(header.numFiles);

	DEBUG_LOG(("BIGFileSystem::openArchiveFile - size of archive file is %u bytes", archiveFileSize));

//	char t;

	DEBUG_LOG(("BIGFileSystem::openArchiveFile - %u are contained in archive", numLittleFiles));
//	for (Int i = 0; i < 2; ++i) {
//		t = buffer[i];
//		buffer[i] = buffer[(4-i)-1];
//		buffer[(4-i)-1] = t;
//	}

	// read in each directory listing.
	ArchivedFileInfo fileInfo;
	ArchiveFile *archiveFile = NEW ArchiveFile(filename, AsciiString::TheEmptyString);

	Bool corrupt = FALSE;
	for (UnsignedInt i = 0; i < numLittleFiles; ++i) {
		BIGFileEntryHeader entry;
		if (fp->read(&entry, sizeof(entry)) != sizeof(entry)) {
			corrupt = TRUE;
			break;
		}

		fileInfo.m_archiveFilename = archiveFileName;
		fileInfo.m_offset = betoh(entry.fileOffset);
		fileInfo.m_size = betoh(entry.fileSize);

		// read in the path name of the file.
		const Int pathIndex = readNullTerminatedString(fp, buffer, sizeof(buffer));
		if (pathIndex < 0) {
			corrupt = TRUE;
			break;
		}

		char *leafName = getFileName(buffer);

		fileInfo.m_filename = leafName;
		fileInfo.m_filename.toLower();
		*leafName = 0;

		AsciiString path;
		path = buffer;

		AsciiString debugpath;
		debugpath = path;
		debugpath.concat(fileInfo.m_filename);
//		DEBUG_LOG(("BIGFileSystem::openArchiveFile - adding file %s to archive file %s, file number %d", debugpath.str(), fileInfo.m_archiveFilename.str(), i));

		archiveFile->addFile(path, &fileInfo);
	}

	if (corrupt) {
		DEBUG_CRASH(("Truncated or corrupt directory in BIG file %s", filename));
		delete archiveFile;
		fp->close();
		fp = nullptr;
		return nullptr;
	}

	archiveFile->attachFile(fp);

	// leave fp open as the archive file will be using it.

	return archiveFile;
}

void BIGFileSystem::closeArchiveFile(const Char *filename) {
	// Need to close the specified big file
	ArchiveFileMap::iterator it =  m_archiveFileMap.find(filename);
	if (it == m_archiveFileMap.end()) {
		return;
	}

	if (stricmp(filename, MUSIC_BIG) == 0) {
		// Stop the current audio
		TheAudio->stopAudio(AudioAffect_Music);

		// No need to turn off other audio, as the lookups will just fail.
	}
	DEBUG_ASSERTCRASH(stricmp(filename, MUSIC_BIG) == 0, ("Attempting to close Archive file '%s', need to add code to handle its shutdown correctly.", filename));

	// may need to do some other processing here first.

	delete (it->second);
	m_archiveFileMap.erase(it);
}

void BIGFileSystem::closeAllArchiveFiles() {
}

void BIGFileSystem::closeAllFiles() {
}

// A path of the search of the game folder without the "./" it may start with.
static const char* withoutDotSlash(const AsciiString& path)
{
	const char* p = path.str();
	if (p[0] == '.' && (p[1] == '\\' || p[1] == '/'))
		p += 2;
	return p;
}

// TheSuperHackers @bugfix tedovichka 04/11/2026 Of the folders of Zero Hour and of Generals only the archives of the
// games themselves load, at the top of each folder: their names in every edition (the lobby's gameFiles.json, Steam's) and
// those of each language. The search of a folder goes into its subfolders and takes every *.big: the mods that the user
// data of Commanders Online keeps there (CommandersOnlineData/Mods), and archives of mods installed into the game folder
// themselves (Contra's !ContraXBeta2_*.big that its launcher leaves when it ends badly) loaded over every game, the plain
// one and the other mods: on v138 an engine on the Community Patch loaded Contra's and ended with code 1, and on 4 Nov
// one in a browser on Windows ended on Contra's ai_markers.ini. A mod is loaded only as -mod names it. (s_gameFolders:
// while init searches the two folders.)
// A path as a key: lower case, '\\' for every separator, without a "./" before it and the separators after it, so that the
// folder searched (Generals' "./ZH_Generals" of the server, "A:\\...\\ZH_Generals\\" of the registry) and the paths it gives
// compare.
static std::string pathKey(const char* path)
{
	std::string key;
	for (const char* c = path; *c != '\0'; ++c)
		key += (*c == '/' || *c == '\\') ? '\\' : static_cast<char>(tolower(static_cast<unsigned char>(*c)));
	while (key.size() >= 2 && key[0] == '.' && key[1] == '\\')
		key.erase(0, 2);
	while (!key.empty() && key.back() == '\\')
		key.pop_back();
	return key;
}

// The folder of a path as a key (pathKey), empty at the top.
static std::string folderOf(const std::string& key)
{
	const size_t slash = key.find_last_of('\\');
	return slash == std::string::npos ? std::string() : key.substr(0, slash);
}

// Of the paths a search of the folder of Zero Hour gave, the folder of Generals in it, as Steam keeps it (ZH_Generals): the
// shallowest that holds INI.big beside W3D.big, as the engine page finds it (findGame). Empty without one: the folder of
// Generals is then the one the registry names, searched apart.
static std::string generalsFolderIn(const FilenameList& paths)
{
	std::set<std::string> withIni, withW3d;
	for (const AsciiString& path : paths)
	{
		const std::string key = pathKey(path.str());
		const std::string name = key.substr(key.find_last_of('\\') + 1);
		if (name == "ini.big")
			withIni.insert(folderOf(key));
		else if (name == "w3d.big")
			withW3d.insert(folderOf(key));
	}
	std::string best;
	for (const std::string& folder : withIni)
		if (!folder.empty() && withW3d.count(folder) != 0
			&& (best.empty() || std::count(folder.begin(), folder.end(), '\\') < std::count(best.begin(), best.end(), '\\')))
			best = folder;
	return best;
}

// Whether an archive a search of a folder of the games gave is one of the game's, at the top of the folder searched or of
// the folder of Generals inside it.
static Bool isGameArchive(const AsciiString& path, const AsciiString& dir, const std::string& generals)
{
	const std::string entry = pathKey(path.str());
	const size_t slash = entry.find_last_of('\\');
	const std::string folder = folderOf(entry);
	if (folder != pathKey(dir.str()) && (generals.empty() || folder != generals))
		return FALSE;
	const char* p = entry.c_str() + (slash == std::string::npos ? 0 : slash + 1);
	static const char* const ARCHIVES[] = {
		// Zero Hour
		"AudioZH.big", "INIZH.big", "MapsZH.big", "Music.big", "MusicZH.big", "PatchData.big", "PatchINI.big", "PatchWindow.big",
		"PatchZH.big", "ShadersZH.big", "SpeechZH.big", "TerrainZH.big", "TexturesZH.big", "W3DZH.big", "WindowZH.big", "gensecZH.big",
		// Generals
		"Audio.big", "INI.big", "Patch.big", "Speech.big", "Terrain.big", "Textures.big", "W3D.big", "Window.big", "gensec.big",
		"maps.big", "shaders.big" };
	for (const char* archive : ARCHIVES)
		if (stricmp(p, archive) == 0)
			return TRUE;
	// <language>ZH.big, Audio<language>ZH.big, Speech<language>ZH.big, W3D<language>ZH.big; the same without ZH for Generals.
	static const char* const LANGUAGES[] = { "arabic", "brazilian", "chinese", "english", "french", "german", "italian", "korean",
		"polish", "russian", "spanish" };
	static const char* const KINDS[] = { "", "audio", "speech", "w3d" };
	for (const char* language : LANGUAGES)
		for (const char* kind : KINDS)
			for (const char* end : { "zh.big", ".big" })
			{
				AsciiString name;
				name.format("%s%s%s", kind, language, end);
				if (stricmp(p, name.str()) == 0)
					return TRUE;
			}
	return FALSE;
}

Bool BIGFileSystem::loadArchiveFilesFromDirectory(AsciiString dir, AsciiString fileMask, Bool overwrite) {

	FilenameList filenameList;
	TheLocalFileSystem->getFileListInDirectory(dir, "", fileMask, filenameList, TRUE);
	const std::string generals = s_gameFolders ? generalsFolderIn(filenameList) : std::string();
	// TheSuperHackers @info tedovichka 15/11/2026 COMMANDERS_INI_TRACE (INI.cpp): what each search found, and each archive
	// below in the order loaded, on the output, for a build whose data checksum parts from another's.
	static const bool traceArchives = getenv("COMMANDERS_INI_TRACE") != nullptr;
	if (traceArchives)
		printf("ARCHIVES of '%s' (%s): %d found, Generals in '%s'\n", dir.str(), fileMask.str(), (int)filenameList.size(), generals.c_str());

	// TheSuperHackers @feature tedovichka 22/12/2026 The folder of Generals as the search gave it, for the loose files a mod
	// reads from there (FileSystem::aliasLoose): the first one found.
	if (!generals.empty())
	{
		for (const AsciiString& path : filenameList)
		{
			const std::string key = pathKey(path.str());
			if (folderOf(key) == generals && key.substr(key.find_last_of('\\') + 1) == "ini.big")
			{
				AsciiString folder = path;
				folder.truncateBy(strlen("INI.big"));
				FileSystem::setGeneralsFolderOnce(folder);
				break;
			}
		}
	}

	Bool actuallyAdded = FALSE;
	FilenameListIter it = filenameList.begin();
	while (it != filenameList.end()) {
		if (s_gameFolders && !isGameArchive(*it, dir, generals)) {
			GameLog::write("Archive %s left out: not an archive of the game", it->str());
			if (traceArchives)
				printf("ARCHIVE %s left out: not an archive of the game (folder %s, Generals %s)\n", it->str(), dir.str(), generals.c_str());
			it++;
			continue;
		}

		// TheSuperHackers @feature tedovichka 04/11/2026 An archive of the game folder that a mod's mod.ini hides (Hide =
		// INIZH.big) is not loaded, as a loose file there is absent: a total conversion such as C&C World War II replaces
		// the game's own archives, which GenLauncher does with an empty archive of the same name.
		if (dir.isEmpty() && FileSystem::isHiddenLoose(withoutDotSlash(*it))) {
			GameLog::write("Archive %s left out: the mod hides it", it->str());
			if (traceArchives)
				printf("ARCHIVE %s left out: the mod hides it\n", it->str());
			it++;
			continue;
		}

#if RTS_ZEROHOUR
		// TheSuperHackers @bugfix bobtista 18/11/2025 Skip duplicate INIZH.big in Data\INI to prevent CRC mismatches.
		// English, Chinese, and Korean SKUs shipped with two INIZH.big files (one in Run directory, one in Run\Data\INI).
		// The DeleteFile cleanup doesn't work on EA App/Origin installs because the folder is not writable, so we skip loading it instead.
		if (it->endsWithNoCase("Data\\INI\\INIZH.big") || it->endsWithNoCase("Data/INI/INIZH.big")) {
			GameLog::write("Archive %s left out: the copy of INIZH.big in Data\\INI", it->str());
			it++;
			continue;
		}
#endif

		ArchiveFile *archiveFile = openArchiveFile((*it).str());

		// TheSuperHackers @feature tedovichka 02/11/2026 The log of the game names each archive it loads: those of a mod
		// override the others, and among the others the first one that has a file.
		if (GameLog::isOpen()) {
			FileInfo info;
			const Bool known = TheLocalFileSystem->getFileInfo(*it, &info);
			GameLog::write("Archive %s, %lld bytes%s%s", it->str(), known ? (long long)info.size() : -1ll,
				overwrite ? ", over the others" : "", archiveFile == nullptr ? ", could not be read" : "");
		}

		if (traceArchives)
			printf("ARCHIVE %s%s%s\n", it->str(), overwrite ? ", over the others" : "", archiveFile == nullptr ? ", could not be read" : "");

		if (archiveFile != nullptr) {
			DEBUG_LOG(("BIGFileSystem::loadArchiveFilesFromDirectory - loading %s into the directory tree.", (*it).str()));
			loadIntoDirectoryTree(archiveFile, overwrite);
			m_archiveFileMap[(*it)] = archiveFile;
			DEBUG_LOG(("BIGFileSystem::loadArchiveFilesFromDirectory - %s inserted into the archive file map.", (*it).str()));
			actuallyAdded = TRUE;
		}

		it++;
	}

	return actuallyAdded;
}

void BIGFileSystem::loadMods()
{
	if (m_modsLoaded)
		return;
	m_modsLoaded = TRUE;

	if (TheGlobalData->m_modBIG.isNotEmpty())
	{
		ArchiveFile *archiveFile = openArchiveFile(TheGlobalData->m_modBIG.str());

		if (archiveFile != nullptr) {
			DEBUG_LOG(("BIGFileSystem::loadMods - loading %s into the directory tree.", TheGlobalData->m_modBIG.str()));
			loadIntoDirectoryTree(archiveFile, TRUE);
			m_archiveFileMap[TheGlobalData->m_modBIG] = archiveFile;
			DEBUG_LOG(("BIGFileSystem::loadMods - %s inserted into the archive file map.", TheGlobalData->m_modBIG.str()));
		}
		else
		{
			DEBUG_LOG(("BIGFileSystem::loadMods - could not openArchiveFile(%s)", TheGlobalData->m_modBIG.str()));
		}
	}

	// TheSuperHackers @feature tedovichka 23/12/2026 The archives of the game folders that the mod puts over the others, in
	// the order of its lines (FileSystem::putArchiveOver), before its own archives, which win still. Each archive of the map
	// whose path matches, in the order of the map.
	for (const FileSystem::ArchiveOver& over : FileSystem::getArchivesOver())
	{
		const AsciiString pattern = FileSystem::withGeneralsFolder(over.archive);
		Bool found = FALSE;
		for (ArchiveFileMap::iterator archive = m_archiveFileMap.begin(); archive != m_archiveFileMap.end(); ++archive)
		{
			if (!FileSystem::matchesPathPattern(pattern.str(), archive->first.str()))
				continue;
			loadIntoDirectoryTree(archive->second, TRUE, over.path.isEmpty() ? nullptr : over.path.str());
			GameLog::write("Archive %s over the others%s%s: the mod puts it there", archive->first.str(),
				over.path.isEmpty() ? "" : ", its files ", over.path.str());
			found = TRUE;
		}
		if (!found)
			GameLog::write("No archive is %s, which the mod puts over the others", pattern.str());
	}

	if (TheGlobalData->m_modDir.isNotEmpty())
	{
		GameLog::write("Mod folder %s", TheGlobalData->m_modDir.str());
		MAYBE_UNUSED Bool ret = loadArchiveFilesFromDirectory(TheGlobalData->m_modDir, "*.big", TRUE);
		// TheSuperHackers @feature tedovichka 04/11/2026 The archives of a mod kept under CommandersOnlineData/Mods are named
		// <archive>.big.mod, which no search of a game folder for *.big takes (Steam's Zero Hour neither, by the long name
		// or by the 8.3 one, *.MOD): in the folder of -mod they are its archives all the same.
		ret = loadArchiveFilesFromDirectory(TheGlobalData->m_modDir, "*.big.mod", TRUE) || ret;
		(void)ret;
		DEBUG_ASSERTLOG(ret, ("loadArchiveFilesFromDirectory(%s) returned FALSE!", TheGlobalData->m_modDir.str()));
	}
}
