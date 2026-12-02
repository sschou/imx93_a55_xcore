/**
 * @file msgq.h
 * @brief Bounded queue of xcore messages between a producer and a worker.
 *
 * @details
 * The producer must never block (the xcore callback) and the worker may
 * block (for example a database update). Built on POSIX message queues
 * (mqueue.h).
 *
 *  - The kernel needs CONFIG_POSIX_MQUEUE. On glibc older than 2.34
 *    link with -lrt.
 *  - The queue is removed from the system namespace right after it is
 *    created, so nothing is left behind if the process crashes.
 */

#ifndef MSGQ_H
#define MSGQ_H

#include "xcore.h"

#ifndef MSGQ_DEPTH
#define MSGQ_DEPTH 10U
#endif

#define MSGQ_OK        0
#define MSGQ_TIMEOUT   1
#define MSGQ_CLOSED    2   /* closed and drained */
#define MSGQ_ERROR     3

struct msgq;

/**
 * @brief Create a queue.
 *
 * The queue holds MSGQ_DEPTH messages of struct xcore_message. Its name
 * is removed from the system right after creation, so the queue is
 * private to this process.
 *
 * @return The new queue, or NULL on failure. The reason is printed.
 */
struct msgq *msgq_create(void);

/**
 * @brief Destroy a queue.
 *
 * Do not call it while another thread still uses the queue.
 *
 * @param q  Queue to destroy. NULL is allowed and does nothing.
 */
void msgq_destroy(struct msgq *q);

/**
 * @brief Add a message to the queue without waiting.
 *
 * The message is copied. If the queue is full, the oldest entry is
 * dropped to make room. Only one producer thread may call it.
 *
 * @param q    Queue. Must not be NULL.
 * @param msg  Message to copy into the queue. Must not be NULL.
 *
 * @retval 0   Message was queued.
 * @retval 1   Message was queued, and the oldest entry was dropped.
 * @retval -1  Invalid argument, the queue is closed, or a queue error.
 */
int msgq_push(struct msgq *q, const struct xcore_message *msg);

/**
 * @brief Wait for a message.
 *
 * msgq_close() does not interrupt a wait in progress, so a consumer
 * notices it after at most one timeout. Use a timeout of a few hundred
 * milliseconds in a worker loop. The deadline is against the realtime
 * clock, so a clock step (NTP, RTC update) can shorten or lengthen one
 * wait. That only changes when the worker wakes.
 *
 * @param[in]  q           Queue. Must not be NULL.
 * @param[out] msg         Receives the message. Must not be NULL.
 * @param      timeout_ms  Maximum wait in milliseconds, must be >= 0.
 *
 * @retval MSGQ_OK       A message was received.
 * @retval MSGQ_TIMEOUT  No message arrived in time.
 * @retval MSGQ_CLOSED   The queue is closed and empty.
 * @retval MSGQ_ERROR    Invalid argument or a queue error.
 */
int msgq_pop(struct msgq *q, struct xcore_message *msg, int timeout_ms);

/**
 * @brief Reject further pushes.
 *
 * Entries that are already queued can still be popped.
 *
 * @param q  Queue. NULL is allowed and does nothing.
 */
void msgq_close(struct msgq *q);

#endif /* MSGQ_H */
