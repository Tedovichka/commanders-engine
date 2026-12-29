// The Android app: sys/timeb.h, which bionic no longer has, for the code of the game that includes it (FTP.cpp).
#pragma once

#include <sys/time.h>
#include <time.h>

struct timeb
{
	time_t time;
	unsigned short millitm;
	short timezone;
	short dstflag;
};

static inline int ftime(struct timeb* now)
{
	struct timeval tv;
	gettimeofday(&tv, 0);
	now->time = tv.tv_sec;
	now->millitm = (unsigned short)(tv.tv_usec / 1000);
	now->timezone = 0;
	now->dstflag = 0;
	return 0;
}
