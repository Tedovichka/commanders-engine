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

//----------------------------------------------------------------------------
//
//                       Westwood Studios Pacific.
//
//                       Confidential Information
//                Copyright(C) 2001 - All Rights Reserved
//
//----------------------------------------------------------------------------
//
// Project:   WSYS Library
//
// Module:    IO
//
// File name: IO_FileSystem.cpp
//
// Created:   4/23/01
//
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------
//         Includes
//----------------------------------------------------------------------------

#include "PreRTS.h"

#include <algorithm>

#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/INI.h"

#include "Common/ArchiveFileSystem.h"
#include "Common/GameAudio.h"
#include "Common/LocalFileSystem.h"
#include "Common/PerfTimer.h"
#include "Common/GameLog.h"



DECLARE_PERF_TIMER(FileSystem)

//----------------------------------------------------------------------------
//         Externals
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Defines
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Types
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Data
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Public Data
//----------------------------------------------------------------------------

//===============================
// TheFileSystem
//===============================
/**
  *	This is the FileSystem's singleton class. All file access
	* should be through TheFileSystem, unless code needs to use an explicit
	* File or FileSystem derivative.
	*
	* Using TheFileSystem->open and File exclusively for file access, particularly
	* in library or modular code, allows applications to transparently implement
	* file access as they see fit. This is particularly important for code that
	* needs to be shared between applications, such as games and tools.
	*/
//===============================

FileSystem	*TheFileSystem = nullptr;

//----------------------------------------------------------------------------
//         Private Prototypes
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------
//         Private Functions
//----------------------------------------------------------------------------

// The character as it is written in a path key.
static UnsignedByte toPathKeyChar(Char ch)
{
	if (isPathSeparator(ch))
		return '\\';

	if (ch >= 'A' && ch <= 'Z')
		return (UnsignedByte)(ch + ('a' - 'A'));

	return (UnsignedByte)ch;
}

// Returns the end of the separator pair that starts a UNC or device path, such as \\server\share.
// Windows keeps this pair apart from the single separator of a rooted path. Other platforms read
// two leading separators as one.
// TheSuperHackers @feature tedovichka 04/11/2026 The loose paths of the game folder that the game must not see (the Hide
// of a mod's mod.ini, CommandLine.cpp): the keys of their paths, without a separator at the end.
static std::vector<AsciiString> s_hiddenLoose;

// TheSuperHackers @feature tedovichka 22/12/2026 The loose paths of the game folder read from elsewhere (the Loose of a
// mod's mod.ini): the key of the path and the path read instead; and the folder of Generals that "<Generals>" names there.
struct LooseAlias
{
	AsciiString key;
	AsciiString target;
};
static std::vector<LooseAlias> s_looseAliases;
static AsciiString s_generalsFolder;

// TheSuperHackers @feature tedovichka 23/12/2026 The files a mod hides inside archives (HideInArchive of mod.ini): the
// pattern of the archive's file name and that of the paths, both as keys; and the archives it puts over the others (Over).
struct ArchiveHide
{
	AsciiString archive;
	AsciiString path;
};
static std::vector<ArchiveHide> s_archiveHides;
static std::vector<FileSystem::ArchiveOver> s_archivesOver;

// A path as a key (lower case, '\\' for each separator), without a "./" before it.
static AsciiString patternKey(const Char* path)
{
	if (path[0] == '.' && isPathSeparator(path[1]))
		path += 2;
	AsciiString key;
	for (const Char* c = path; *c != '\0'; ++c)
		key.concat(static_cast<Char>(toPathKeyChar(*c)));
	return key;
}

// Whether a key matches a pattern key where '*' is any text.
static Bool globMatches(const Char* p, const Char* t)
{
	const Char* star = nullptr;
	const Char* mark = t;
	while (*t != '\0')
	{
		if (*p == '*')
		{
			star = p++;
			mark = t;
		}
		else if (*p == *t)
		{
			++p;
			++t;
		}
		else if (star != nullptr)
		{
			p = star + 1;
			t = ++mark;
		}
		else
			return FALSE;
	}
	while (*p == '*')
		++p;
	return *p == '\0';
}

static const Char* getPathKeyPairEnd(const Char* path)
{
#ifdef _WIN32
	if (isPathSeparator(path[0]) && isPathSeparator(path[1]))
		return path + 2;
#endif
	return path;
}

