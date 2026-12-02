/**
 * @file xcore.h
 * @brief XCORE public API, message format and return codes (Linux side).
 *
 * @details
 * xcore: A55 Linux <-> M33 Zephyr message layer over an RPMsg endpoint.
 *
 * Threading model: xcore has no locks.
 *  - xcore_init(), xcore_close(), xcore_register_recv_callback() and
 *    xcore_handle_messages() must all be called from one thread,
 *    normally the application main loop.
 *  - xcore_send() may also be called from other threads, for example a
 *    heartbeat thread. It keeps no shared state, and each call is one
 *    write(). Start such threads after xcore_init() and join them
 *    before xcore_close().
 *
 * Callbacks:
 *  - Run inside xcore_handle_messages(), on the caller's thread, so a
 *    slow callback delays the caller's own loop.
 *  - Must return quickly. Slow work (database, files, network) must be
 *    handed to a worker through a queue.
 *  - The message pointer refers to a stack buffer and is valid only
 *    during the call. Copy what you need.
 *  - A callback may call xcore_send(). It must not call xcore_close().
 *  - Messages whose type has no registered callback are discarded.
 *
 * Wire format: one RPMsg message per xcore message,
 * header (16 bytes) followed by header.length payload bytes.
 */

#ifndef XCORE_H
#define XCORE_H

#include <stddef.h>
#include <stdint.h>

/* Configurable limits */
#define XCORE_MAX_PAYLOAD_SIZE       64U

/* Message types, any new value must update xcore_type_valid() in xcore.c */
#define XCORE_MSG_TYPE_HEARTBEAT        1U
#define XCORE_MSG_TYPE_SERVICE_READY    2U  /* only for data channel from linux to zephyr */
#define XCORE_MSG_TYPE_TELEMETRY        3U
#define XCORE_MSG_TYPE_REPORT_CRASH     4U

/* Highest defined message type. Update it when adding a type. */
#define XCORE_MSG_TYPE_MAX           XCORE_MSG_TYPE_REPORT_CRASH

/* Protocol header */
struct xcore_header {
    uint32_t type;
    uint32_t length;
    uint64_t timestamp_ms;
};

_Static_assert(sizeof(struct xcore_header) == 16,
               "xcore_header size mismatch");

_Static_assert(offsetof(struct xcore_header, type) == 0,
               "xcore_header.type offset mismatch");

_Static_assert(offsetof(struct xcore_header, length) == 4,
               "xcore_header.length offset mismatch");

_Static_assert(offsetof(struct xcore_header, timestamp_ms) == 8,
               "xcore_header.timestamp_ms offset mismatch");

/* Complete application message */
struct xcore_message {
    struct xcore_header header;
    uint8_t payload[XCORE_MAX_PAYLOAD_SIZE];
};

/* API return codes */
#define XCORE_OK                     0
#define XCORE_ERR_INVALID           -1
#define XCORE_ERR_BUSY              -4
#define XCORE_ERR_IO                -5

/**
 * @brief Receive callback type.
 *
 * Called from xcore_handle_messages(), on the caller's thread. It must
 * return quickly. The message is only valid during the call, so copy it
 * if it is needed later.
 *
 * @param msg  Received message, never NULL.
 */
typedef void (*xcore_callback_t)(const struct xcore_message *msg);


/* RPMSG NAME */
#ifndef RPMSG_NAME
#define RPMSG_NAME "rpmsg-cm33"
#endif

/* Value for "any address" in struct xcore_endpoint_config. */
#define XCORE_ADDR_ANY               0xFFFFFFFFU

/*
 * The RPMsg endpoint to create. These are the arguments of the
 * rpmsgexport tool: rpmsgexport <ctrl dev> <name> <src> <dst>.
 */
