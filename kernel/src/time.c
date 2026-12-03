#include "time.h"
#include <stdint.h>
#include "kernel.h"
#include "serial_logging.h"
#include "signals.h"
#include "smp_core.h"
#include "scheduler.h"   // mp_inScheduler — nap's one refusal
#include "wait_if.h"     // wait and waitTicks give back the caller's interrupt state

extern int kTimeZoneOffsetMinutes;
extern volatile uint64_t kTicksSinceStart;
extern uint64_t kTicksPerSecond;
// Is there a scheduler that can wake a parked thread? nap() asks before
// parking, because before SMP init there is nothing to wake it back up.
// This and NOT the per-core mp_schedulerEnabled — see nap().
extern bool kSMPInitDone;

const int _ytab[2][12] = {
  {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31},
  {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
};
long _dstbias = 0;                  // Offset for Daylight Saving Time

#define YEAR0                   1900
#define EPOCH_YR                1970
#define SECS_DAY                (24L * 60L * 60L)
#define LEAPYEAR(year)          (!((year) % 4) && (((year) % 100) || !((year) % 400)))
#define YEARSIZE(year)          (LEAPYEAR(year) ? 366 : 365)
#define FIRSTSUNDAY(timp)       (((timp)->tm_yday - (timp)->tm_wday + 420) % 7)
#define FIRSTDAYOF(timp)        (((timp)->tm_wday - (timp)->tm_yday + 420) % 7)

#define TIME_MAX                2147483647L


//credit: myos
time_t mktime(struct tm *tmbuf) {
  long day, year;
  int tm_year;
  int yday, month;
  /*unsigned*/ long seconds;
  int overflow;
  long dst;

  tmbuf->tm_min += tmbuf->tm_sec / 60;
  tmbuf->tm_sec %= 60;
  if (tmbuf->tm_sec < 0) {
    tmbuf->tm_sec += 60;
    tmbuf->tm_min--;
  }
  tmbuf->tm_hour += tmbuf->tm_min / 60;
  tmbuf->tm_min = tmbuf->tm_min % 60;
  if (tmbuf->tm_min < 0) {
    tmbuf->tm_min += 60;
    tmbuf->tm_hour--;
  }
  day = tmbuf->tm_hour / 24;
  tmbuf->tm_hour= tmbuf->tm_hour % 24;
  if (tmbuf->tm_hour < 0) {
    tmbuf->tm_hour += 24;
    day--;
  }
  tmbuf->tm_year += tmbuf->tm_mon / 12;
  tmbuf->tm_mon %= 12;
  if (tmbuf->tm_mon < 0) {
    tmbuf->tm_mon += 12;
    tmbuf->tm_year--;
  }
  day += (tmbuf->tm_mday - 1);
  while (day < 0) {
    if(--tmbuf->tm_mon < 0) {
      tmbuf->tm_year--;
      tmbuf->tm_mon = 11;
    }
    day += _ytab[LEAPYEAR(YEAR0 + tmbuf->tm_year)][tmbuf->tm_mon];
  }
  while (day >= _ytab[LEAPYEAR(YEAR0 + tmbuf->tm_year)][tmbuf->tm_mon]) {
    day -= _ytab[LEAPYEAR(YEAR0 + tmbuf->tm_year)][tmbuf->tm_mon];
    if (++(tmbuf->tm_mon) == 12) {
      tmbuf->tm_mon = 0;
      tmbuf->tm_year++;
    }
  }
  tmbuf->tm_mday = day + 1;
  year = EPOCH_YR;
  if (tmbuf->tm_year < year - YEAR0) return (time_t) -999;
  seconds = 0;
  day = 0;                      // Means days since day 0 now
  overflow = 0;

  // Assume that when day becomes negative, there will certainly
  // be overflow on seconds.
  // The check for overflow needs not to be done for leapyears
  // divisible by 400.
  // The code only works when year (1970) is not a leapyear.
  tm_year = tmbuf->tm_year + YEAR0;

  if (TIME_MAX / 365 < tm_year - year) overflow=1;
  day = (tm_year - year) * 365;
  if (TIME_MAX - day < (tm_year - year) / 4 + 1) overflow|=2;
  day += (tm_year - year) / 4 + ((tm_year % 4) && tm_year % 4 < year % 4);
  day -= (tm_year - year) / 100 + ((tm_year % 100) && tm_year % 100 < year % 100);
  day += (tm_year - year) / 400 + ((tm_year % 400) && tm_year % 400 < year % 400);

  yday = month = 0;
  while (month < tmbuf->tm_mon) {
    yday += _ytab[LEAPYEAR(tm_year)][month];
    month++;
  }
  yday += (tmbuf->tm_mday - 1);
  if (day + yday < 0) overflow|=4;
  day += yday;

  tmbuf->tm_yday = yday;
  tmbuf->tm_wday = (day + 4) % 7;               // Day 0 was thursday (4)

  seconds = ((tmbuf->tm_hour * 60L) + tmbuf->tm_min) * 60L + tmbuf->tm_sec;

  if ((TIME_MAX - seconds) / SECS_DAY < day) overflow|=8;
  seconds += day * SECS_DAY;

  // mktime receives local civil time, so remove the east-positive offset to
  // obtain UTC. The kernel owns standard time only; _dstbias is separate.
  long zone_seconds = (long)kTimeZoneOffsetMinutes * 60;
  if (((zone_seconds < 0) && (TIME_MAX + zone_seconds < seconds)) ||
      ((zone_seconds > 0) && (seconds < zone_seconds))) {
          overflow|=16;
  }
  seconds -= zone_seconds;

  if (tmbuf->tm_isdst) {
    dst = _dstbias;
  } else {
    dst = 0;
  }

  if (dst > seconds) overflow|=32;        // dst is always non-negative
  seconds -= dst;

  if (overflow) return (time_t) overflow-2;

  if ((time_t) seconds != seconds) return (time_t) -1;
  return (time_t) seconds;
}

//credit: chatgpt
time_t mktime_simple(const struct tm *time) {
    const int days_per_month[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    time_t epoch = 0;

    // Years since 1970
    for (int year = EPOCH_YR; year < time->tm_year + 1900; year++) {
        epoch += 365 * 24 * 3600; // Add days for each year
        if ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) { // Leap year
            epoch += 24 * 3600; // Add a day for leap year
        }
    }

    // Months of the current year
    for (int month = 0; month < time->tm_mon; month++) {
        epoch += days_per_month[month] * 24 * 3600;
        if (month == 1 && (((time->tm_year + 1900) % 4 == 0 && (time->tm_year + 1900) % 100 != 0) || (time->tm_year + 1900) % 400 == 0)) {
            epoch += 24 * 3600; // Add a day for February in leap year
        }
    }

    // Days, hours, minutes, and seconds
    epoch += (time->tm_mday - 1) * 24 * 3600;
    epoch += time->tm_hour * 3600;
    epoch += time->tm_min * 60;
    epoch += time->tm_sec;

    return epoch;
}

struct tm *gmtime(const time_t *timer, struct tm *tmbuf) {
  time_t time = *timer;
  long dayclock, dayno;
  int year = EPOCH_YR;

  // C division truncates toward zero, but calendar days must floor: -1 is
  // the final second of 1969, not a negative clock on the first day of 1970.
  // Keeping dayno signed also prevents a west-of-UTC adjustment near epoch 0
  // from becoming an enormous unsigned year walk.
  dayclock = time % SECS_DAY;
  dayno = time / SECS_DAY;
  if (dayclock < 0) {
    dayclock += SECS_DAY;
    dayno--;
  }

  tmbuf->tm_sec = dayclock % 60;
  tmbuf->tm_min = (dayclock % 3600) / 60;
  tmbuf->tm_hour = dayclock / 3600;
  tmbuf->tm_wday = (dayno + 4) % 7; // Day 0 was a thursday
  if (tmbuf->tm_wday < 0)
    tmbuf->tm_wday += 7;
  while (dayno < 0) {
    year--;
    dayno += YEARSIZE(year);
  }
  while (dayno >= YEARSIZE(year)) {
    dayno -= YEARSIZE(year);
    year++;
  }
  tmbuf->tm_year = year - YEAR0;
  tmbuf->tm_yday = dayno;
  tmbuf->tm_mon = 0;
  while (dayno >= _ytab[LEAPYEAR(year)][tmbuf->tm_mon]) {
    dayno -= _ytab[LEAPYEAR(year)][tmbuf->tm_mon];
    tmbuf->tm_mon++;
  }
  tmbuf->tm_mday = dayno + 1;
  tmbuf->tm_isdst = 0;
  return tmbuf;
}

struct tm *localtime(const time_t *timer) {
  time_t t;
  struct tm tmbuf;
  
  t = *timer + ((time_t)kTimeZoneOffsetMinutes * 60);
  return gmtime(&t, &tmbuf);
}

struct tm *localtime_r(const time_t *timer, struct tm *tmbuf) {
  time_t t;

  t = *timer + ((time_t)kTimeZoneOffsetMinutes * 60);
  return gmtime(&t, tmbuf);
}


void kwait(uint64_t msToWait)
{
    uint64_t endTicks = kTicksSinceStart + (msToWait * kTicksPerSecond) / 1000;
    while (kTicksSinceStart < endTicks)
    {
        __asm__ volatile ("pause\n");
    }
}

void __attribute__((noinline))waitTicks(int TicksToWait)
{
    // Interrupts ON for the wait, and the caller's state back after it
    // (wait_if.h). On while waiting: on the BSP it is THIS core's own timer
    // ISR that advances kTicksSinceStart, so with interrupts masked the loop
    // below would never make progress. Back after: a caller that had them off
    // (a syscall body, call_in_kernel_context's I/O) gets them off again.
    uint64_t flags = wait_if_enter(__builtin_return_address(0));
    __asm__ volatile("sti" ::: "memory");
    if (TicksToWait>5000)
        printd(DEBUG_EXCEPTIONS,"waitTicks: Excessive ticks value %u\n",TicksToWait);

    // Wait by watching the GLOBAL tick counter instead of counting hlt wake-ups.
    // The old loop did `sti; hlt; TicksToWait--`, assuming every wake-up was a
    // local APIC timer tick. That assumption breaks on any core whose timer is
    // masked (an AP parked under BSP-only scheduling): its hlt never wakes on a
    // tick, so the wait would hang, or limp forward one stray IPI at a time.
    // kTicksSinceStart is advanced by the BSP timer and is global, so spinning
    // on it is correct on every core -- the same approach kwait() already uses.
    if (TicksToWait > 0)
    {
        uint64_t target = kTicksSinceStart + (uint64_t)TicksToWait;
        while (kTicksSinceStart < target)
            __asm__ volatile ("pause\n");
    }
    wait_if_leave(flags);
}

// waitTicks in milliseconds, a tick at least; interrupts as waitTicks has
// them.
void wait(uint64_t msToWait)
{
	uint64_t ticksToWait = msToWait/MS_PER_TICK;
	//CLR 12/03/2024: Added in case request is to wait less than MS_PER_TICK
	if (ticksToWait==0)
		ticksToWait=1;
    waitTicks(ticksToWait);
}

// SLEEP for a while — as opposed to wait(), which SPINS for a while.
//
// waitTicks() burns a core on `pause` until the global tick counter arrives.
// That is the only thing possible before there is a scheduler (early driver
// init has no thread to park), and it cost nothing for years because
// everything using it ran when nothing else wanted the core. It stopped
// costing nothing the moment a caller ran beside userland: the LATE test
// phase held a core at 100% for half a minute while a person was using the
// machine, which is how this came to be written (Chris spotted it on the
// first boot: "latetests spins @ 100% usage for the entire 32 seconds").
//
// nap() parks instead, the way kworker and the pipe backstop already do: the
// thread leaves the run queue and the scheduler wakes it at the tick asked
// for. The polling CADENCE is identical — a caller looping on nap(10) rechecks
// every tick exactly as it did — so this is the same logic without the burn.
//
// IT FALLS BACK TO THE SPIN when this core has no scheduler yet, so it is
// safe anywhere wait() was. It is NOT safe in two places wait() tolerates:
// holding a spinlock, or in interrupt context. Parking there is a deadlock,
// not a delay. Interrupts off on the way in is NOT one of them: a syscall
// body runs with them off, head and tail (wait_if.h), and its nap parks like
// any other, coming back with them off.
void nap(uint64_t msToSleep)
{
	// WHO AM I? — one GS-relative load (current_thread), which names the
	// thread executing it wherever it is resumed. Two loads (the CPU's
	// storage, then its currentThread) can be split by a preemption that
	// resumes this thread on a DIFFERENT core, after which the stale storage
	// names whoever is running on the old one: we would put an unrelated
	// thread to sleep and return without sleeping ourselves. SIGSLEEP targets
	// a specific thread and is correct wherever that thread later runs.
	// (Codex, PR #42.)
	thread_t *self = try_get_core_local_storage() != NULL ? current_thread() : NULL;

	// IN A SCHEDULER PASS there is nobody to park into: the pass is what
	// would do it. Spin instead, and say so: the caller wants wait(). (A
	// held spinlock cannot be seen from here; the header's warning stands.)
	// Read with interrupts held off, so the flag is this CPU's own: a move
	// between reading the CPU and its flag would ask another CPU.
	uint64_t irq;
	__asm__ volatile("pushfq\n\tpop %0\n\tcli" : "=r"(irq) :: "memory");
	bool in_pass = self != NULL && mp_inScheduler[current_cpu()];
	__asm__ volatile("push %0\n\tpopfq" :: "r"(irq) : "memory", "cc");
	if (in_pass)
	{
		printd(DEBUG_SYSTEM, "nap: called inside a scheduler pass — spinning instead of "
		                     "parking; the caller wants wait().\n");
		wait(msToSleep);
		return;
	}

	// CAN ANYTHING WAKE ME? kSMPInitDone, and NOT mp_schedulerEnabled — which
	// looks like the readiness flag and is not one. scheduler.c says so where
	// it recruits parked APs: "under tickless the enable ISR leaves AP timers
	// masked and never sets that flag... kSMPInitDone (checked above) is the
	// real readiness gate." So an unpinned thread dispatched onto a recruited
	// tickless AP would have found this false and taken the spin — on exactly
	// the cores that do not preempt a compute-bound tenant, which is the
	// worst possible place to spin and the behaviour this function exists to
	// remove. (Codex, PR #42.)
	if (self == NULL || self == NO_THREAD || !kSMPInitDone)
	{
		wait(msToSleep);
		return;
	}

	uint64_t ticks = msToSleep / MS_PER_TICK;
	if (ticks == 0)
		ticks = 1;
	signal_raise(SIGSLEEP, kTicksSinceStart + ticks, self);
}

// TZ counts offsets WEST of UTC (V7's little prank: Eastern is 5, India is
// -5:30), so the east-positive minute result negates what the string says.
// The zone NAME is skipped, not checked — the offset is the only thing the
// kernel needs from it; the name and the DST rule after the offset are
// libos64's business.
void time_set_zone(const char *tz)
{
	kTimeZoneOffsetMinutes = 0;
	if (tz == NULL || tz[0] == '\0')
		return;

	const char *p = tz;
	while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))
		p++;
	int sign = 1;
	if (*p == '+')
		p++;
	else if (*p == '-') {
		sign = -1;
		p++;
	}
	if (*p >= '0' && *p <= '9') {
		int hours = 0;
		while (*p >= '0' && *p <= '9') {
			hours = hours * 10 + (*p++ - '0');
			if (hours > 24)
				return;
		}

		int minutes = 0;
		if (*p == ':') {
			p++;
			if (*p < '0' || *p > '9')
				return;
			while (*p >= '0' && *p <= '9') {
				minutes = minutes * 10 + (*p++ - '0');
				if (minutes > 59)
					return;
			}
		}

		kTimeZoneOffsetMinutes = -sign * (hours * 60 + minutes);
	}
}
