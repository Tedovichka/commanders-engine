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

#include "WorkerPool.h"

#if RTS_LINUX_SERVER
// TheSuperHackers @performance tedovichka 01/11/2026 Read by ScopedCriticalSection (CriticalSection.h):
// while no thread of a pool can run code of the engine, the engine takes no locks. Raised before the
// mutex that hands a call to the threads, lowered after all of them came back through it.
std::atomic<int> TheWorkerThreadsBusy(0);
#endif

namespace NetAuthority
{

WorkerPool::WorkerPool(int threads)
	: m_generation(0)
	, m_busy(0)
	, m_stop(false)
	, m_inCall(false)
	, m_work(nullptr)
	, m_count(0)
	, m_next(0)
{
	for (int i = 0; i < threads; ++i)
		m_threads.emplace_back(&WorkerPool::threadMain, this);
}

WorkerPool::~WorkerPool()
{
#if RTS_LINUX_SERVER
	// The threads free what the C++ library keeps of them as they quit, through the memory manager of
	// the engine and all at once, while this one waits in join.
	TheWorkerThreadsBusy.fetch_add(1, std::memory_order_relaxed);
#endif
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_stop = true;
	}
	m_start.notify_all();
	for (size_t i = 0; i < m_threads.size(); ++i)
		m_threads[i].join();
#if RTS_LINUX_SERVER
	TheWorkerThreadsBusy.fetch_sub(1, std::memory_order_relaxed);
#endif
}

void WorkerPool::runPieces()
{
	for (int i = m_next.fetch_add(1); i < m_count; i = m_next.fetch_add(1))
		(*m_work)(i);
}

void WorkerPool::parallelFor(int count, const std::function<void(int)>& work)
{
	if (count <= 0)
		return;
	// A call from within a piece of another runs here, on the thread of that piece: the threads are
	// busy with the other call, whose work and count must stay.
	if (count == 1 || m_threads.empty() || m_inCall)
	{
		for (int i = 0; i < count; ++i)
			work(i);
		return;
	}
	m_inCall = true;
#if RTS_LINUX_SERVER
	TheWorkerThreadsBusy.fetch_add(1, std::memory_order_relaxed);
#endif
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_work = &work;
		m_count = count;
		m_next.store(0);
		m_busy = static_cast<int>(m_threads.size());
		++m_generation;
	}
	m_start.notify_all();
	runPieces();
	std::unique_lock<std::mutex> lock(m_mutex);
	m_done.wait(lock, [this]() { return m_busy == 0; });
	m_work = nullptr;
#if RTS_LINUX_SERVER
	TheWorkerThreadsBusy.fetch_sub(1, std::memory_order_relaxed);
#endif
	m_inCall = false;
}

void WorkerPool::threadMain()
{
	uint64_t seen = 0;
	for (;;)
	{
		{
			std::unique_lock<std::mutex> lock(m_mutex);
			m_start.wait(lock, [this, seen]() { return m_stop || m_generation != seen; });
			if (m_stop)
				return;
			seen = m_generation;
		}
		runPieces();
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			if (--m_busy == 0)
				m_done.notify_one();
		}
	}
}

} // namespace NetAuthority
