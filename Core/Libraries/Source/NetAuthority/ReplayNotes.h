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

// The notes of the replay of a match of the authoritative server, beside it as <replay>.notes: what a game server of the same
// build needs to play the same game again from the replay. The replay has the orders of the players; the notes have the build
// that ran the match, the settings of the logic it ran with, and where the time of the live server stopped the queue of path
// searches. The live server goes on with that queue past its budget of cells while its frame has time (Pathfinder), so how
// far the queue got in a frame depends on how fast the machine was then. The playback stops the queue at the same request
// instead, and its world stays that of the match.
//
// The notes are lines of text, written as the match goes, each line flushed:
//   build <commit>                     the build of the game server, as the first line of its log names it
//   setting <key>=<value>              a line of the config that the logic ran with; the config of the playback has it too
//   stop <frame> <call> <taken>        in logic frame <frame>, call <call> of the queue of that frame (from 0), the time of
//                                      the frame stopped the queue after <taken> requests
// A last line without its end, of a server that was killed while it wrote it, does not count.

#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace NetAuthority
{

class ReplayNotes
{
public:
	/// The lines that the notes start with: the build, then a setting line for each "key=value" line of settingLines.
	static std::string header(const std::string& build, const std::string& settingLines);
	/// The line of a stop of the queue of path searches.
	static std::string stopLine(uint32_t frame, uint32_t call, uint32_t taken);

	/// Reads notes; false with why when they are broken. What was read before stays.
	bool parse(const std::string& text, std::string& error);

	const std::string& getBuild() const { return m_build; }
	/// The settings of the notes as lines of a config, "key=value\n" each, in their order.
	const std::string& getSettings() const { return m_settings; }
	/// The requests that the queue took in that call of that frame before the time stopped it, -1 when the time did not.
	int64_t stopOf(uint32_t frame, uint32_t call) const;
	size_t getStopCount() const { return m_stops.size(); }

private:
	static uint64_t keyOf(uint32_t frame, uint32_t call) { return (static_cast<uint64_t>(frame) << 32) | call; }

	std::string m_build;
	std::string m_settings;
	std::map<uint64_t, uint32_t> m_stops;
};

} // namespace NetAuthority
