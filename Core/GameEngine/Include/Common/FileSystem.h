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

//----------------------------------------------------------------------------=
//
//                       Westwood Studios Pacific.
//
//                       Confidential Information
//                Copyright(C) 2001 - All Rights Reserved
//
//----------------------------------------------------------------------------
//
// Project:    GameEngine
//
// Module:     IO
//
// File name:  FileSystem.h
//
// Created:
//
//----------------------------------------------------------------------------

#pragma once

//----------------------------------------------------------------------------
//           Includes
//----------------------------------------------------------------------------

#include "Common/file.h"
#include "Common/STLTypedefs.h"
#include "Common/SubsystemInterface.h"

#include <Utility/hash_map_adapter.h>

#include "WWLib/mutex.h"

//----------------------------------------------------------------------------
//           Forward References
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------
//           Type Defines
//----------------------------------------------------------------------------

// Orders file names case insensitive.
// TheSuperHackers @tweak Also orders file names path separator insensitive,
// so that the kind and number of path separators make no difference.
struct FilenameLess
{
	bool operator()(const AsciiString& a, const AsciiString& b) const;
};

typedef std::set<AsciiString, FilenameLess> FilenameList;
typedef FilenameList::iterator FilenameListIter;
typedef UnsignedByte FileInstance;

//----------------------------------------------------------------------------
//           Type Defines
//----------------------------------------------------------------------------
//#define W3D_DIR_PATH "../FinalArt/W3D/"					///< .w3d files live here
//#define TGA_DIR_PATH "../FinalArt/Textures/"		///< .tga texture files live here
//#define TERRAIN_TGA_DIR_PATH "../FinalArt/Terrain/"		///< terrain .tga texture files live here
#define W3D_DIR_PATH "Art/W3D/"					///< .w3d files live here
#define TGA_DIR_PATH "Art/Textures/"		///< .tga texture files live here
#define TERRAIN_TGA_DIR_PATH "Art/Terrain/"		///< terrain .tga texture files live here
#define MAP_PREVIEW_DIR_PATH "%sMapPreviews/"	///< We need a common place we can copy the map previews to at runtime.
#define USER_W3D_DIR_PATH "%sW3D/"					///< .w3d files live here
#define USER_TGA_DIR_PATH "%sTextures/"		///< User .tga texture files live here

// the following defines are only to be used while maintaining legacy compatibility
// with old files until they are completely gone and in the regular art set
#ifdef MAINTAIN_LEGACY_FILES
#define LEGACY_W3D_DIR_PATH "../LegacyArt/W3D/"				///< .w3d files live here
#define LEGACY_TGA_DIR_PATH "../LegacyArt/Textures/"	///< .tga texture files live here
#endif  // MAINTAIN_LEGACY_FILES

// LOAD_TEST_ASSETS automatically loads w3d assets from the TEST_W3D_DIR_PATH
// without having to add an INI entry.
#if defined(RTS_DEBUG)
#define LOAD_TEST_ASSETS 1
#endif

#ifdef LOAD_TEST_ASSETS
	#define ROAD_DIRECTORY		"../TestArt/TestRoad/"
	#define TEST_STRING				"***TESTING"
	// the following directories will be used to look for test art
	#define LOOK_FOR_TEST_ART
	#define TEST_W3D_DIR_PATH "../TestArt/"					///< .w3d files live here
	#define TEST_TGA_DIR_PATH "../TestArt/"		///< .tga texture files live here
#endif

#ifndef ENABLE_FILESYSTEM_LOGGING
#define ENABLE_FILESYSTEM_LOGGING (0)
#endif


struct FileInfo {

	FileInfo()
		: sizeHigh(0)
		, sizeLow(0)
		, timestampHigh(0)
		, timestampLow(0)
	{
	}

	Int64 size() const { return (Int64)sizeHigh << 32 | sizeLow; }
	Int64 timestamp() const { return (Int64)timestampHigh << 32 | timestampLow; }

	Int sizeHigh;
	Int sizeLow;
	Int timestampHigh;
	Int timestampLow;
};

//===============================
// FileSystem
//===============================
/**
  * FileSystem is an interface class for creating specific FileSystem objects.
  *
	* A FileSystem object's implementation decides what derivative of File object needs to be
	* created when FileSystem::Open() gets called.
	*/
// TheSuperHackers @feature xezon 23/08/2025 Implements file instance access.
// Can be used to access different versions of files in different archives under the same name.
// Instance 0 refers to the top file that shadows all other files under the same name.
// 
// TheSuperHackers @bugfix xezon 26/10/2025 Adds a mutex to the file exist map to try prevent
// application hangs during level load after the file exist map was corrupted because of writes
// from multiple threads.
//
// TheSuperHackers @feature Mauller 24/04/2026 Add extension removal functions
//===============================
class FileSystem : public SubsystemInterface
{
  FileSystem(const FileSystem&);
  FileSystem& operator=(const FileSystem&);

public:
	FileSystem();
	virtual ~FileSystem() override;

	virtual void init() override;
	virtual void reset() override;
	virtual void update() override;

	File* openFile( const Char *filename, Int access = File::NONE, size_t bufferSize = File::BUFFERSIZE, FileInstance instance = 0 ); ///< opens a File interface to the specified file
	Bool doesFileExist(const Char *filename, FileInstance instance = 0) const; ///< returns TRUE if the file exists.  filename should have no directory.
	void getFileListInDirectory(const AsciiString& directory, const AsciiString& searchName, FilenameList &filenameList, Bool searchSubdirectories) const; ///< search the given directory for files matching the searchName (egs. *.ini, *.rep).  Possibly search subdirectories.
	Bool getFileInfo(const AsciiString& filename, FileInfo *fileInfo, FileInstance instance = 0) const; ///< fills in the FileInfo struct for the file given. returns TRUE if successful.

