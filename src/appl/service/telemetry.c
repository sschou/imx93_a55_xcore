/**
 * @file telemetry.c
 * @brief Telemetry receiving. Queues the messages from the M33 and processes them on a worker thread.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <pthread.h>

#include "msgq.h"
#include "telemetry.h"
#include "telemetry_db.h"
#include "timeutil.h"
#include "xcore.h"

/* Worker wake-up interval. It is also how fast it notices shutdown. */
#define TELEMETRY_POP_TIMEOUT_MS   500

/* Pause after a queue error, so a persistent error does not spin. */
#define TELEMETRY_RETRY_DELAY_MS   1000

static struct msgq *tl_queue;
static pthread_t tl_worker;
static bool tl_started;

static void on_telemetry(const struct xcore_message *msg)
{
    if (msgq_push(tl_queue, msg) < 0) {
        fprintf(stderr, "telemetry: could not queue message\n");
    }
}

/* Decode the payload and store it. Drops are logged by the store. */
static void process_telemetry(const struct xcore_message *msg)
{
    (void)telemetry_db_put(msg);
}

static void *telemetry_worker(void *arg)
{
    struct xcore_message msg;

    (void)arg;

    /* The database connection belongs to this thread only. A failed
     * open is retried by the store on the next message. */
    (void)telemetry_db_open();

    for (;;) {
        int ret = msgq_pop(tl_queue, &msg, TELEMETRY_POP_TIMEOUT_MS);

        if (ret == MSGQ_OK) {
            process_telemetry(&msg);
        } else if (ret == MSGQ_ERROR) {
            /* Telemetry is not critical: log, wait, and try again. */
            fprintf(stderr, "telemetry: queue error, retrying\n");
            timeutil_sleep_ms(TELEMETRY_RETRY_DELAY_MS);
        } else if (ret != MSGQ_TIMEOUT) {
            break; /* MSGQ_CLOSED */
        }

        /* Also runs on timeouts, so pending rows are committed even
         * when no new message arrives. */
        telemetry_db_tick();
    }

    telemetry_db_close(); /* commits pending rows */

    return NULL;
}

int telemetry_start(void)
{
    int ret;

    if (tl_started) {
        return 0;
    }

    tl_queue = msgq_create();
    if (tl_queue == NULL) {
        fprintf(stderr, "telemetry: queue creation failed\n");
        return -1;
    }

    if (xcore_register_recv_callback(XCORE_MSG_TYPE_TELEMETRY, on_telemetry) != XCORE_OK) {
        fprintf(stderr, "telemetry: handler registration failed\n");
        goto destroy_queue;
    }

    ret = pthread_create(&tl_worker, NULL, telemetry_worker, NULL);
    if (ret != 0) {
        fprintf(stderr, "telemetry: worker creation failed: %s\n", strerror(ret));
        goto destroy_queue;
    }

    tl_started = true;
    return 0;

destroy_queue:
    msgq_destroy(tl_queue);
    tl_queue = NULL;
    return -1;
}

void telemetry_stop(void)
{
    if (!tl_started) {
        return;
    }

    msgq_close(tl_queue);
    pthread_join(tl_worker, NULL);

    msgq_destroy(tl_queue);
    tl_queue = NULL;
    tl_started = false;
}
