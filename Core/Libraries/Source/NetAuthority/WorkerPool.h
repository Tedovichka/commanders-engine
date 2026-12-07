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

// A few threads for work that splits into pieces that do not touch each other, like the view of
// each player or the snapshot of each client. The thread that asks works along.

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace NetAuthority
{

/// Below this many entities in all the pieces of some work, waking the threads costs more than the
/// work: it is done on the calling thread.
const size_t PARALLEL_ENTITIES = 4096;

class WorkerPool
{
public:
	/// threads beside the calling one; 0 runs everything on the calling thread.
	explicit WorkerPool(int threads);
	~WorkerPool();

	int getThreadCount() const { return static_cast<int>(m_threads.size()); }

	/// Calls work(i) for every i from 0 to count - 1, spread over the threads, and returns when all
	/// calls returned. One piece runs right here. Called again from within a piece, it runs all of
	/// its own on the thread of that piece.
	void parallelFor(int count, const std::function<void(int)>& work);

private:
	void threadMain();
	void runPieces();

	std::vector<std::thread> m_threads;
	std::mutex m_mutex;
	std::condition_variable m_start;
	std::condition_variable m_done;
	uint64_t m_generation;     ///< Counts the calls of parallelFor, so that a thread sees a new one
	int m_busy;                ///< Threads still on the current call
	bool m_stop;
	bool m_inCall;             ///< A call of parallelFor runs on the threads
	const std::function<void(int)>* m_work;
	int m_count;
	std::atomic<int> m_next;
};

} // namespace NetAuthority
