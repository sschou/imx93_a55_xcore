/**
 * @file telemetry.h
 * @brief Telemetry receiving on the A55 (Linux) side.
 *
 * @details
 * Receives XCORE_MSG_TYPE_TELEMETRY messages from the M33 and processes
 * them (database update and so on) on a worker thread, so slow work
 * never delays the receive loop.
 *
 * How it works:
 *  - The xcore handler only copies each message into a queue
 *    and returns at once. When the queue is full the oldest entry is
 *    dropped.
 *  - The worker thread takes entries from the queue and processes them.
 *
 * Rules:
 *  - telemetry_start() registers the handler with xcore, so call it
 *    from the same thread that calls xcore_handle_messages(), before
 *    the receive loop starts.
 *  - The worker thread inherits the signal mask of the thread that
 *    calls telemetry_start(). Block the signals you do not want it to
 *    receive before the call.
 *  - Call telemetry_stop() before the program exits, after the receive
 *    loop has ended.
 */

#ifndef TELEMETRY_H
#define TELEMETRY_H

/**
 * @brief Start the telemetry module.
 *
 * Creates the queue, registers the handler for XCORE_MSG_TYPE_TELEMETRY
 * and starts the worker thread.
 *
 * @retval 0   Started, or it was already started.
 * @retval -1  Queue, handler registration or thread creation failed.
 */
int telemetry_start(void);

/**
 * @brief Stop the telemetry module.
 *
 * Closes the queue and waits for the worker to process the queued
 * entries and exit, which takes up to one pop timeout. The worker
 * commits the pending database rows before it exits. Safe to call if
 * the module was never started.
 */
void telemetry_stop(void);

#endif /* TELEMETRY_H */
