// The Android app: what the engine has on the desktop that the app has not. The replays are simulated in worker processes
// of the engine's program on the desktop (-simReplay); the app starts no such processes, so none ever runs.
#include "PreRTS.h"

#include "Common/WorkerProcess.h"

WorkerProcess::WorkerProcess()
	: m_processHandle(nullptr), m_readHandle(nullptr), m_jobHandle(nullptr), m_exitcode(0), m_isDone(false)
{
}

bool WorkerProcess::startProcess(UnicodeString)
{
	m_isDone = true;
	m_exitcode = 1;
	return false;
}

void WorkerProcess::update() {}
bool WorkerProcess::isRunning() const { return false; }
bool WorkerProcess::isDone() const { return m_isDone; }
DWORD WorkerProcess::getExitCode() const { return m_exitcode; }
AsciiString WorkerProcess::getStdOutput() const { return m_stdOutput; }
void WorkerProcess::kill() {}
bool WorkerProcess::fetchStdOutput() { return true; }
