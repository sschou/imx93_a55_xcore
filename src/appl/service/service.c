/**
 * @file service.c
 * @brief Service program. Receives telemetry and other messages from the M33. It is not mission critical.
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#include <poll.h>

#include "crash_report.h"
#include "stopsig.h"
#include "telemetry.h"
#include "xcore.h"

/*
 * Service program: telemetry or possible other communication types from the M33
 * It is not mission critical. If it fails or exits, systemd or other script restarts it,
 * and a few data samples/messages are lost at most.
 */

#ifndef SERVICE_RPMSG_SRC_ADDR
#define SERVICE_RPMSG_SRC_ADDR XCORE_ADDR_ANY
#endif

/* Must match the M33 firmware. Override with -D at build time. */
#ifndef SERVICE_RPMSG_DST_ADDR
#define SERVICE_RPMSG_DST_ADDR 0x420U
#endif

/* Upper bound for one poll() wait. It also bounds the shutdown delay. */
#define LOOP_MAX_WAIT_MS        500

/*
 * Receive handlers run inside xcore_handle_messages() on the main
 * thread. They must return quickly and must not block. Hand slow work
 * to a worker through a queue.
 */

/* Returns 0 on a requested stop, -1 on an error. */
static int receive_loop(void)
{
    while (!stopsig_requested()) {
        struct pollfd pfd = {
            .fd = xcore_get_fd(),
            .events = POLLIN,
            .revents = 0,
        };
        int ready = poll(&pfd, 1, LOOP_MAX_WAIT_MS);

        if (ready < 0) {
            if (errno == EINTR) {
                continue; /* a signal arrived, the loop condition checks it */
            }

            perror("poll");
            return -1;
        }

        if (ready == 0) {
            continue;
        }

        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fprintf(stderr, "RPMsg device error (revents=0x%x)\n", (unsigned int)pfd.revents);
            return -1;
        }

        if (pfd.revents & POLLIN) {
            /* Reads pending messages and calls the handlers. */
            if (xcore_handle_messages() < 0) {
                fprintf(stderr, "xcore receive error\n");
                return -1;
            }
        }
    }

    return 0;
}

int main(void)
{
    const struct xcore_endpoint_config config = {
        .ctrl_path = NULL,
        .name = RPMSG_NAME,
        .src = SERVICE_RPMSG_SRC_ADDR,
        .dst = SERVICE_RPMSG_DST_ADDR,
    };
    sigset_t old;
    int exit_code = 1;
    int ret;
    uint8_t payload[XCORE_MAX_PAYLOAD_SIZE] = { 0 };

    if (stopsig_install() < 0) {
        fprintf(stderr, "Install custom signals failed\n");
        return 1;
    }

    if (xcore_init(&config) != XCORE_OK) {
        fprintf(stderr, "xcore initialization failed\n");
        return 1;
    }

    /* The worker must not receive the stop signals: main handles them. */
    stopsig_block(&old);
    ret = telemetry_start();
    stopsig_restore(&old);

    if (ret != 0) {
        goto cleanup;
    }

    /* Register before sending ready, so the reply is never discarded. */
    if (crash_report_init() != 0) {
        goto cleanup;
    }

    /* Tell the M33 this endpoint exists. */
    if (xcore_send(XCORE_MSG_TYPE_SERVICE_READY, payload, sizeof(payload)) != XCORE_OK) {
        fprintf(stderr, "failed to send DATA_READY\n");
        goto cleanup;
    }

    exit_code = (receive_loop() == 0) ? 0 : 1;

cleanup:
    telemetry_stop();
    xcore_close();

    return exit_code;
}
