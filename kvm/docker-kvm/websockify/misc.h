#ifndef __MISC_H_091144_1633612576__INC__
#define __MISC_H_091144_1633612576__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include "utils.h"
#include <sys/socket.h>
#include <arpa/inet.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>

#include <pwd.h>
static inline const char *get_home_dir() {
    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') { return home; }
    struct passwd *pw = getpwuid(getuid());
    return pw ? pw->pw_dir : NULL;
}
/* non blocking */
static inline int create_tcp_server(const char *addr, int port, int backlog) {
    int srv_sock;
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_addr.s_addr = inet_addr(addr), .sin_port = htons(port) };
    if((srv_sock = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0))<0) return -1;
    setsockopt(srv_sock, SOL_SOCKET, SO_REUSEADDR, (void *)&(int){1}, sizeof(int));
    if(bind(srv_sock,(struct sockaddr*)&sa,sizeof(sa))<0 || listen(srv_sock, backlog)<0) {
        log_error("create socket %s", strerror(errno));
        int saved_errno = errno;
        close(srv_sock);
        errno = saved_errno;
        return -1;
    }
    return srv_sock;
}
#include <sys/un.h>
#include <sys/stat.h>
static inline int create_unix_server(const char *path, mode_t mode, int backlog) {
    struct sockaddr_un addr = { .sun_family = AF_UNIX, };
    if (strlen(path) >= sizeof(addr.sun_path)) { errno = ENAMETOOLONG; return -1; }
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) { return -1; }
    if (fchmod(fd, mode) == -1) { goto error; }
    STR_CPY(addr.sun_path, sizeof(addr.sun_path), path);
    if (unlink(path) < 0 && errno != ENOENT) { goto error; }
    if ((bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) || (listen(fd, backlog) < 0)) { goto error; }
    return fd;
error:
    log_error("create socket %s", strerror(errno));
    int saved_errno = errno;
    close(fd);
    errno = saved_errno;
    return -1;
}
static inline int connect_unix_socket(const char *socket_path) {
    int unix_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (unix_fd < 0) { return -1; }
    struct sockaddr_un addr = { .sun_family = AF_UNIX, };
    strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);
    if(connect(unix_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        int saved_errno = errno;
        log_error("connect socket %s, %s", socket_path, strerror(errno));
        close(unix_fd);
        errno = saved_errno;
        return -1;
    }
    return unix_fd;
}
static inline const char *strip_prefix(const char *str, const char *prefix) {
    size_t len = strlen(prefix);
    if (strncmp(str, prefix, len) == 0) {
        return str + len;
    }
    return NULL;
}
static inline const char *lstrip_dup_chars(const char *str, const char *special_chars) {
    if (!str || !special_chars) return NULL;
    return str + strspn(str, special_chars);
}
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
static inline int open_beneath_posix(int dirfd, const char *pathname, int flags, mode_t mode) {
    if (!pathname || pathname[0] == '\0') { errno = ENOENT; return -1; }
    if (pathname[0] == '/') { errno = EXDEV; return -1; }
    char *path_copy = strdup(pathname);
    if (!path_copy) { return -1; }
    // Duplicate dirfd so we can safely close intermediate fds in a loop
    int current_fd = fcntl(dirfd, F_DUPFD_CLOEXEC, 0);
    if (current_fd < 0) { free(path_copy); return -1; }
    int result_fd = -1;
    char *saveptr = NULL;
    char *token = strtok_r(path_copy, "/", &saveptr);
    if (!token) { errno = ENOENT; goto cleanup; }
    while (token != NULL) {
        char *next_token = strtok_r(NULL, "/", &saveptr);
        if (strcmp(token, ".") == 0) {
            if (!next_token) {
                result_fd = openat(current_fd, ".", flags | O_NOFOLLOW | O_CLOEXEC, mode);
                break;
            }
            token = next_token;
            continue;
        }
        if (strcmp(token, "..") == 0) { errno = EXDEV; goto cleanup; }
        if (next_token != NULL) {
            int next_fd = openat(current_fd, token, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (next_fd < 0) { if (errno == ELOOP) errno = EXDEV; goto cleanup; }
            close(current_fd);
            current_fd = next_fd;
        } else {
            int final_flags = flags | O_NOFOLLOW | O_CLOEXEC;
            if (pathname[strlen(pathname) - 1] == '/') { final_flags |= O_DIRECTORY; }
            result_fd = openat(current_fd, token, final_flags, mode);
            if (result_fd < 0 && errno == ELOOP) { errno = EXDEV; }
        }
        token = next_token;
    }
cleanup:
    close(current_fd);
    free(path_copy);
    return result_fd;
}
static inline int open_file_safely(const char *dirname, const char *filename) {
    int dfd, ffd;
    if (-1 == (dfd = open(dirname, O_RDONLY | O_DIRECTORY))) {
        log_error("opendir %s, %s", dirname, strerror(errno));
        return -1;
    }
    if (-1 == (ffd = open_beneath_posix(dfd, filename, O_RDONLY | O_NOFOLLOW, 0))) {
        log_error("openfile %s, %s", filename, strerror(errno));
        return -2;
    }
    close(dfd);
    return ffd;
}
static inline bool read_all_str(int fd, char *buf, size_t len, size_t *total) {
    if (!buf) { return false; }
    if (total) { *total = 0; }
    size_t bytes_read = 0;
    while (bytes_read < len - 1) {
        ssize_t n = read(fd, buf + bytes_read, (len - 1) - bytes_read);
        if (n > 0) { bytes_read += (size_t)n; }
        else if (n == 0) { break; }
        else {
            if (errno == EINTR) { continue; }
            return false;
        }
    }
    buf[bytes_read] = '\0';
    if (total) { *total = bytes_read; }
    return true;
}
#include <unistd.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/stat.h>
int make_daemon() {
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
#include <signal.h>
#include <time.h>
typedef void (*sigfunc_t)(int signo);
static inline int setup_max_runtime(time_t seconds, sigfunc_t func) {
    struct sigaction sa = { .sa_handler = func, };
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGALRM, &sa, NULL) == -1) { return -1; }
    struct sigevent sev = { .sigev_notify = SIGEV_SIGNAL, .sigev_signo = SIGALRM, };
    timer_t timerid;
    if (timer_create(CLOCK_MONOTONIC, &sev, &timerid) == -1) { return -1; }
    struct itimerspec its = {0};
    its.it_value.tv_sec = seconds;
    // it_interval remains 0 for a one-shot timer
    if (timer_settime(timerid, 0, &its, NULL) == -1) { return -1; }
    return 0;
}
#include <stdio.h>
static inline bool get_uuid(char out[37]) {
    FILE *f = fopen("/proc/sys/kernel/random/uuid", "re");
    if (!f) { return false; }
    size_t n = fread(out, 1, 36, f);
    fclose(f);
    out[n] = '\0';
    return n == 36;
}
#ifdef __cplusplus
}
#endif
#endif
