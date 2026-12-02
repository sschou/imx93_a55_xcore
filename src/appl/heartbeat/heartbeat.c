/**
 * @file heartbeat.c
 * @brief Heartbeat program. Sends one heartbeat to the M33 per period, with the Linux epoch time as payload.
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <pthread.h>
#include <unistd.h>

#include "stopsig.h"
#include "timeutil.h"
#include "xcore.h"

#ifndef HEARTBEAT_PERIOD_MS
#define HEARTBEAT_PERIOD_MS 1000U
#endif

#ifndef HEARTBEAT_RPMSG_SRC_ADDR
#define HEARTBEAT_RPMSG_SRC_ADDR XCORE_ADDR_ANY
#endif

/* Must match the M33 firmware. Override with -D at build time. */
#ifndef HEARTBEAT_RPMSG_DST_ADDR
#define HEARTBEAT_RPMSG_DST_ADDR 0x410U
#endif

static pthread_t hb_thread;
static bool hb_started;

/* Wakes the thread for shutdown  */
static pthread_mutex_t hb_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hb_cond;

/* Send one heartbeat. The payload is a 64-bit epoch time */
static int heartbeat_send(void)
{
    uint8_t payload[XCORE_MAX_PAYLOAD_SIZE];
    uint64_t epoch = (uint64_t)time(NULL);

    payload[0] = (uint8_t)((epoch >> 56) & 0xFF);
    payload[1] = (uint8_t)((epoch >> 48) & 0xFF);
    payload[2] = (uint8_t)((epoch >> 40) & 0xFF);
    payload[3] = (uint8_t)((epoch >> 32) & 0xFF);
    payload[4] = (uint8_t)((epoch >> 24) & 0xFF);
    payload[5] = (uint8_t)((epoch >> 16) & 0xFF);
    payload[6] = (uint8_t)((epoch >> 8) & 0xFF);
    payload[7] = (uint8_t)(epoch & 0xFF);

    return xcore_send(XCORE_MSG_TYPE_HEARTBEAT, payload, sizeof(payload));
}

/* Returns 0 to keep running, -1 if the link is broken. */
static int heartbeat_tick(void)
{
    int ret = heartbeat_send();

    if (ret == XCORE_OK) {
        return 0;
    }

    if (ret == XCORE_ERR_BUSY) {
        /* M33 tolerates a few missed ticks. */
        fprintf(stderr, "%s: TX busy, tick missed\n", __func__);
        return 0;
    }

    fprintf(stderr, "%s: tick send failed: %d\n", __func__, ret);
    return -1;
}

/*
 * Heartbeat thread. It sends one heartbeat per period, scheduled from
 * the previous deadline so the interval does not drift.
 */
static void *heartbeat_thread(void *arg)
{
    struct timespec next;

    (void)arg;

    clock_gettime(CLOCK_MONOTONIC, &next); /* the first beat goes at once */

    while (1) {
        struct timespec now;
        int rc = 0;

        pthread_mutex_lock(&hb_lock);

        /* rc is 0 after a wake-up, ETIMEDOUT at the deadline. */
        while (rc == 0) {
            rc = pthread_cond_timedwait(&hb_cond, &hb_lock, &next);
        }

        pthread_mutex_unlock(&hb_lock);

        if (rc != ETIMEDOUT) {
            /* The wait itself failed, so the beat cannot be scheduled. */
            fprintf(stderr, "heartbeat wait failed: %s\n", strerror(rc));
            goto fail;
        }

        if (heartbeat_tick() < 0) {
            goto fail;
        }

        timeutil_add_ms(&next, HEARTBEAT_PERIOD_MS);

        clock_gettime(CLOCK_MONOTONIC, &now);
        if (timeutil_before(&next, &now)) {
            /* The thread was stalled for a whole period: do not burst. */
            next = now;
            timeutil_add_ms(&next, HEARTBEAT_PERIOD_MS);
        }
    }

    return NULL;

fail:
    /* The heartbeat can no longer be sent. */
    while(1) {
        fprintf(stderr, "xcore: Wait for system resets\n");
        pause();
    }
    return NULL;
}

int heartbeat_start(void)
{
    pthread_condattr_t attr;
    int ret;

    if (hb_started) {
        return 0;
    }

    /* The deadline is on the monotonic clock. */
    ret = pthread_condattr_init(&attr);
    if (ret != 0) {
        fprintf(stderr, "%s: init thread cond attr failed: %s\n", __func__, strerror(ret));
        return -1;
    }

    ret = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (ret == 0) {
        ret = pthread_cond_init(&hb_cond, &attr);
    }

    pthread_condattr_destroy(&attr);

    if (ret != 0) {
        fprintf(stderr, "%s: init thread condition failed: %s\n", __func__, strerror(ret));
        return -1;
    }

    ret = pthread_create(&hb_thread, NULL, heartbeat_thread, NULL);
    if (ret != 0) {
        fprintf(stderr, "%s: heartbeat thread create failed: %s\n", __func__, strerror(ret));
        goto destroy_cond;
    }

    hb_started = true;
    return 0;

destroy_cond:
    pthread_cond_destroy(&hb_cond);
    return -1;
}


int main(void)
{
    const struct xcore_endpoint_config config = {
        .ctrl_path = NULL,
        .name = RPMSG_NAME,
        .src = HEARTBEAT_RPMSG_SRC_ADDR,
        .dst = HEARTBEAT_RPMSG_DST_ADDR,
    };
    sigset_t sig_org;
    int exit_code = 1;
    int ret;

    if (stopsig_install() < 0) {
        fprintf(stderr, "Install custom signals failed\n");
        return 1;
    }

    if (xcore_init(&config) != XCORE_OK) {
        fprintf(stderr, "xcore initialization failed\n");
        return 1;
    }

    /* The thread must not receive the stop signals: main handles them. */
    stopsig_block(&sig_org);
    ret = heartbeat_start();
    stopsig_restore(&sig_org);

    if (ret != 0) {
        fprintf(stderr, "heartbeat start failed\n");
        goto cleanup;
    }

    exit_code = 0;

    /* Nothing else to do. A signal interrupts the sleep. */
    while (!stopsig_requested()) {
        sleep(1);
    }

cleanup:
    xcore_close();

    return exit_code;
}