	Bool createDirectory(AsciiString directory); ///< create a directory of the given name.

	static AsciiString normalizePath(const AsciiString& path);	///< normalizes a file path. The path can refer to a directory. File path must be absolute, but does not need to exist. Returns an empty string on failure.
	static Bool isPathInDirectory(const AsciiString& testPath, const AsciiString& basePath);	///< determines if a file path is within a base path. Both paths must be absolute, but do not need to exist.

	static bool removeExtension(AsciiString& path);
	static bool removeExtension(UnicodeString& path);

	/// Appends the native separator to nonempty paths unless either separator is already at the end.
	/// Existing separators are not converted.
	static void appendPathSeparator(AsciiString& path);

	/// Writes the key form of a path: lowercase ascii with every run of separators as one backslash,
	/// except that on Windows the separator pair at the start of a UNC or device path stays a pair.
	/// Two paths refer to the same game file exactly when their keys are equal.
	/// Returns FALSE and writes an empty key if the key does not fit.
	static Bool makePathKey(Char* key, size_t keySize, const Char* path);

	/// Compares the key forms of two paths like strcmp, without building them.
	static Int comparePath(const Char* a, const Char* b);

	// TheSuperHackers @feature tedovichka 04/11/2026 Loose paths of the game folder that the game must not see (the Hide of
	// a mod's mod.ini): their files come from the archives, the mod's own, as its game servers see them. An archive of the
	// game folder at such a path is not loaded (BIGFileSystem).
	static void hideLoose(const Char* path);
	static Bool isHiddenLoose(const Char* filename);
	/// Whether one of the hidden paths is an archive (*.big): the mod replaces the game's archives.
	static Bool hidesArchives();
	/// TheSuperHackers @feature tedovichka 22/12/2026 The loose files under a path of the game folder read from under
	/// another (the Loose of a mod's mod.ini): a mod of the data of Generals takes the AI scripts of Generals, which lie
	/// loose in its folder. target may start with "<Generals>", the folder of Generals (setGeneralsFolder).
	static void aliasLoose(const Char* path, const Char* target);
	/// The path read instead of a loose file, if one of the aliases has it.
	static Bool findLooseAlias(const Char* filename, AsciiString& target);
	/// The folder whose archives of Generals the engine loads (BIGFileSystem): ZH_Generals on Steam, or the registry's.
	/// The first one given stays.
	static void setGeneralsFolderOnce(const AsciiString& folder);
	/// A path with "<Generals>" at its start as the folder of Generals; other paths as they are.
	static AsciiString withGeneralsFolder(const AsciiString& path);
	/// Whether a path matches a pattern where '*' is any text, both compared as keys (makePathKey).
	static Bool matchesPathPattern(const Char* pattern, const Char* path);

	/// TheSuperHackers @feature tedovichka 23/12/2026 Files inside archives of the game that a mod hides (mod.ini:
	/// HideInArchive = <archive> <path>, '*' for any text): an archive whose file name matches gives none of its files
	/// under the path. Generals' mod hides the art of Zero Hour's language archives, which W3DFileSystem looks in first
	/// (Data/<language>/Art/Textures) and whose UI atlases have Zero Hour's layout under the names of Generals'.
	static void hideInArchives(const Char* archivePattern, const Char* pathPattern);
	static Bool hidesInArchives();
	static Bool isHiddenInArchive(const AsciiString& archiveName, const AsciiString& path);
	/// TheSuperHackers @feature tedovichka 23/12/2026 Archives of the game folders that a mod puts over the others (mod.ini:
	/// Over = <path>, '*' for any text, <Generals> for the folder of Generals): each then wins every file it has, in the
	/// order of the lines, and the mod's own archives over them all (BIGFileSystem::loadMods). Generals' mod puts Generals'
	/// art and sounds over Zero Hour's of the same names.
	/// With a path pattern, only the archive's files under it (Over = <archive> <path>).
	struct ArchiveOver
	{
		AsciiString archive;
		AsciiString path;	///< empty for all the files of the archive
	};
	static void putArchiveOver(const Char* pattern, const Char* pathPattern);
	static const std::vector<ArchiveOver>& getArchivesOver();
	/// TheSuperHackers @feature tedovichka 04/11/2026 Whether a loose file of the game folder is not one the game reads:
	/// any but its cursors, water, movies, the scripts and language filter it ships, the maps of Maps and the user data, as the INI, texts or
	/// windows a mod left there. What the game writes is not restricted.
	static Bool isForeignLoose(const Char* filename);

protected:
#if ENABLE_FILESYSTEM_EXISTENCE_CACHE
	struct FileExistData
	{
		FileExistData() : instanceExists(0), instanceDoesNotExist(~FileInstance(0)) {}
		FileInstance instanceExists;
		FileInstance instanceDoesNotExist;
	};
	typedef std::hash_map<
		rts::string_key<AsciiString>, FileExistData,
		rts::string_key_hash,
		rts::string_key_equal> FileExistMap;

	mutable FileExistMap m_fileExist;
	mutable FastCriticalSectionClass m_fileExistMutex;
#endif
};

extern FileSystem*	TheFileSystem;



//----------------------------------------------------------------------------
//           Inlining
//----------------------------------------------------------------------------

inline bool FilenameLess::operator()(const AsciiString& a, const AsciiString& b) const
{
	return FileSystem::comparePath(a.str(), b.str()) < 0;
}
