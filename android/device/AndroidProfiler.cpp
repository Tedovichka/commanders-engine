// The Android app: a profile of the engine's threads without the system's profiler (which a device's security property
// keeps from apps). A timer of each thread's CPU time interrupts it every millisecond (at most each tick of the kernel's
// clock); the handler keeps the program counter and the return addresses of the frame pointers' chain (arm64 code keeps
// frame pointers). The system's code (the GL driver) keeps none: from there the stack is searched for the first address
// that returns into the engine's code after a call, and the chain goes on from the frame record beside it when it is one.
// Every 10 s the hottest places of each thread go to the engine's output (functions outside the engine's library by the
// system's dladdr), and all its stacks to <COMMANDERS_PROFILE>.<thread>.<n>, for android/tools/symbolize-profile.py with
// the build's unstripped libcommanders.so.
#include "AndroidProfiler.h"

#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
const int DEPTH = 24;
const int SAMPLES = 1 << 14;
const int THREADS = 4;

struct Thread
{
	std::atomic<pid_t> tid{ 0 };
	char name[16] = {};
	uintptr_t stackLow = 0;
	uintptr_t stackHigh = 0;
	timer_t timer = {};
	int report = 0;
	std::atomic<int> count{ 0 };
	uintptr_t stacks[SAMPLES][DEPTH];
};

Thread theThreads[THREADS];
std::atomic<int> theThreadCount{ 0 };
uintptr_t theBase = 0;
uintptr_t theTextLow = 0;
uintptr_t theTextHigh = 0;
std::string theFile;
bool theOn = false;

bool inStack(const Thread& thread, uintptr_t address)
{
	return address >= thread.stackLow && address + 16 <= thread.stackHigh && (address & 7) == 0;
}

/// An address of the engine's code right after a call (BL, BLR): a return address.
bool returnsIntoEngine(uintptr_t address)
{
	if (address < theTextLow + 4 || address >= theTextHigh || (address & 3) != 0)
		return false;
	const uint32_t call = *reinterpret_cast<const uint32_t*>(address - 4);
	return (call & 0xFC000000u) == 0x94000000u || (call & 0xFFFFFC1Fu) == 0xD63F0000u;
}

int findText(struct dl_phdr_info* info, size_t, void*)
{
	if (info->dlpi_addr != theBase)
		return 0;
	for (int i = 0; i < info->dlpi_phnum; ++i)
	{
		const ElfW(Phdr)& header = info->dlpi_phdr[i];
		if (header.p_type == PT_LOAD && (header.p_flags & PF_X) != 0)
		{
			theTextLow = info->dlpi_addr + header.p_vaddr;
			theTextHigh = theTextLow + header.p_memsz;
		}
	}
	return 1;
}

void onSample(int, siginfo_t*, void* context)
{
#if defined(__aarch64__)
	const pid_t self = static_cast<pid_t>(syscall(SYS_gettid));
	Thread* thread = nullptr;
	for (int i = 0; i < theThreadCount.load(std::memory_order_acquire); ++i)
		if (theThreads[i].tid.load(std::memory_order_relaxed) == self)
			thread = &theThreads[i];
	if (thread == nullptr)
		return;
	const mcontext_t& machine = static_cast<ucontext_t*>(context)->uc_mcontext;
	const int at = thread->count.fetch_add(1, std::memory_order_relaxed);
	if (at >= SAMPLES)
		return;
	uintptr_t* stack = thread->stacks[at];
	int depth = 0;
	stack[depth++] = machine.pc;
	// The caller of a function that keeps no frame of its own (memcpy, say); in one that does, an address of the function itself.
	stack[depth++] = machine.regs[30];
	uintptr_t frame = machine.regs[29];
	if (machine.pc < theTextLow || machine.pc >= theTextHigh)
	{
		frame = 0;
		int found = 0;
		for (uintptr_t slot = machine.sp; inStack(*thread, slot) && slot < machine.sp + 256 * 1024 && depth < DEPTH && found < 4; slot += 8)
		{
			const uintptr_t value = *reinterpret_cast<const uintptr_t*>(slot);
			if (!returnsIntoEngine(value))
				continue;
			stack[depth++] = value;
			++found;
			// A frame record [the caller's frame pointer, the return address] whose own return address is the engine's too.
			const uintptr_t saved = slot >= thread->stackLow + 8 ? *reinterpret_cast<const uintptr_t*>(slot - 8) : 0;
			if (saved > slot && inStack(*thread, saved) && returnsIntoEngine(reinterpret_cast<const uintptr_t*>(saved)[1]))
			{
				frame = saved;
				break;
			}
		}
	}
	while (depth < DEPTH && inStack(*thread, frame))
	{
		const uintptr_t* record = reinterpret_cast<const uintptr_t*>(frame);
		stack[depth++] = record[1];
		if (record[0] <= frame)
			break;
		frame = record[0];
	}
	while (depth < DEPTH)
		stack[depth++] = 0;
#endif
}

bool inEngine(uintptr_t address)
{
	return address >= theBase && address - theBase < 0x10000000;
}

std::string nameOf(uintptr_t address)
{
	Dl_info info = {};
	if (dladdr(reinterpret_cast<void*>(address), &info) == 0 || info.dli_fname == nullptr)
		return "?";
	const char* slash = strrchr(info.dli_fname, '/');
	std::string name = slash != nullptr ? slash + 1 : info.dli_fname;
	name += "!";
	name += info.dli_sname != nullptr ? info.dli_sname : "?";
	return name;
}

