/**
 * @file xcore.c
 * @brief XCORE message layer on top of the RPMsg driver. Validates received messages and calls the registered callbacks.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "xcore.h"
#include "rpmsg_dev.h"
#include "timeutil.h"

_Static_assert(XCORE_ADDR_ANY == RPMSG_DEV_ADDR_ANY,
               "xcore and rpmsg_dev must use the same value for any address");

#define XCORE_MSG_BURST_READ         8

/*
 * Receive handlers, indexed by message type.
 */
static xcore_callback_t xcore_callbacks[XCORE_MSG_TYPE_MAX + 1];
static bool xcore_initialized;

/*
 * The message types this build defines and supports.
 * Must update xcore.h for any new values
 */
static bool xcore_type_valid(uint32_t type)
{
    if (type > XCORE_MSG_TYPE_MAX) {
        return false;
    }

    switch (type) {
    case XCORE_MSG_TYPE_HEARTBEAT:
    case XCORE_MSG_TYPE_SERVICE_READY:
    case XCORE_MSG_TYPE_TELEMETRY:
    case XCORE_MSG_TYPE_REPORT_CRASH:
        return true;
    default:
        return false;
    }
}

static void xcore_dispatch(const struct xcore_message *msg)
{
    /* The type was validated by xcore_process_message(). */
    xcore_callback_t callback = xcore_callbacks[msg->header.type];

    if (callback != NULL) {
        callback(msg);
    } else {
        fprintf(stderr, "xcore: type %u has no handler; discarded\n", msg->header.type);
    }
}

/*
 * msg points at the buffer that read() filled, len is the number of
 * bytes read. Returns true if the packet was a valid message and was
 * dispatched.
 */
static bool xcore_process_message(const struct xcore_message *msg,
                                  size_t len)
{
    /* Check the length before reading any header field. */
    if (len < sizeof(struct xcore_header)) {
        fprintf(stderr, "xcore: packet too short: %zu bytes\n", len);
        return false;
    }

    if (!xcore_type_valid(msg->header.type)) {
        fprintf(stderr, "xcore: unsupported type %u, discarded\n", msg->header.type);
        return false;
    }

    if (msg->header.length > XCORE_MAX_PAYLOAD_SIZE ||
        len != sizeof(struct xcore_header) + msg->header.length) {
        fprintf(stderr, "xcore: type %u (header %u, packet is %zu)\n", msg->header.type,
            msg->header.length, len);
        return false;
    }

    xcore_dispatch(msg);
    return true;
}

int xcore_init(const struct xcore_endpoint_config *config)
{
    struct rpmsg_dev_config drv_config;
    int ret;

    if (xcore_initialized) {
        fprintf(stderr, "xcore: already initialized\n");
        return XCORE_ERR_BUSY;
    }

    if (config == NULL) {
        fprintf(stderr, "xcore: empty config\n");
        return XCORE_ERR_INVALID;
    }

    drv_config.ctrl_path = config->ctrl_path;
    drv_config.name = config->name;
    drv_config.src = config->src;
    drv_config.dst = config->dst;

    ret = rpmsg_dev_init(&drv_config);
    if (ret == RPMSG_DEV_ERR_INVALID) {
        return XCORE_ERR_INVALID;
    }

    if (ret != RPMSG_DEV_OK) {
        return XCORE_ERR_IO;
    }

    xcore_initialized = true;
    return XCORE_OK;
}

void xcore_close(void)
{
    if (!xcore_initialized) {
        fprintf(stderr, "xcore: not initialized\n");
        return;
    }

    rpmsg_dev_close();
    xcore_initialized = false;
}

int xcore_get_fd(void)
{
    return rpmsg_dev_get_fd();
}

int xcore_register_recv_callback(uint32_t type, xcore_callback_t callback)
{
    if (!xcore_type_valid(type) || callback == NULL) {
        fprintf(stderr, "xcore: register cb invalid input parameters\n");
        return XCORE_ERR_INVALID;
    }

    /* Registering the same type again replaces its callback. */
    xcore_callbacks[type] = callback;

    return XCORE_OK;
}

int xcore_handle_messages(void)
{
    struct xcore_message rx;
    int handled = 0;

    if (!xcore_initialized) {
        return XCORE_ERR_IO;
    }

    /*
     * One read returns exactly one RPMsg message. Stop after a small
     * batch so a flood of messages cannot starve the caller's loop.
     */
    for (int i = 0; i < XCORE_MSG_BURST_READ; ++i) {
        ssize_t n;

        memset(&rx, 0, sizeof(rx)); /* no stale bytes from the last packet */
        n = rpmsg_dev_read(&rx, sizeof(rx));

        if (n < 0) {
            return XCORE_ERR_IO;
        }

        if (n == 0) {
            break;
        }

        if (xcore_process_message(&rx, (size_t)n)) {
            ++handled;
        }
    }

    return handled;
}

int xcore_send(uint32_t type, const void *data, size_t len)
{
    struct xcore_message msg = { 0 };
    size_t wire_len;
    int ret;

    if (!xcore_initialized) {
        fprintf(stderr, "xcore: not init yet \n");
        return XCORE_ERR_IO;
    }

    if (!xcore_type_valid(type) ||
        len > XCORE_MAX_PAYLOAD_SIZE ||
        (len > 0U && data == NULL)) {
        fprintf(stderr, "xcore: invalid input parameters (%u, %zu)\n", type, len);
        return XCORE_ERR_INVALID;
    }

    msg.header.type = type;
    msg.header.length = (uint32_t)len;
    msg.header.timestamp_ms = timeutil_now_ms(CLOCK_MONOTONIC);

    if (len > 0U) {
        memcpy(msg.payload, data, len);
    }

    wire_len = sizeof(msg.header) + len;
    ret = rpmsg_dev_write(&msg, wire_len);

    if (ret == RPMSG_DEV_OK) {
        return XCORE_OK;
    }

    if (ret == RPMSG_DEV_ERR_BUSY) {
        return XCORE_ERR_BUSY;
    }

    return XCORE_ERR_IO;
}
