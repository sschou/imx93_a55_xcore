/**
 * @file rpmsg_dev.c
 * @brief RPMsg endpoint driver on Linux, based on the rpmsg control device and rpmsg_char.
 */

#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/rpmsg.h>

#include "rpmsg_dev.h"
#include "timeutil.h"

/* The endpoint parameters come from the config given to rpmsg_dev_init(). */
#ifndef RPMSG_DEV_CTRL_PATH
#define RPMSG_DEV_CTRL_PATH "/dev/rpmsg_ctrl0"
#endif

#ifndef RPMSG_DEV_SYSFS_DIR
#define RPMSG_DEV_SYSFS_DIR   "/sys/class/rpmsg"
#endif
#define RPMSG_DEV_OPEN_RETRIES      10
#define RPMSG_DEV_OPEN_RETRY_MS     20
#define RPMSG_DEV_MAX_ENDPOINTS     2

/* The endpoint this process uses, copied from the config in rpmsg_dev_init(). */
static struct {
    char ctrl_path[64];
    char name[32];   /* matches the size of struct rpmsg_endpoint_info */
    uint32_t src;
    uint32_t dst;
} rpmsg_dev_ep;

static int rpmsg_dev_fd = -1;
static bool rpmsg_dev_initialized;

static int rpmsg_dev_read_attr(const char *entry, const char *attr,
                           char *buf, size_t size)
{
    char path[128];
    FILE *f;
    char *nl;

    snprintf(path, sizeof(path), "%s/%s/%s", RPMSG_DEV_SYSFS_DIR, entry, attr);

    f = fopen(path, "r");
    if (f == NULL) {
        return -1;
    }

    if (fgets(buf, (int)size, f) == NULL) {
        fclose(f);
        return -1;
    }

    fclose(f);

    nl = strchr(buf, '\n');
    if (nl != NULL) {
        *nl = '\0';
    }

    return 0;
}

static bool rpmsg_dev_attr_equals(const char *entry, const char *attr,
                              unsigned long expected)
{
    char attr_val[64];

    if (rpmsg_dev_read_attr(entry, attr, attr_val, sizeof(attr_val)) != 0) {
        return false;
    }

    /* base 0 accepts both hex or decimal */
    return strtoul(attr_val, NULL, 0) == expected;
}

/*
 * Collect the number N of every /sys/class/rpmsg/rpmsgN whose name, dst
 * and (when fixed) src match our endpoint. Returns how many were found,
 * or -1 if the directory cannot be read.
 */
static int rpmsg_dev_list_endpoints(long *nums, size_t max)
{
    DIR *dir = opendir(RPMSG_DEV_SYSFS_DIR);
    struct dirent *contents;
    size_t count = 0;

    if (dir == NULL) {
        perror("rpmsg_dev: open " RPMSG_DEV_SYSFS_DIR);
        return -1;
    }

    while (count < max && (contents = readdir(dir)) != NULL) {
        char name[64];
        char *end;
        long num;

        if (strncmp(contents->d_name, "rpmsg", 5) != 0 ||
            !isdigit((unsigned char)contents->d_name[5])) {
            continue; /* skips rpmsg_ctrlN and unrelated entries */
        }

        num = strtol(contents->d_name + 5, &end, 10);
        if (*end != '\0') {
            continue;
        }

        if (rpmsg_dev_read_attr(contents->d_name, "name", name, sizeof(name)) != 0 ||
            strcmp(name, rpmsg_dev_ep.name) != 0) {
            continue;
        }

        if (!rpmsg_dev_attr_equals(contents->d_name, "dst", rpmsg_dev_ep.dst)) {
            continue;
        }

        if (rpmsg_dev_ep.src != RPMSG_DEV_ADDR_ANY &&
            !rpmsg_dev_attr_equals(contents->d_name, "src", rpmsg_dev_ep.src)) {
            continue;
        }

        nums[count++] = num;
    }

    closedir(dir);

    return (int)count;
}

/*
 * Find /dev/rpmsgN for the endpoint just created. If several match, the
 * highest N wins, which is the one created last.
 */
