/* The Android app: what the GameSpy SDK of its Linux takes from glibc that bionic has not, for its build only
   (android/CMakeLists.txt). Its threads are never cancelled here: the menus of GameSpy find no service under the shell. */
#pragma once

#include <pthread.h>

static inline int pthread_cancel(pthread_t thread)
{
	(void)thread;
	return 0;
}
