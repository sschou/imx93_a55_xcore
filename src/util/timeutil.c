/**
 * @file timeutil.c
 * @brief Time helpers shared by all layers.
 */

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "timeutil.h"

#define MS_PER_SEC   1000U
#define NS_PER_MS    1000000L
#define NS_PER_SEC   1000000000L

uint64_t timeutil_now_ms(clockid_t clock)
{
    struct timespec ts;

    if (clock_gettime(clock, &ts) != 0) {
        return 0;
    }

    return (uint64_t)ts.tv_sec * MS_PER_SEC +
           (uint64_t)ts.tv_nsec / (uint64_t)NS_PER_MS;
}

void timeutil_add_ms(struct timespec *ts, unsigned int ms)
{
    ts->tv_sec += ms / MS_PER_SEC;
    ts->tv_nsec += (long)(ms % MS_PER_SEC) * NS_PER_MS;

    if (ts->tv_nsec >= NS_PER_SEC) {
        ts->tv_sec++;
        ts->tv_nsec -= NS_PER_SEC;
    }
}

bool timeutil_before(const struct timespec *a, const struct timespec *b)
{
    return (a->tv_sec < b->tv_sec) ||
           (a->tv_sec == b->tv_sec && a->tv_nsec < b->tv_nsec);
}

void timeutil_sleep_ms(unsigned int ms)
{
    struct timespec ts = {
        .tv_sec = ms / MS_PER_SEC,
        .tv_nsec = (long)(ms % MS_PER_SEC) * NS_PER_MS,
    };

    nanosleep(&ts, NULL);
}
