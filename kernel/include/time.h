// time.h
#ifndef TIME_H
#define TIME_H

#include <stdint.h>

typedef long time_t;

struct tm {
    // Seconds [0,60]
	int tm_sec;
    // Minutes [0,59]
	int tm_min;
    // Hours [0,23]
	int tm_hour;
	// Day of the month [1,31]
    int tm_mday; 
	// Months since January [0,11]
	int tm_mon;   
    //Number of years since 1900
	int tm_year;
    //Days since Sunday [0,6]
	int tm_wday;
    // Days since January 1 [0,365]
	int tm_yday;
    // Daylight Saving Time flag
	int tm_isdst;
    // Seconds east of UTC
	long __tm_gmtoff;
};

time_t mktime(struct tm *tmbuf);
time_t mktime_simple(const struct tm *time);
struct tm *gmtime(const time_t *timer, struct tm *tmbuf);
struct tm *localtime_r(const time_t *timer, struct tm *tmbuf);
// Set the kernel's standard-time offset (kTimeZoneOffsetMinutes, minutes EAST
// of UTC) from a classic TZ string — EST5EDT, IST-5:30 — or to GMT for
// NULL/empty or an invalid offset. Only the standard offset is taken: DST is
// legislation, and legislation lives in libos64's calendar. Called for the
// cmdline's TZ= at init and again with whatever zone bootenv.conf settles
// (bootenv.c).
void time_set_zone(const char *tz);
// kwait spins on the tick with interrupts as the caller has them.
void kwait(uint64_t msToWait);
// wait() and waitTicks() SPIN with interrupts on and give back the caller's
// state (wait_if.h); nap() SLEEPS (parks the thread), and comes back the
// same way. Prefer nap() anywhere a scheduler exists and no spinlock is held
// — see its comment in time.c.
void wait(uint64_t msToWait);
void nap(uint64_t msToSleep);
void __attribute__((noinline))waitTicks(int TicksToWait);

#endif // TIME_H
