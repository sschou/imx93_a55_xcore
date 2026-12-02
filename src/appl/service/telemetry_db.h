/**
 * @file telemetry_db.h
 * @brief Telemetry database storage.
 *
 * @details
 * Decodes one XCORE_MSG_TYPE_TELEMETRY message (nanopb, Report) and
 * stores it in the telemetry database. Each row carries two times: the
 * board wall clock at the moment of the call, and the xcore header
 * timestamp (M33 monotonic).
 */

#ifndef TELEMETRY_DB_H
#define TELEMETRY_DB_H

#include "xcore.h"

/**
 * @brief Open the database.
 *
 * Creates the file and the table if needed. A failed open is retried by
 * telemetry_db_put(), so the service survives a missing or
 * unwritable directory at start.
 *
 * @retval 0   Database is open, or it was already open.
 * @retval -1  Open failed. The reason is logged.
 */
int telemetry_db_open(void);

/**
 * @brief Decode one telemetry message and store it.
 *
 * The row is added to the open transaction, which is committed as
 * described in the file overview.
 *
 * @param msg  Telemetry message. Must not be NULL.
 *
 * @retval 0   Row was added.
 * @retval -1  Message was dropped (bad payload, wrong oneof case, or a
 *             database error). The reason is logged.
 */
int telemetry_db_put(const struct xcore_message *msg);

/**
 * @brief Commit the pending rows when they are old enough.
 *
 * Call it on every worker wake-up, including timeouts, so rows are
 * committed even when no new message arrives.
 */
void telemetry_db_tick(void);

/**
 * @brief Commit the pending rows and close the database.
 *
 * Safe to call if the database is not open.
 */
void telemetry_db_close(void);

#endif /* TELEMETRY_DB_H */
