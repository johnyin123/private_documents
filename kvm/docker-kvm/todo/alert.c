#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t keep_running = 1;

static void timeout_handler(int sig) {
    (void)sig;
    keep_running = 0;
}
int setup_max_runtime(time_t seconds) {
    struct sigaction sa = { .sa_handler = timeout_handler, }
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGALRM, &sa, NULL) == -1) { return -1; }
    struct sigevent sev = { .sigev_notify = SIGEV_SIGNAL, .sigev_signo = SIGALRM, }
    timer_t timerid;
    if (timer_create(CLOCK_MONOTONIC, &sev, &timerid) == -1) { return -1; }
    struct itimerspec its = {0};
    its.it_value.tv_sec = seconds;
    // it_interval remains 0 for a one-shot timer
    if (timer_settime(timerid, 0, &its, NULL) == -1) { return -1; }
    return 0;
}

int main(void) {
    // 1. Daemonize here (fork, setsid, chdir("/"), close std fds)
    if (setup_max_runtime(600) == -1) {
        exit(EXIT_FAILURE);
    }
    while (keep_running) {
        sleep(1); 
    }
    return EXIT_SUCCESS;
}