void reportThread(Thread& thread)
{
	// The samples of these 10 s stay as they are while they are read: the timer waits.
	struct itimerspec stop = {};
	struct itimerspec every;
	timer_settime(thread.timer, 0, &stop, &every);
	const int count = std::min(thread.count.load(), SAMPLES);
	std::map<std::string, int> outside;
	int outsideCount = 0;
	for (int i = 0; i < count; ++i)
	{
		const uintptr_t pc = thread.stacks[i][0];
		if (!inEngine(pc))
		{
			++outsideCount;
			++outside[nameOf(pc)];
		}
	}
	printf("Profile: %s, %d samples, %d outside the engine's library\n", thread.name, count, outsideCount);
	std::vector<std::pair<int, std::string>> others;
	for (const auto& other : outside)
		others.emplace_back(other.second, other.first);
	std::sort(others.begin(), others.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
	for (size_t i = 0; i < others.size() && i < 6; ++i)
		printf("Profile: %s outside %5d %s\n", thread.name, others[i].first, others[i].second.c_str());
	if (!theFile.empty() && count > 0)
	{
		// The stacks as offsets of the engine's library; an address outside it as 1, a leaf outside it as 2 + the number of
		// its function's name in <file>.<thread>.<n>.names (the system's names by dladdr).
		char path[512];
		snprintf(path, sizeof(path), "%s.%s.%d", theFile.c_str(), thread.name, thread.report++);
		std::map<std::string, uint32_t> numbers;
		std::string names;
		if (FILE* out = fopen(path, "wb"))
		{
			const uint32_t header[2] = { static_cast<uint32_t>(count), static_cast<uint32_t>(DEPTH) };
			fwrite(header, sizeof(header), 1, out);
			std::vector<uint32_t> stack(DEPTH);
			for (int i = 0; i < count; ++i)
			{
				for (int j = 0; j < DEPTH; ++j)
				{
					const uintptr_t address = thread.stacks[i][j];
					stack[j] = address == 0 ? 0 : inEngine(address) ? static_cast<uint32_t>(address - theBase) : 1;
				}
				if (stack[0] == 1)
				{
					const std::string name = nameOf(thread.stacks[i][0]);
					auto known = numbers.find(name);
					if (known == numbers.end())
					{
						known = numbers.emplace(name, static_cast<uint32_t>(numbers.size())).first;
						names += name + "\n";
					}
					stack[0] = 2 + known->second;
				}
				fwrite(stack.data(), sizeof(uint32_t), DEPTH, out);
			}
			fclose(out);
			const std::string namesPath = std::string(path) + ".names";
			if (FILE* list = fopen(namesPath.c_str(), "w"))
			{
				fputs(names.c_str(), list);
				fclose(list);
			}
		}
	}
	thread.count.store(0);
	timer_settime(thread.timer, 0, &every, nullptr);
}
} // namespace

void AndroidProfiler_start(const char* name)
{
	const char* file = getenv("COMMANDERS_PROFILE");
	if (file == nullptr || theThreadCount.load() >= THREADS)
		return;
	if (!theOn)
	{
		theFile = strchr(file, '/') != nullptr ? file : "";
		Dl_info self = {};
		if (dladdr(reinterpret_cast<void*>(&AndroidProfiler_start), &self) != 0)
			theBase = reinterpret_cast<uintptr_t>(self.dli_fbase);
		dl_iterate_phdr(findText, nullptr);
		struct sigaction action = {};
		action.sa_sigaction = onSample;
		action.sa_flags = SA_SIGINFO | SA_RESTART;
		sigemptyset(&action.sa_mask);
		sigaction(SIGPROF, &action, nullptr);
		theOn = true;
	}
	Thread& thread = theThreads[theThreadCount.load()];
	snprintf(thread.name, sizeof(thread.name), "%s", name);
	pthread_attr_t attributes;
	if (pthread_getattr_np(pthread_self(), &attributes) == 0)
	{
		void* low = nullptr;
		size_t size = 0;
		pthread_attr_getstack(&attributes, &low, &size);
		thread.stackLow = reinterpret_cast<uintptr_t>(low);
		thread.stackHigh = thread.stackLow + size;
		pthread_attr_destroy(&attributes);
	}
	const pid_t tid = static_cast<pid_t>(syscall(SYS_gettid));
	thread.tid.store(tid);
	theThreadCount.fetch_add(1, std::memory_order_release);
	struct sigevent event = {};
	event.sigev_notify = SIGEV_THREAD_ID;
	event.sigev_signo = SIGPROF;
	event._sigev_un._tid = tid;
	if (timer_create(CLOCK_THREAD_CPUTIME_ID, &event, &thread.timer) != 0)
		return;
	struct itimerspec every = {};
	every.it_interval.tv_nsec = 1000000;
	every.it_value.tv_nsec = 1000000;
	timer_settime(thread.timer, 0, &every, nullptr);
	printf("Profile: the thread %s, a sample each millisecond of its CPU, libcommanders.so at %p, stacks to %s\n", thread.name,
		reinterpret_cast<void*>(theBase), theFile.empty() ? "(no file)" : theFile.c_str());
}

void AndroidProfiler_report()
{
	for (int i = 0; i < theThreadCount.load(); ++i)
		reportThread(theThreads[i]);
}
