/**
 * @file timeutil.h
 * @brief Time helpers shared by all layers.
 *
 * @details
 * Small wrappers around clock_gettime() and nanosleep(), so the
 * millisecond and nanosecond arithmetic exists in one place. The clock
 * is always chosen by the caller: use CLOCK_MONOTONIC for intervals and
 * timestamps, and CLOCK_REALTIME only where the wall clock or an API
 * such as mq_timedreceive() requires it.
 */

#ifndef TIMEUTIL_H
#define TIMEUTIL_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

/**
 * @brief Read a clock in milliseconds.
 *
 * @param clock  Clock to read, for example CLOCK_MONOTONIC.
 *
 * @return Time in milliseconds, or 0 if the clock cannot be read.
 */
uint64_t timeutil_now_ms(clockid_t clock);

/**
 * @brief Add milliseconds to a time.
 *
 * Keeps tv_nsec in the range 0 to 999999999.
 *
 * @param[in,out] ts  Time to change. Must be a normalized timespec.
 * @param         ms  Milliseconds to add.
 */
void timeutil_add_ms(struct timespec *ts, unsigned int ms);

/**
 * @brief Compare two times.
 *
 * @param a  First time.
 * @param b  Second time.
 *
 * @return true if @p a is earlier than @p b, otherwise false.
 */
bool timeutil_before(const struct timespec *a, const struct timespec *b);

/**
 * @brief Sleep for a number of milliseconds.
 *
 * It can return early if a signal interrupts it.
 *
 * @param ms  Time to sleep in milliseconds.
 */
void timeutil_sleep_ms(unsigned int ms);

#endif /* TIMEUTIL_H */