#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
// Returns the key under which a file is held in the file exist cache.
// A path that is too long for a path key is held under its own spelling.
static const Char* getFileExistKey(Char* keyBuffer, size_t keyBufferSize, const Char* filename)
{
	return FileSystem::makePathKey(keyBuffer, keyBufferSize, filename) ? keyBuffer : filename;
}
#endif


//----------------------------------------------------------------------------
//         Public Functions
//----------------------------------------------------------------------------


//============================================================================
// FileSystem::FileSystem
//============================================================================

FileSystem::FileSystem()
{

}

//============================================================================
// FileSystem::~FileSystem
//============================================================================

FileSystem::~FileSystem()
{

}

//============================================================================
// FileSystem::init
//============================================================================

void		FileSystem::init()
{
	TheLocalFileSystem->init();
	TheArchiveFileSystem->init();
}

//============================================================================
// FileSystem::update
//============================================================================

void		FileSystem::update()
{
	USE_PERF_TIMER(FileSystem)
	TheLocalFileSystem->update();
	TheArchiveFileSystem->update();
}

//============================================================================
// FileSystem::reset
//============================================================================

void		FileSystem::reset()
{
	USE_PERF_TIMER(FileSystem)
	TheLocalFileSystem->reset();
	TheArchiveFileSystem->reset();
}

//============================================================================
// FileSystem::open
//============================================================================

File*		FileSystem::openFile( const Char *filename, Int access, size_t bufferSize, FileInstance instance )
{
	USE_PERF_TIMER(FileSystem)
	File *file = nullptr;

#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
	Char keyBuffer[_MAX_PATH];
	const Char* key = getFileExistKey(keyBuffer, ARRAY_SIZE(keyBuffer), filename);
#endif

	const Bool writes = (access & (File::WRITE | File::CREATE)) != 0;

	// TheSuperHackers @feature tedovichka 22/12/2026 A loose file that a mod reads from elsewhere (findLooseAlias).
	AsciiString aliased;
	if (!writes && instance == 0 && TheLocalFileSystem != nullptr && findLooseAlias(filename, aliased))
	{
		file = TheLocalFileSystem->openFile(aliased.str(), access, bufferSize);
		if (INI::isChecking())
			INI::reportCheckOther("LOOSE", "%s read from %s%s", filename, aliased.str(), file != nullptr ? "" : ": not there");
		if (file != nullptr)
			return file;
	}

	if ( TheLocalFileSystem != nullptr && !isHiddenLoose(filename) && (writes || !isForeignLoose(filename)) )
	{
		if (instance != 0)
		{
			if (TheLocalFileSystem->doesFileExist(filename))
			{
				--instance;
			}
		}
		else
		{
			file = TheLocalFileSystem->openFile( filename, access, bufferSize );

			// TheSuperHackers @feature tedovichka 02/11/2026 A loose file of Data overrides the archives, mods and the
			// Community Patch included: the log of the game names those that do.
			if (file != nullptr && GameLog::isOpen() && (access & (File::WRITE | File::CREATE)) == 0
				&& strnicmp(filename, "Data", 4) == 0 && (filename[4] == '\\' || filename[4] == '/')
				&& TheArchiveFileSystem != nullptr && TheArchiveFileSystem->doesFileExist(filename))
				GameLog::noteLooseFile(filename);

#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
			if (file != nullptr && (file->getAccess() & File::CREATE))
			{
				FastCriticalSectionClass::LockClass lock(m_fileExistMutex);
				FileExistMap::iterator it = m_fileExist.find(FileExistMap::key_type::temporary(key));
				if (it != m_fileExist.end())
				{
					++it->second.instanceExists;
					if (it->second.instanceDoesNotExist != ~FileInstance(0))
						++it->second.instanceDoesNotExist;
				}
				else
				{
					m_fileExist[key];
				}
			}
#endif
		}
	}

	if ( (TheArchiveFileSystem != nullptr) && (file == nullptr) )
	{
		// TheSuperHackers @todo Pass 'access' here?
		file = TheArchiveFileSystem->openFile( filename, 0, instance );
	}

	return file;
}

//============================================================================
// FileSystem::doesFileExist
//============================================================================