struct xcore_endpoint_config {
    const char *ctrl_path;  /* NULL: "/dev/rpmsg_ctrl0" */
    const char *name;       /* endpoint name, 1 to 31 characters */
    uint32_t src;           /* local address, XCORE_ADDR_ANY lets the
                               kernel choose */
    uint32_t dst;           /* M33 endpoint address, must not be
                               XCORE_ADDR_ANY */
};

/**
 * @brief Create the RPMsg endpoint and open it.
 *
 * The endpoint is created through the rpmsg control device. Leftover
 * endpoints with the same name and addresses, from a run that was
 * killed before xcore_close(), are destroyed first. So xcore must be
 * the only user of that name and destination. The config is copied, so
 * it need not stay valid after the call.
 *
 * One process uses one endpoint. A second program that talks to the
 * M33 needs its own name and destination address.
 *
 * @param config  Endpoint settings. Must not be NULL.
 *
 * @retval XCORE_OK           Endpoint is open.
 * @retval XCORE_ERR_INVALID  NULL or incomplete config.
 * @retval XCORE_ERR_BUSY     Already initialized.
 * @retval XCORE_ERR_IO       The control device or the endpoint is not
 *                            available (for example before remoteproc
 *                            has attached).
 */
int xcore_init(const struct xcore_endpoint_config *config);

/**
 * @brief Destroy the endpoint and close the device.
 *
 * Safe to call if xcore is not initialized. Do not call it from a
 * callback.
 */
void xcore_close(void);

/**
 * @brief Get the file descriptor of the endpoint.
 *
 * Wait for POLLIN on it with poll() and call xcore_handle_messages()
 * when it is readable.
 *
 * @return File descriptor, or -1 before xcore_init().
 */
int xcore_get_fd(void);

/**
 * @brief Register the receive callback for one message type.
 *
 * Registering a type again replaces its callback. May be called before
 * xcore_init().
 *
 * @param type      Message type, one of XCORE_MSG_TYPE_*.
 * @param callback  Function to call for this type. Must not be NULL.
 *
 * @retval XCORE_OK           Callback registered.
 * @retval XCORE_ERR_INVALID  Unsupported type or NULL callback.
 */
int xcore_register_recv_callback(uint32_t type, xcore_callback_t callback);

/**
 * @brief Read the pending messages and call the callbacks.
 *
 * Reads without blocking, validates each message and calls the
 * registered callback of its type. The callbacks run inside this call,
 * on the caller's thread. Invalid messages are discarded and logged.
 * Handles at most a small batch per call, so the caller's loop (and its
 * heartbeat timer) is never starved. If the descriptor is still
 * readable, the next poll() returns immediately.
 *
 * @return Number of valid messages handled (0 or more), or
 *         XCORE_ERR_IO if xcore is not initialized or the device
 *         failed. xcore must then be closed.
 */
int xcore_handle_messages(void);

/**
 * @brief Send one message to the M33 without blocking.
 *
 * Builds the xcore header (type, length and the CLOCK_MONOTONIC time in
 * milliseconds) and writes the header and payload as one RPMsg message.
 * The caller decides whether to retry when no TX buffer is available. A
 * missed heartbeat is handled by the M33 miss counter, not by retrying
 * here. Other threads may call it between xcore_init() and
 * xcore_close().
 *
 * @param type  Message type, one of XCORE_MSG_TYPE_*.
 * @param data  Payload. Can be NULL only when @p len is 0.
 * @param len   Payload length in bytes, at most XCORE_MAX_PAYLOAD_SIZE.
 *
 * @retval XCORE_OK           Message was sent.
 * @retval XCORE_ERR_INVALID  Unsupported type, @p len too big, or NULL
 *                            @p data with a non-zero @p len.
 * @retval XCORE_ERR_BUSY     No TX buffer is available.
 * @retval XCORE_ERR_IO       xcore is not initialized, or the write
 *                            failed.
 */
int xcore_send(uint32_t type, const void *data, size_t len);

#endif /* XCORE_H */
