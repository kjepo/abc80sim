/*
 * Nanosecond-resolution clock, or as close as available.
 * Return a 64-bit value with an arbitrary epoch; the
 * function nstime_init() should initialize the baseline
 * so that wraparound is as unlikely as possible.
 */

#include "nstime.h"
#include "compiler.h"

#ifdef HAVE_UNISTD_H
#    include <unistd.h>
#endif

#include <SDL.h>

#ifdef _POSIX_TIMERS

#    ifdef _POSIX_MONOTONIC_CLOCK
#        define WHICHCLOCK CLOCK_MONOTONIC
#    else
#        define WHICHCLOCK CLOCK_REALTIME
#    endif

/* Baseline in ns since the epoch, so nstime() starts near 0 after init */
static uint64_t t_zero;

uint64_t nstime(void)
{
    struct timespec ts;
    clock_gettime(WHICHCLOCK, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + ts.tv_nsec - t_zero;
}

void nstime_init(void)
{
    struct timespec ts;
    clock_gettime(WHICHCLOCK, &ts);
    t_zero = (uint64_t)ts.tv_sec * UINT64_C(1000000000) + ts.tv_nsec;
}

#elif defined(__WIN32__)

static uint64_t tzero;
static HANDLE wait_timer;

static inline uint64_t fromft(FILETIME ft)
{
    ULARGE_INTEGER q;

    q.LowPart = ft.dwLowDateTime;
    q.HighPart = ft.dwHighDateTime;
    return q.QuadPart;
}
static inline FILETIME toft(uint64_t t)
{
    FILETIME ft;
    ULARGE_INTEGER q;

    q.QuadPart = t;
    ft.dwLowDateTime = q.LowPart;
    ft.dwHighDateTime = q.HighPart;
    return ft;
}

uint64_t nstime(void)
{
    FILETIME ft;
    uint64_t t;

    GetSystemTimeAsFileTime(&ft);
    t = fromft(ft);
    return (t - tzero) * UINT64_C(100);
}

void nstime_init(void)
{
    FILETIME ft;

    GetSystemTimeAsFileTime(&ft);
    tzero = fromft(ft);

    wait_timer = CreateWaitableTimer(NULL, TRUE, NULL);
}

void mynssleep(uint64_t until, uint64_t since)
{
    LARGE_INTEGER q;

    q.QuadPart = (until + 99) / UINT64_C(100);
    SetWaitableTimer(wait_timer, &q, 0, NULL, NULL, FALSE);
    WaitForSingleObject(wait_timer, (until - since + UINT64_C(1999999)) /
                                        UINT64_C(1000000));
}

#elif defined(HAVE_GETTIMEOFDAY)

/* Baseline in ns since the epoch, so nstime() starts near 0 after init */
static uint64_t t_zero;

uint64_t nstime(void)
{
    struct timeval tv;

    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * UINT64_C(1000000000) +
           tv.tv_usec * UINT64_C(1000) - t_zero;
}

void nstime_init(void)
{
    struct timeval tv;

    gettimeofday(&tv, NULL);
    t_zero = (uint64_t)tv.tv_sec * UINT64_C(1000000000) +
             tv.tv_usec * UINT64_C(1000);
}

#else
#    error "Need to implement a different fine-grained timer function here"
#endif

#if defined(WHICHCLOCK) && defined(HAVE_CLOCK_NANOSLEEP)

void mynssleep(uint64_t until, uint64_t since)
{
    (void)since;
    struct timespec req;
    uint64_t abstime = until + t_zero; /* Back to absolute ns since epoch */

    req.tv_sec = abstime / UINT64_C(1000000000);
    req.tv_nsec = abstime % UINT64_C(1000000000);

    clock_nanosleep(WHICHCLOCK, TIMER_ABSTIME, &req, NULL);
}

#elif defined(HAVE_NANOSLEEP)

void mynssleep(uint64_t until, uint64_t since)
{
    struct timespec req;

    until -= since;

    req.tv_sec = until / UINT64_C(1000000000);
    req.tv_nsec = until % UINT64_C(1000000000);

    nanosleep(&req, NULL);
}

#elif !defined(__WIN32__)

void mynssleep(uint64_t until, uint64_t since)
{
    until -= since;

    SDL_Delay((until + UINT64_C(999999)) / UINT64_C(1000000));
}

#endif
