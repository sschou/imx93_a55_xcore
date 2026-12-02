/**
 * @file telemetry_db.c
 * @brief Telemetry database storage in SQLite, with batched commits.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include <pb_decode.h>
#include <sqlite3.h>

#include "report.pb.h"
#include "telemetry_db.h"
#include "timeutil.h"

/* Defaults; CMake overrides them. */
#ifndef XCORE_DB_PATH
#define XCORE_DB_PATH "/var/lib/xcore/telemetry.db"
#endif

#ifndef TELEMETRY_COMMIT_ROWS
#define TELEMETRY_COMMIT_ROWS 30U
#endif

#ifndef TELEMETRY_COMMIT_INTERVAL_MS
#define TELEMETRY_COMMIT_INTERVAL_MS 5000U
#endif

#define DB_BUSY_TIMEOUT_MS  1000

/* A proto change that outgrows one xcore payload fails the build. */
_Static_assert(Report_size <= XCORE_MAX_PAYLOAD_SIZE,
               "Report does not fit in one xcore payload");

/* Bump user_version when the schema changes. */
#define DB_SCHEMA \
    "CREATE TABLE IF NOT EXISTS telemetry (" \
    "  id              INTEGER PRIMARY KEY AUTOINCREMENT," \
    "  board_time_ms   INTEGER NOT NULL," \
    "  m33_time_ms     INTEGER NOT NULL," \
    "  node_id         INTEGER NOT NULL," \
    "  temperature_mc  INTEGER NOT NULL," \
    "  pressure_pa_x10 INTEGER NOT NULL," \
    "  humidity_mrh    INTEGER NOT NULL" \
    ");" \
    "CREATE INDEX IF NOT EXISTS telemetry_board_time " \
    "  ON telemetry(board_time_ms);" \
    "PRAGMA user_version = 1;"

#define DB_INSERT \
    "INSERT INTO telemetry (board_time_ms, m33_time_ms, node_id, " \
    " temperature_mc, pressure_pa_x10, humidity_mrh)" \
    " VALUES (?1, ?2, ?3, ?4, ?5, ?6);"

/* All state belongs to the telemetry worker thread. */
static sqlite3 *db;
static sqlite3_stmt *insert_stmt;
static bool in_txn;
static unsigned int pending_rows;
static uint64_t first_pending_ms; /* CLOCK_MONOTONIC */

static const char *db_errmsg(void)
{
    return (db != NULL) ? sqlite3_errmsg(db) : "out of memory";
}

static int db_exec(const char *sql)
{
    char *err = NULL;

    if (sqlite3_exec(db, sql, NULL, NULL, &err) != SQLITE_OK) {
        fprintf(stderr, "telemetry_db: \"%.40s\" failed: %s\n", sql,
                (err != NULL) ? err : db_errmsg());
        sqlite3_free(err);
        return -1;
    }

    return 0;
}

static void db_rollback(void)
{
    if (in_txn) {
        (void)db_exec("ROLLBACK;");
        in_txn = false;
    }

    pending_rows = 0;
}

static void db_release(void)
{
    sqlite3_finalize(insert_stmt); /* NULL is allowed */
    insert_stmt = NULL;
    sqlite3_close(db);             /* NULL is allowed */
    db = NULL;
    in_txn = false;
    pending_rows = 0;
}

/* Commit the open transaction, if any. A failure rolls it back. */
static void db_commit(void)
{
    if (!in_txn) {
        return;
    }

    if (db_exec("COMMIT;") < 0) {
        fprintf(stderr, "telemetry_db: commit failed, %u rows lost\n",
                pending_rows);
        db_rollback();
        return;
    }

    in_txn = false;
    pending_rows = 0;
}

int telemetry_db_open(void)
{
    if (db != NULL) {
        return 0;
    }

    if (sqlite3_open_v2(XCORE_DB_PATH, &db,
                        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                        SQLITE_OPEN_NOMUTEX, NULL) != SQLITE_OK) {
        fprintf(stderr, "telemetry_db: cannot open %s: %s\n",
                XCORE_DB_PATH, db_errmsg());
        goto fail;
    }

    sqlite3_busy_timeout(db, DB_BUSY_TIMEOUT_MS);

    if (db_exec("PRAGMA journal_mode=WAL;") < 0 ||
        db_exec("PRAGMA synchronous=NORMAL;") < 0 ||
        db_exec(DB_SCHEMA) < 0) {
        goto fail;
    }

    if (sqlite3_prepare_v2(db, DB_INSERT, -1, &insert_stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "telemetry_db: prepare failed: %s\n", db_errmsg());
        goto fail;
    }

    return 0;

fail:
    db_release();
    return -1;
}

int telemetry_db_put(const struct xcore_message *msg)
{
    Report report = Report_init_zero;
    pb_istream_t in = pb_istream_from_buffer(msg->payload, msg->header.length);
    const Bme280Stat *s;
    int rc;

    if (!pb_decode(&in, Report_fields, &report)) {
        fprintf(stderr, "telemetry_db: decode failed: %s\n", PB_GET_ERROR(&in));
        return -1;
    }

    if (report.which_payload != Report_sensor_data_tag) {
        fprintf(stderr, "telemetry_db: unsupported payload case %u\n", report.which_payload);
        return -1;
    }

    if (telemetry_db_open() < 0) {
        return -1;
    }

    if (!in_txn) {
        if (db_exec("BEGIN;") < 0) {
            return -1;
        }
        in_txn = true;
    }

    s = &report.payload.sensor_data;

    
    rc = sqlite3_bind_int64(insert_stmt, 1, (sqlite3_int64)timeutil_now_ms(CLOCK_REALTIME));
    rc |= sqlite3_bind_int64(insert_stmt, 2,(sqlite3_int64)msg->header.timestamp_ms);
    rc |= sqlite3_bind_int64(insert_stmt, 3, s->node_id);
    rc |= sqlite3_bind_int(insert_stmt, 4, s->temperature);
    rc |= sqlite3_bind_int(insert_stmt, 5, s->pressure);
    rc |= sqlite3_bind_int(insert_stmt, 6, s->humidity);

    if (rc != SQLITE_OK) {
        fprintf(stderr, "telemetry_db: bind failed: %s\n", db_errmsg());
        sqlite3_reset(insert_stmt);
        db_rollback();
        return -1;
    }

    rc = sqlite3_step(insert_stmt);
    sqlite3_reset(insert_stmt);

    if (rc != SQLITE_DONE) {
        fprintf(stderr, "telemetry_db: insert failed: %s\n", db_errmsg());
        db_rollback();
        return -1;
    }

    if (pending_rows == 0U) {
        first_pending_ms = timeutil_now_ms(CLOCK_MONOTONIC);
    }
    ++pending_rows;

    if (pending_rows >= TELEMETRY_COMMIT_ROWS) {
        db_commit();
    }

    return 0;
}

void telemetry_db_tick(void)
{
    if (pending_rows > 0U &&
        timeutil_now_ms(CLOCK_MONOTONIC) - first_pending_ms >=
            TELEMETRY_COMMIT_INTERVAL_MS) {
        db_commit();
    }
}

void telemetry_db_close(void)
{
    if (db == NULL) {
        fprintf(stderr, "telemetry_db: db is not opened\n");
        return;
    }

    db_commit();
    db_release();
}