static int rpmsg_dev_find_endpoint(char *path, size_t path_size)
{
    long nums[RPMSG_DEV_MAX_ENDPOINTS];
    long best = -1;
    int count = rpmsg_dev_list_endpoints(nums, RPMSG_DEV_MAX_ENDPOINTS);

    for (int i = 0; i < count; ++i) {
        if (nums[i] > best) {
            best = nums[i];
        }
    }

    if (best < 0) {
        return -1;
    }

    snprintf(path, path_size, "/dev/rpmsg%ld", best);
    return 0;
}

/*
 * Destroy leftover endpoints of ours, for example from a process that
 * was killed without calling rpmsg_dev_close(). The kernel keeps such an
 * rpmsgN device after its owner dies, so they pile up otherwise.
 *
 * The numbers are collected first and destroyed afterwards, because
 * destroying a device changes the directory that is being listed. A
 * device that another process still has open cannot be opened here
 * (EBUSY) and is left alone.
 */
static void rpmsg_dev_cleanup_stale_endpoints(void)
{
    long nums[RPMSG_DEV_MAX_ENDPOINTS];
    int count = rpmsg_dev_list_endpoints(nums, RPMSG_DEV_MAX_ENDPOINTS);

    for (int i = 0; i < count; ++i) {
        char path[64];
        int fd;

        snprintf(path, sizeof(path), "/dev/rpmsg%ld", nums[i]);

        fd = open(path, O_RDWR | O_NONBLOCK);
        if (fd < 0) {
            if (errno == EBUSY) {
                fprintf(stderr, "rpmsg_dev: %s is in use by another process, left alone\n", path);
            } else if (errno != ENOENT) {
                fprintf(stderr, "rpmsg_dev: open %s: %s\n", path, strerror(errno));
            }

            continue;
        }

        if (ioctl(fd, RPMSG_DESTROY_EPT_IOCTL) < 0) {
            fprintf(stderr, "rpmsg_dev: destroy %s: %s\n", path, strerror(errno));
        } else {
            fprintf(stderr, "rpmsg_dev: destroyed stale endpoint %s\n", path);
        }

        close(fd);
    }
}

/* reference: https://lwn.net/Articles/1021766/ */
static int rpmsg_dev_create_endpoint(void)
{
    struct rpmsg_endpoint_info info;
    int ctrl_fd;
    int ret;

    memset(&info, 0, sizeof(info));
    memcpy(info.name, rpmsg_dev_ep.name, sizeof(info.name) - 1);
    info.src = rpmsg_dev_ep.src;
    info.dst = rpmsg_dev_ep.dst;

    ctrl_fd = open(rpmsg_dev_ep.ctrl_path, O_RDWR);
    if (ctrl_fd < 0) {
        fprintf(stderr, "rpmsg_dev: open %s: %s\n", rpmsg_dev_ep.ctrl_path, strerror(errno));
        return -1;
    }

    ret = ioctl(ctrl_fd, RPMSG_CREATE_EPT_IOCTL, &info);
    if (ret < 0) {
        perror("rpmsg_dev: RPMSG_CREATE_EPT_IOCTL");
    }

    close(ctrl_fd);

    return ret;
}

static int rpmsg_dev_open_endpoint(void)
{
    char path[64];
    int fd = -1;

    rpmsg_dev_cleanup_stale_endpoints();

    /*
     * Always start from a fresh endpoint. If a later step fails, the
     * endpoint stays behind and the next start cleans it up.
     */
    if (rpmsg_dev_create_endpoint() != 0) {
        fprintf(stderr, "rpmsg_dev: create endpoint %s failed\n", rpmsg_dev_ep.name);
        return -1;
    }

    if (rpmsg_dev_find_endpoint(path, sizeof(path)) != 0) {
        fprintf(stderr, "rpmsg_dev: endpoint %s not found\n", rpmsg_dev_ep.name);
        return -1;
    }

    /* The device node can lag the ioctl slightly (udev, devtmpfs). */
    for (int i = 0; i < RPMSG_DEV_OPEN_RETRIES; ++i) {
        fd = open(path, O_RDWR | O_NONBLOCK);
        if (fd >= 0 || errno != ENOENT) {
            break;
        }

        timeutil_sleep_ms(RPMSG_DEV_OPEN_RETRY_MS);
    }

    if (fd < 0) {
        fprintf(stderr, "rpmsg_dev: open %s: %s\n", path, strerror(errno));
    }

    return fd;
}