Bool FileSystem::doesFileExist(const Char *filename, FileInstance instance) const
{
	USE_PERF_TIMER(FileSystem)

	AsciiString aliased;
	if (instance == 0 && findLooseAlias(filename, aliased) && TheLocalFileSystem->doesFileExist(aliased.str()))
		return TRUE;

#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
	Char keyBuffer[_MAX_PATH];
	const Char* key = getFileExistKey(keyBuffer, ARRAY_SIZE(keyBuffer), filename);

	{
		FastCriticalSectionClass::LockClass lock(m_fileExistMutex);
		FileExistMap::const_iterator it = m_fileExist.find(FileExistMap::key_type::temporary(key));
		if (it != m_fileExist.end())
		{
			// Must test instanceDoesNotExist first!
			if (instance >= it->second.instanceDoesNotExist)
				return FALSE;
			if (instance <= it->second.instanceExists)
				return TRUE;
		}
	}
#endif

	if (!isHiddenLoose(filename) && !isForeignLoose(filename) && TheLocalFileSystem->doesFileExist(filename))
	{
		if (instance == 0)
		{
#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
			{
				FastCriticalSectionClass::LockClass lock(m_fileExistMutex);
				m_fileExist[key];
			}
#endif
			return TRUE;
		}

		--instance;
	}

	if (TheArchiveFileSystem->doesFileExist(filename, instance))
	{
#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
		{
			FastCriticalSectionClass::LockClass lock(m_fileExistMutex);
			FileExistMap::mapped_type& value = m_fileExist[key];
			value.instanceExists = max(value.instanceExists, instance);
		}
#endif
		return TRUE;
	}

#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
	{
		FastCriticalSectionClass::LockClass lock(m_fileExistMutex);
		FileExistMap::mapped_type& value = m_fileExist[key];
		value.instanceDoesNotExist = min(value.instanceDoesNotExist, instance);
	}
#endif
	return FALSE;
}

//============================================================================
// FileSystem::getFileListInDirectory
//============================================================================
void FileSystem::getFileListInDirectory(const AsciiString& directory, const AsciiString& searchName, FilenameList &filenameList, Bool searchSubdirectories) const
{
	USE_PERF_TIMER(FileSystem)
	FilenameList loose;
	TheLocalFileSystem->getFileListInDirectory(AsciiString::TheEmptyString, directory, searchName, loose, searchSubdirectories);
	for (FilenameListIter it = loose.begin(); it != loose.end(); ++it)
		if (!isHiddenLoose(it->str()) && !isForeignLoose(it->str()))
			filenameList.insert(*it);
	TheArchiveFileSystem->getFileListInDirectory(AsciiString::TheEmptyString, directory, searchName, filenameList, searchSubdirectories);
}

//============================================================================
// FileSystem::getFileInfo
//============================================================================
Bool FileSystem::getFileInfo(const AsciiString& filename, FileInfo *fileInfo, FileInstance instance) const
{
	USE_PERF_TIMER(FileSystem)

	// TheSuperHackers @todo Add file info cache?

	if (fileInfo == nullptr) {
		return FALSE;
	}
	memset(fileInfo, 0, sizeof(*fileInfo));

	AsciiString aliased;
	if (instance == 0 && findLooseAlias(filename.str(), aliased) && TheLocalFileSystem->getFileInfo(aliased, fileInfo)) {
		return TRUE;
	}

	if (!isHiddenLoose(filename.str()) && !isForeignLoose(filename.str()) && TheLocalFileSystem->getFileInfo(filename, fileInfo)) {
		if (instance == 0) {
			return TRUE;
		}

		--instance;
	}

	if (TheArchiveFileSystem->getFileInfo(filename, fileInfo, instance)) {
		return TRUE;
	}

	return FALSE;
}

//============================================================================
// FileSystem::createDirectory
//============================================================================
Bool FileSystem::createDirectory(AsciiString directory)
{
	USE_PERF_TIMER(FileSystem)
	if (TheLocalFileSystem != nullptr) {
		return TheLocalFileSystem->createDirectory(directory);
	}
	return FALSE;
}

//============================================================================
// FileSystem::normalizePath
//============================================================================
AsciiString FileSystem::normalizePath(const AsciiString& path)
{
	return TheLocalFileSystem->normalizePath(path);
}

