/**
 * @file rpmsg_dev.h
 * @brief RPMsg endpoint driver on Linux.
 *
 * @details
 * One RPMsg endpoint, created through the rpmsg control device and used
 * through /dev/rpmsgN (kernel rpmsg_char). It moves raw bytes only and
 * knows nothing about message formats.
 */

#ifndef RPMSG_DEV_H
#define RPMSG_DEV_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* Value for "any address" in struct rpmsg_dev_config. */
#define RPMSG_DEV_ADDR_ANY      0xFFFFFFFFU

/* Status codes */
#define RPMSG_DEV_OK             0
#define RPMSG_DEV_ERR_INVALID   -1
#define RPMSG_DEV_ERR_BUSY      -2
#define RPMSG_DEV_ERR_IO        -3

struct rpmsg_dev_config {
    const char *ctrl_path;  /* NULL: the build-time default control device */
    const char *name;       /* endpoint name, 1 to 31 characters */
    uint32_t src;           /* local address, RPMSG_DEV_ADDR_ANY lets the
                               kernel choose */
    uint32_t dst;           /* remote address, must not be
                               RPMSG_DEV_ADDR_ANY */
};

/**
 * @brief Create the endpoint and open it.
 *
 * Destroys leftover endpoints with the same name and addresses, creates
 * a fresh one and opens it nonblocking. The config is copied, so it
 * need not stay valid after the call.
 *
 * @param config  Endpoint settings. Must not be NULL.
 *
 * @retval RPMSG_DEV_OK           Endpoint is open.
 * @retval RPMSG_DEV_ERR_INVALID  Bad config.
 * @retval RPMSG_DEV_ERR_BUSY     Already initialized.
 * @retval RPMSG_DEV_ERR_IO       The control device or the endpoint is
 *                                not available.
 */
int rpmsg_dev_init(const struct rpmsg_dev_config *config);

/**
 * @brief Destroy the endpoint and close the device.
 *
 * Safe to call if the endpoint is not open.
 */
void rpmsg_dev_close(void);

/**
 * @brief Get the file descriptor of the endpoint.
 *
 * @return File descriptor to wait on with poll(), or -1 when not open.
 */
int rpmsg_dev_get_fd(void);

/**
 * @brief Read one RPMsg message without blocking.
 *
 * @param[out] buf  Buffer for the message.
 * @param      len  Size of @p buf in bytes.
 *
 * @return Number of bytes read, 0 when nothing is pending, or
 *         RPMSG_DEV_ERR_IO on a device error (the endpoint must then be
 *         closed).
 */
ssize_t rpmsg_dev_read(void *buf, size_t len);

/**
 * @brief Write one RPMsg message without blocking.
 *
 * Other threads may call it between rpmsg_dev_init() and
 * rpmsg_dev_close().
 *
 * @param data  Message data.
 * @param len   Message length in bytes.
 *
 * @retval RPMSG_DEV_OK        Whole message was written.
 * @retval RPMSG_DEV_ERR_BUSY  No TX buffer is available, or the write
 *                             was interrupted. The caller can try again.
 * @retval RPMSG_DEV_ERR_IO    Not open, or the write failed.
 */
int rpmsg_dev_write(const void *data, size_t len);

#endif /* RPMSG_DEV_H */
