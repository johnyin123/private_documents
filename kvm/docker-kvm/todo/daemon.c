#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
int make_daemon(void) {
    pid_t pid = fork();
    if (pid < 0) { return -1; }
    if (pid > 0) { exit(0); } // Parent exits
    if (setsid() < 0) { return -1; } // Detach from terminal
    umask(0);
    if (chdir("/") < 0) { return -1; }
    int fd = open("/dev/null", O_RDWR);
    if (fd < 0) return -1;
    dup2(fd, STDIN_FILENO);
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    if (fd > STDERR_FILENO) { close(fd); }
    return 0;
}
#include <syslog.h>
int main(void) {
    if (make_daemon() < 0) {
        return EXIT_FAILURE;
    }
    // Initialize syslog with program name and PID
    openlog("my_daemon", LOG_PID, LOG_DAEMON);
    syslog(LOG_INFO, "Daemon started.");
    // Main background loop
    while (1) {
        syslog(LOG_INFO, "Daemon is running...");
        sleep(10);
    }
    closelog();
    return EXIT_SUCCESS;
}