//============================================================================
// FileSystem::isPathInDirectory
//============================================================================
Bool FileSystem::isPathInDirectory(const AsciiString& testPath, const AsciiString& basePath)
{
	AsciiString testPathNormalized = TheFileSystem->normalizePath(testPath);
	AsciiString basePathNormalized = TheFileSystem->normalizePath(basePath);

	if (basePathNormalized.isEmpty())
	{
		DEBUG_CRASH(("Unable to normalize base directory path '%s'.", basePath.str()));
		return false;
	}
	else if (testPathNormalized.isEmpty())
	{
		DEBUG_CRASH(("Unable to normalize file path '%s'.", testPath.str()));
		return false;
	}

#ifdef _WIN32
	const char* pathSep = "\\";
#else
	const char* pathSep = "/";
#endif

	if (!basePathNormalized.endsWith(pathSep))
	{
		basePathNormalized.concat(pathSep);
	}

#ifdef _WIN32
	if (!testPathNormalized.startsWithNoCase(basePathNormalized))
#else
	if (!testPathNormalized.startsWith(basePathNormalized))
#endif
	{
		return false;
	}

	return true;
}

//============================================================================
// FileSystem::removeExtension - Ascii handling variant
//============================================================================
bool FileSystem::removeExtension(AsciiString& path)
{
	if (const Char* ext = getExtension(path.str()))
	{
		path.truncateTo(ext - path.str());
		return true;
	}

	return false;
}

//============================================================================
// FileSystem::removeExtension - Unicode handling variant
//============================================================================
bool FileSystem::removeExtension(UnicodeString& path)
{
	if (const WideChar* ext = getExtension(path.str()))
	{
		path.truncateTo(ext - path.str());
		return true;
	}

	return false;
}

//============================================================================
// FileSystem::appendPathSeparator
//============================================================================
void FileSystem::appendPathSeparator(AsciiString& path)
{
	if (path.isNotEmpty() && !isPathSeparator(path.back()))
	{
		path.concat(getNativePathSeparator());
	}
}

//============================================================================
// FileSystem::makePathKey
//============================================================================
Bool FileSystem::makePathKey(Char* key, size_t keySize, const Char* path)
{
	DEBUG_ASSERTCRASH(keySize > 0, ("FileSystem::makePathKey - key buffer is empty"));

	Char* const keyBegin = key;
	const Char* const keyEnd = key + keySize - 1;
	const Char* const pairEnd = getPathKeyPairEnd(path);

	for (;;)
	{
		const UnsignedByte ch = toPathKeyChar(*path);

		if (ch == '\0')
			break;

		if (key == keyEnd)
		{
			*keyBegin = '\0';
			return FALSE;
		}

		*key++ = ch;
		++path;

		if (ch == '\\')
		{
			while (path > pairEnd && isPathSeparator(*path))
				++path;
		}
	}

	*key = '\0';
	return TRUE;
}

//============================================================================
// FileSystem::hideLoose
//============================================================================
void FileSystem::hideLoose(const Char* path)
{
	AsciiString hidden;
	for (const Char* c = path; *c != '\0'; ++c)
		hidden.concat(static_cast<Char>(toPathKeyChar(*c)));
	while (hidden.isNotEmpty() && hidden.getCharAt(hidden.getLength() - 1) == '\\')
		hidden.removeLastChar();
	// The command line may be read more than once.
	if (hidden.isNotEmpty() && std::find(s_hiddenLoose.begin(), s_hiddenLoose.end(), hidden) == s_hiddenLoose.end())
		s_hiddenLoose.push_back(hidden);
}

//============================================================================
// FileSystem::aliasLoose
//============================================================================
void FileSystem::aliasLoose(const Char* path, const Char* target)
{
	LooseAlias alias;
	for (const Char* c = path; *c != '\0'; ++c)
		alias.key.concat(static_cast<Char>(toPathKeyChar(*c)));
	while (alias.key.isNotEmpty() && alias.key.getCharAt(alias.key.getLength() - 1) == '\\')
		alias.key.removeLastChar();
	alias.target = target;
	while (alias.target.isNotEmpty() && isPathSeparator(alias.target.getCharAt(alias.target.getLength() - 1)))
		alias.target.removeLastChar();
	if (alias.key.isEmpty() || alias.target.isEmpty())
		return;
	// The command line may be read more than once.
	for (const LooseAlias& known : s_looseAliases)
		if (known.key == alias.key)
			return;
	s_looseAliases.push_back(alias);
}

