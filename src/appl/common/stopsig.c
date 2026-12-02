/**
 * @file stopsig.c
 * @brief Stop signal handling shared by the programs.
 */

#include <pthread.h>
#include <signal.h>
#include <stdio.h>

#include "stopsig.h"

static volatile sig_atomic_t stop_requested;

static void stop_signal_handler(int signo)
{
    (void)signo;
    stop_requested = 1;
}

/*
 * Stop-signal handling shared by the programs.
 *  - SIGTERM and SIGUSR1 request a stop (kill <pid>, systemctl stop).
 *  - SIGINT is ignored, so Ctrl-C does not stop the program.
 */

int stopsig_install(void)
{
    struct sigaction action = { 0 };
    struct sigaction ignore = { 0 };

    action.sa_handler = stop_signal_handler;
    sigemptyset(&action.sa_mask);

    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);

    /* Ctrl-C must not stop the application. */
    if (sigaction(SIGINT, &ignore, NULL) < 0) {
        perror("sigaction ignore setup");
        return -1;
    }

    if (sigaction(SIGTERM, &action, NULL) < 0 ||
        sigaction(SIGUSR1, &action, NULL) < 0) {
        perror("sigaction term/usr1 setup");
        return -1;
    }

    return 0;
}

bool stopsig_requested(void)
{
    return stop_requested != 0;
}

/*
 * Threads must not receive the stop signals, so that they always reach
 * the main thread and interrupt its wait. Block them around the code
 * that starts threads:
 */
void stopsig_block(sigset_t *old)
{
    sigset_t block;

    sigemptyset(&block);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGUSR1);

    pthread_sigmask(SIG_BLOCK, &block, old);
}

void stopsig_restore(const sigset_t *old)
{
    pthread_sigmask(SIG_SETMASK, old, NULL);
}
