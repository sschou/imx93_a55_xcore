/**
 * @file stopsig.h
 * @brief Stop signal handling shared by the programs.
 *
 * @details
 *  - SIGTERM and SIGUSR1 request a stop (kill <pid>, systemctl stop).
 *  - SIGINT is ignored, so Ctrl-C does not stop the program.
 */

#ifndef STOPSIG_H
#define STOPSIG_H

#include <signal.h>
#include <stdbool.h>

/**
 * @brief Install the signal handlers.
 *
 * @retval 0   Handlers installed.
 * @retval -1  sigaction() failed, errno is set.
 */
int stopsig_install(void);

/**
 * @brief Check if a stop was requested.
 *
 * @return true once SIGTERM or SIGUSR1 has arrived, otherwise false.
 */
bool stopsig_requested(void);

/**
 * @brief Block the stop signals in the calling thread.
 *
 * Call it around the code that creates threads. The new threads inherit
 * the blocked signals, so the stop signals always reach the main thread
 * and interrupt its wait. Undo it with stopsig_restore().
 *
 * @param[out] old  The previous signal mask.
 */
void stopsig_block(sigset_t *old);

/**
 * @brief Restore the signal mask saved by stopsig_block().
 *
 * @param old  Mask returned by stopsig_block().
 */
void stopsig_restore(const sigset_t *old);

#endif /* STOPSIG_H */
