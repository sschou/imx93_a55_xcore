/**
 * @file crash_report.c
 * @brief Crash report handling. Decodes the crash report from the M33 and logs it.
 */

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "crash_report.h"
#include "xcore.h"

/*
 * Only selects which log line is printed for a crash report. Values below
 * it mean Linux's own clock was probably not set when the heartbeat was
 * sent. 2024-01-01 00:00:00 UTC.
 */
#define CRASH_EPOCH_MIN         1704067200ULL

/*
 * The crash payload is the epoch (time()) carried by the last heartbeat
 * the M33 received.
 *
 * Returns 0 if the record is intact, -1 if it is corrupt or blank.
 */
static int crash_decode_epoch(const struct xcore_message *msg, uint64_t *epoch)
{
    uint64_t value = 0;

    for (unsigned int i = 0; i < 8; i++) {
        value = (value << 8) | msg->payload[i];
    }

    /* All 0xFF (not programmed) decodes to UINT64_MAX */
    if ((value == 0) || (value == UINT64_MAX)) {
        fprintf(stderr, "invalid crash report value %" PRIu64 "\n", value);
        return -1;
    }

    *epoch = value;
    return 0;
}

static void on_report_crash(const struct xcore_message *msg)
{
    uint64_t epoch;

    if (crash_decode_epoch(msg, &epoch) != 0) {
        fprintf(stderr, "crash report with invalid record (length %u)\n", msg->header.length);
    } else if (epoch < CRASH_EPOCH_MIN) {
        fprintf(stderr, "Linux was crashed; last heartbeat clock was not synced with NTP(epoch %" PRIu64 ")\n", epoch);
    } else {
        time_t t = (time_t)epoch;
        struct tm tm;
        char buf[32];

        gmtime_r(&t, &tm);
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
        fprintf(stderr, "Linux was crashed; last heartbeat at %s UTC (epoch %" PRIu64 ")\n", buf, epoch);
    }

    /*
     * TODO: pass the record to a worker through a queue for network
     * relay, and move the ack to that worker if it should wait for it.
     */
}

int crash_report_init(void)
{
    if (xcore_register_recv_callback(XCORE_MSG_TYPE_REPORT_CRASH, on_report_crash) != XCORE_OK) {
        fprintf(stderr, "callback registration failed\n");
        return -1;
    }

    return 0;
}