//============================================================================
// FileSystem::setGeneralsFolderOnce
//============================================================================
void FileSystem::setGeneralsFolderOnce(const AsciiString& folder)
{
	if (s_generalsFolder.isNotEmpty())
		return;
	s_generalsFolder = folder;
	while (s_generalsFolder.isNotEmpty() && isPathSeparator(s_generalsFolder.getCharAt(s_generalsFolder.getLength() - 1)))
		s_generalsFolder.removeLastChar();
}

//============================================================================
// FileSystem::withGeneralsFolder
//============================================================================
AsciiString FileSystem::withGeneralsFolder(const AsciiString& path)
{
	static const Char GENERALS[] = "<Generals>";
	const size_t generalsLength = sizeof(GENERALS) - 1;
	if (strnicmp(path.str(), GENERALS, generalsLength) != 0 || s_generalsFolder.isEmpty())
		return path;
	AsciiString out = s_generalsFolder;
	out.concat(path.str() + generalsLength);
	return out;
}

//============================================================================
// FileSystem::matchesPathPattern
//============================================================================
Bool FileSystem::matchesPathPattern(const Char* pattern, const Char* path)
{
	return globMatches(patternKey(pattern).str(), patternKey(path).str());
}

//============================================================================
// FileSystem::hideInArchives
//============================================================================
void FileSystem::hideInArchives(const Char* archivePattern, const Char* pathPattern)
{
	ArchiveHide hide;
	hide.archive = patternKey(archivePattern);
	hide.path = patternKey(pathPattern);
	while (hide.path.isNotEmpty() && hide.path.getCharAt(hide.path.getLength() - 1) == '\\')
		hide.path.removeLastChar();
	if (hide.archive.isEmpty() || hide.path.isEmpty())
		return;
	// The files under the path, at any depth.
	hide.path.concat("\\*");
	for (const ArchiveHide& known : s_archiveHides)
		if (known.archive == hide.archive && known.path == hide.path)
			return;
	s_archiveHides.push_back(hide);
}

Bool FileSystem::hidesInArchives()
{
	return !s_archiveHides.empty();
}

Bool FileSystem::isHiddenInArchive(const AsciiString& archiveName, const AsciiString& path)
{
	if (s_archiveHides.empty())
		return FALSE;
	const Char* name = archiveName.str();
	for (const Char* c = name; *c != '\0'; ++c)
		if (isPathSeparator(*c))
			name = c + 1;
	const AsciiString archiveKey = patternKey(name);
	const AsciiString pathKey = patternKey(path.str());
	for (const ArchiveHide& hide : s_archiveHides)
		if (globMatches(hide.archive.str(), archiveKey.str()) && globMatches(hide.path.str(), pathKey.str()))
			return TRUE;
	return FALSE;
}

//============================================================================
// FileSystem::putArchiveOver
//============================================================================
void FileSystem::putArchiveOver(const Char* pattern, const Char* pathPattern)
{
	ArchiveOver over;
	over.archive = pattern;
	over.path = pathPattern != nullptr ? pathPattern : "";
	if (over.archive.isEmpty())
		return;
	// The command line may be read more than once.
	for (const ArchiveOver& known : s_archivesOver)
		if (known.archive == over.archive && known.path == over.path)
			return;
	s_archivesOver.push_back(over);
}

const std::vector<FileSystem::ArchiveOver>& FileSystem::getArchivesOver()
{
	return s_archivesOver;
}

//============================================================================
// FileSystem::findLooseAlias
//============================================================================
Bool FileSystem::findLooseAlias(const Char* filename, AsciiString& target)
{
	if (filename == nullptr)
		return FALSE;
	const Char* name = filename;
	if (name[0] == '.' && isPathSeparator(name[1]))
		name += 2;
	for (const LooseAlias& alias : s_looseAliases)
	{
		const Char* a = alias.key.str();
		const Char* f = name;
		while (*a != '\0' && toPathKeyChar(*f) == static_cast<UnsignedByte>(*a))
		{
			++a;
			++f;
		}
		if (*a != '\0' || !isPathSeparator(*f))
			continue;
		static const Char GENERALS[] = "<Generals>";
		const size_t generalsLength = sizeof(GENERALS) - 1;
		if (strnicmp(alias.target.str(), GENERALS, generalsLength) == 0)
		{
			if (s_generalsFolder.isEmpty())
				continue;
			target = s_generalsFolder;
			target.concat(alias.target.str() + generalsLength);
		}
		else
			target = alias.target;
		target.concat(f);
		return TRUE;
	}
	return FALSE;
}