static int validate_config(const struct rpmsg_dev_config *config) {
    if (config == NULL) {
            fprintf(stderr, "Error: rpmsg config pointer is NULL\n");
            return RPMSG_DEV_ERR_INVALID;
    }

    if ((config->name == NULL) || (config->name[0] == '\0')){
        fprintf(stderr, "Error: rpmsg config name is invalid\n");
        return RPMSG_DEV_ERR_INVALID;
    }

    if (strlen(config->name) >= sizeof(rpmsg_dev_ep.name)) {
        fprintf(stderr, "Error: rpmsg name exceeds maximum allowed length (%zu >= %zu)\n",
                strlen(config->name), sizeof(rpmsg_dev_ep.name));
        return RPMSG_DEV_ERR_INVALID;
    }

    if (config->dst == RPMSG_DEV_ADDR_ANY) {
        fprintf(stderr, "Error: rpmsg dst cannot be RPMSG_DEV_ADDR_ANY\n");
        return RPMSG_DEV_ERR_INVALID;
    }

    return RPMSG_DEV_OK;
}

int rpmsg_dev_init(const struct rpmsg_dev_config *config)
{
    const char *ctrl_path;

    if (rpmsg_dev_initialized) {
        fprintf(stderr, "rpmsg dev is already initialized\n");
        return RPMSG_DEV_ERR_BUSY;
    }

    int ret = validate_config(config);
    if (ret != RPMSG_DEV_OK) {
        return ret;
    }

    ctrl_path = (config->ctrl_path != NULL) ? config->ctrl_path : RPMSG_DEV_CTRL_PATH;
    if (strlen(ctrl_path) >= sizeof(rpmsg_dev_ep.ctrl_path)) {
        fprintf(stderr, "Error: rpmsg dev path invalid %s\n", ctrl_path);
        return RPMSG_DEV_ERR_INVALID;
    }

    memset(&rpmsg_dev_ep, 0, sizeof(rpmsg_dev_ep));
    strcpy(rpmsg_dev_ep.ctrl_path, ctrl_path);
    strcpy(rpmsg_dev_ep.name, config->name);
    rpmsg_dev_ep.src = config->src;
    rpmsg_dev_ep.dst = config->dst;

    rpmsg_dev_fd = rpmsg_dev_open_endpoint();
    if (rpmsg_dev_fd < 0) {
        rpmsg_dev_fd = -1;
        return RPMSG_DEV_ERR_IO;
    }

    rpmsg_dev_initialized = true;
    return RPMSG_DEV_OK;
}

void rpmsg_dev_close(void)
{
    if (!rpmsg_dev_initialized) {
        fprintf(stderr, "Error: rpmsg dev not initialized\n");
        return;
    }

    ioctl(rpmsg_dev_fd, RPMSG_DESTROY_EPT_IOCTL);

    close(rpmsg_dev_fd);
    rpmsg_dev_fd = -1;
    rpmsg_dev_initialized = false;
}

int rpmsg_dev_get_fd(void)
{
    return rpmsg_dev_fd;
}

ssize_t rpmsg_dev_read(void *buf, size_t len)
{
    ssize_t n;

    if (!rpmsg_dev_initialized) {
        fprintf(stderr, "Error: rpmsg dev not initialized\n");
        return RPMSG_DEV_ERR_IO;
    }

    do {
        n = read(rpmsg_dev_fd, buf, len);
    } while (n < 0 && errno == EINTR);

    if (n < 0) {
        if (errno == EAGAIN) {
            return 0;
        }

        /* Includes EPIPE when the endpoint has been destroyed. */
        perror("rpmsg_dev: read");
        return RPMSG_DEV_ERR_IO;
    }

    return n;
}

int rpmsg_dev_write(const void *data, size_t len)
{
    ssize_t written;

    if (!rpmsg_dev_initialized) {
        fprintf(stderr, "Error: rpmsg dev not initialized\n");
        return RPMSG_DEV_ERR_IO;
    }

    written = write(rpmsg_dev_fd, data, len);

    if (written == (ssize_t)len) {
        return RPMSG_DEV_OK;
    }

    if (written < 0) {
        perror("rpmsg_dev: write");
        if (errno == EAGAIN || errno == EINTR) {
            return RPMSG_DEV_ERR_BUSY;
        }
    }

    fprintf(stderr, "rpmsg_dev: incomplete RPMsg write (%zd/%zu)\n", written, len);
    return RPMSG_DEV_ERR_IO;
}
