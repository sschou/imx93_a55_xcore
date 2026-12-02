/**
 * @file msgq.c
 * @brief Bounded xcore message queue on top of POSIX message queues.
 */

#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <fcntl.h>
#include <mqueue.h>
#include <sys/stat.h>
#include <unistd.h>

#include "msgq.h"
#include "timeutil.h"

/*
 * Two descriptors on the same queue. O_NONBLOCK belongs to the
 * descriptor, and mq_timedreceive() does not wait on a nonblocking one,
 * so the producer (nonblocking, read-write so it can drop the oldest)
 * and the consumer (blocking, read-only) each get their own.
 */
struct msgq {
    mqd_t producer;
    mqd_t consumer;
    atomic_bool closed;
};

struct msgq *msgq_create(void)
{
    static atomic_uint counter;
    struct mq_attr attr = {
        .mq_flags = 0,
        .mq_maxmsg = MSGQ_DEPTH,
        .mq_msgsize = sizeof(struct xcore_message),
    };
    struct msgq *q = calloc(1, sizeof(*q));
    char name[64];

    if (q == NULL) {
        return NULL;
    }

    /* The pid keeps names unique between processes */
    snprintf(name, sizeof(name), "/xcore_msgq_%ld_%u", (long)getpid(), atomic_fetch_add(&counter, 1U));

    q->producer = mq_open(name, O_CREAT | O_EXCL | O_RDWR | O_NONBLOCK, 0600, &attr);
    if (q->producer == (mqd_t)-1) {
        perror("msgq: mq_open (producer)");
        goto free_queue;
    }

    q->consumer = mq_open(name, O_RDONLY);
    if (q->consumer == (mqd_t)-1) {
        perror("msgq: mq_open (consumer)");
        goto close_producer;
    }

    /* Both descriptors are open, so the name is no longer needed.
       This makes the mq private to this process*/
    mq_unlink(name);

    return q;

close_producer:
    mq_close(q->producer);
    mq_unlink(name);
free_queue:
    free(q);
    return NULL;
}


void msgq_destroy(struct msgq *q)
{
    if (q == NULL) {
        fprintf(stderr, "%s: invalid inputs\n", __func__);
        return;
    }

    mq_close(q->consumer);
    mq_close(q->producer);
    free(q);
}

int msgq_push(struct msgq *q, const struct xcore_message *msg)
{
    int ret = 0;

    if (q == NULL || msg == NULL) {
        fprintf(stderr, "%s: invalid inputs\n", __func__);
        return -1;
    }

    if (atomic_load(&q->closed)) {
        fprintf(stderr, "%s: queue already closed\n", __func__);
        return -1;
    }

    for (;;) {
        struct xcore_message oldest;

        if (mq_send(q->producer, (const char *)msg, sizeof(*msg), 0) == 0) {
            return ret;
        }

        if (errno == EINTR) {
            continue;
        }

        if (errno != EAGAIN) {
            perror("msgq: mq_send");
            return -1;
        }

        /* Full (error is EAGAIN): drop the oldest entry, then retry. */
        if (mq_receive(q->producer, (char *)&oldest, sizeof(oldest), NULL) >= 0) {
            ret = 1;
        } else if (errno != EAGAIN && errno != EINTR) {
            perror("msgq: mq_receive (drop oldest)");
            return -1;
        }
    }
}

int msgq_pop(struct msgq *q, struct xcore_message *msg, int timeout_ms)
{
    if (q == NULL || msg == NULL || timeout_ms < 0) {
        fprintf(stderr, "%s: invalid inputs\n", __func__);
        return MSGQ_ERROR;
    }

    for (;;) {
        struct timespec deadline;
        ssize_t n;

        /* mq_timedreceive() takes a deadline on the realtime clock. */
        clock_gettime(CLOCK_REALTIME, &deadline);
        timeutil_add_ms(&deadline, (unsigned int)timeout_ms);

        n = mq_timedreceive(q->consumer, (char *)msg, sizeof(*msg),
                            NULL, &deadline);
        if (n >= 0) {
            return MSGQ_OK;
        }

        if (errno == EINTR) {
            continue;
        }

        if (errno == ETIMEDOUT) {
            return atomic_load(&q->closed) ? MSGQ_CLOSED : MSGQ_TIMEOUT;
        }

        perror("msgq: mq_timedreceive");
        return MSGQ_ERROR;
    }
}

void msgq_close(struct msgq *q)
{
    if (q == NULL) {
        fprintf(stderr, "%s: invalid inputs\n", __func__);
        return;
    }

    atomic_store(&q->closed, true);
}
