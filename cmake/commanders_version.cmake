# The version of the Windows programs of Commanders Online, for the VERSIONINFO of their resources (CommandersOnline.rc
# of the shell, CommandersEngine.rc of the engine): the commit the tree was made from. A target of its own writes it into
# a header before every build, and only when it changed, so that a new commit compiles the resources again and links the
# program, and nothing else.
#   include(<this file>)
#   commanders_version_header(<name of that target> <header> <root of the tree>)
# The header defines:
#   COMMANDERS_VERSION_NUMBERS         1,0,<commits>,0 for FILEVERSION and PRODUCTVERSION
#   COMMANDERS_VERSION_STRING          "1.0.<commits>.0"
#   COMMANDERS_PRODUCT_VERSION_STRING  "1.0.<commits> (<commit>)", the commit as the kits name it (8 hex), -dirty for a
#                                      build with uncommitted changes
# <commits> counts the commits up to the tree's (git rev-list --count). They come from the tree's .source, which
# tools/buildhost writes into the copies of the tree that have no .git (sync_tree: build-all, the kits, the native builds),
# else from git; without either they are 0 and "unknown".
if(CMAKE_SCRIPT_MODE_FILE)
	# cmake -DROOT=<tree> -DOUT=<header> [-DGIT=<git>] -P commanders_version.cmake
	set(count 0)
	set(commit "")
	set(dirty FALSE)
	if(EXISTS "${ROOT}/.source")
		file(STRINGS "${ROOT}/.source" lines)
		foreach(line IN LISTS lines)
			if(line MATCHES "^SOURCE_SHORT=([0-9a-f]+)$")
				set(commit "${CMAKE_MATCH_1}")
			elseif(line MATCHES "^SOURCE_COUNT=([0-9]+)$")
				set(count "${CMAKE_MATCH_1}")
			elseif(line STREQUAL "SOURCE_DIRTY=true")
				set(dirty TRUE)
			endif()
		endforeach()
	elseif(GIT)
		execute_process(COMMAND "${GIT}" -C "${ROOT}" rev-parse --short=8 HEAD
			OUTPUT_VARIABLE head RESULT_VARIABLE failed OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
		if(NOT failed)
			set(commit "${head}")
			execute_process(COMMAND "${GIT}" -C "${ROOT}" rev-list --count HEAD
				OUTPUT_VARIABLE count OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
			execute_process(COMMAND "${GIT}" -C "${ROOT}" diff --quiet HEAD RESULT_VARIABLE changed ERROR_QUIET)
			if(changed)
				set(dirty TRUE)
			endif()
		endif()
	endif()
	# A part of a version is 16 bits.
	if(NOT count MATCHES "^[0-9]+$" OR count GREATER 65535)
		set(count 0)
	endif()
	if(commit STREQUAL "")
		set(commit "unknown")
	elseif(dirty)
		string(APPEND commit "-dirty")
	endif()
	set(text "// Made by cmake/commanders_version.cmake: the commit of the build, for the VERSIONINFO of the program.
#define COMMANDERS_VERSION_NUMBERS 1,0,${count},0
#define COMMANDERS_VERSION_STRING \"1.0.${count}.0\"
#define COMMANDERS_PRODUCT_VERSION_STRING \"1.0.${count} (${commit})\"
")
	set(old "")
	if(EXISTS "${OUT}")
		file(READ "${OUT}" old)
	endif()
	if(NOT old STREQUAL text)
		file(WRITE "${OUT}" "${text}")
	endif()
	return()
endif()

set(COMMANDERS_VERSION_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

function(commanders_version_header target header root)
	find_package(Git QUIET)
	add_custom_target(${target} ALL
		COMMAND "${CMAKE_COMMAND}" "-DROOT=${root}" "-DOUT=${header}" "-DGIT=${GIT_EXECUTABLE}" -P "${COMMANDERS_VERSION_SCRIPT}"
		BYPRODUCTS "${header}"
		COMMENT "The version of the build for the resources"
		VERBATIM)
endfunction()