//============================================================================
// FileSystem::hidesArchives
//============================================================================
Bool FileSystem::hidesArchives()
{
	for (const AsciiString& hidden : s_hiddenLoose)
	{
		if (hidden.endsWith(".big"))
			return TRUE;
	}
	return FALSE;
}

//============================================================================
// FileSystem::isHiddenLoose
//============================================================================
Bool FileSystem::isHiddenLoose(const Char* filename)
{
	for (const AsciiString& hidden : s_hiddenLoose)
	{
		const Char* h = hidden.str();
		const Char* f = filename;
		while (*h != '\0' && toPathKeyChar(*f) == static_cast<UnsignedByte>(*h))
		{
			++h;
			++f;
		}
		if (*h == '\0' && (*f == '\0' || isPathSeparator(*f)))
			return TRUE;
	}
	return FALSE;
}

//============================================================================
// FileSystem::isForeignLoose
//============================================================================
// TheSuperHackers @feature tedovichka 04/11/2026 Of the loose files of the folder of the game only those the game reads
// are seen: those it ships (its cursors, the water, the movies, the scripts of its AI, langdata.dat of its language
// filter), the maps of Maps (where a lobby
// puts the custom maps of its game servers) and the user data when it lies there. A mod's INI, texts or windows left in
// the game folder (Contra's, The End of Days' generals.csf) would load over every game, the plain one and the other mods:
// on 4 Nov a Community Patch game in a browser ended on Contra's Data\INI\Objecti_markers.ini. A mod's own files come
// from its folder (-mod), the player's from the user data, both absolute paths, which this does not touch.
Bool FileSystem::isForeignLoose(const Char* filename)
{
	if (filename == nullptr || filename[0] == '\0' || isPathSeparator(filename[0]) || filename[1] == ':')
		return FALSE;
	if (filename[0] == '.' && isPathSeparator(filename[1]))
		filename += 2;
	Char key[_MAX_PATH];
	size_t length = 0;
	for (const Char* c = filename; *c != '\0' && length + 1 < ARRAY_SIZE(key); ++c)
		key[length++] = static_cast<Char>(toPathKeyChar(*c));
	key[length] = '\0';
	static const Char* const SEEN_UNDER[] = { "data\\cursors\\", "data\\waterplane\\", "data\\movies\\", "maps\\",
		"commandersonlinedata\\" };
	for (const Char* folder : SEEN_UNDER)
		if (strncmp(key, folder, strlen(folder)) == 0)
			return FALSE;
	static const Char* const SEEN[] = { "data\\scripts\\multiplayerscripts.scb", "data\\scripts\\skirmishscripts.scb",
		"data\\scripts\\scripts.ini", "langdata.dat" };
	for (const Char* file : SEEN)
		if (strcmp(key, file) == 0)
			return FALSE;
	// The movies of a language: Data\<language>\Movies.
	if (strncmp(key, "data\\", 5) == 0)
	{
		const Char* slash = strchr(key + 5, '\\');
		if (slash != nullptr && strncmp(slash, "\\movies\\", 8) == 0)
			return FALSE;
	}
	return TRUE;
}

//============================================================================
// FileSystem::comparePath
//============================================================================
Int FileSystem::comparePath(const Char* a, const Char* b)
{
	const Char* const pairEndA = getPathKeyPairEnd(a);
	const Char* const pairEndB = getPathKeyPairEnd(b);

	for (;;)
	{
		const UnsignedByte ca = toPathKeyChar(*a);
		const UnsignedByte cb = toPathKeyChar(*b);

		if (ca != cb || ca == '\0')
			return (Int)ca - (Int)cb;

		++a;
		++b;

		if (ca == '\\')
		{
			while (a > pairEndA && isPathSeparator(*a))
				++a;
			while (b > pairEndB && isPathSeparator(*b))
				++b;
		}
	}
}
