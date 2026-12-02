/**
 * @file crash_report.h
 * @brief Crash report handling.
 *
 * @details
 * Handles XCORE_MSG_TYPE_REPORT_CRASH from the M33. The message carries
 * the epoch of the last heartbeat the M33 received before it reset the
 * board.
 */

#ifndef CRASH_REPORT_H
#define CRASH_REPORT_H

/**
 * @brief Register the crash report handler with xcore.
 *
 * Call it before sending XCORE_MSG_TYPE_SERVICE_READY, because the M33
 * sends the crash report as the reply to it.
 *
 * @retval 0   Handler registered.
 * @retval -1  Registration failed.
 */
int crash_report_init(void);

#endif /* CRASH_REPORT_H */
