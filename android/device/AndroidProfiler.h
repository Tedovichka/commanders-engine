// The Android app: a sampling profile of the engine's threads (AndroidProfiler.cpp), with COMMANDERS_PROFILE.
#pragma once

/// On a thread to profile (the engine's, the render thread), once: its samples start when COMMANDERS_PROFILE is set.
void AndroidProfiler_start(const char* name);
/// The hottest places of each thread since the last report, into the output, and its stacks into the profile's files.
void AndroidProfiler_report();
