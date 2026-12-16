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
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#define LINE_BUF_SIZE 1024
#define MAX_TARGET_LEN 512
typedef struct {
    char host[MAX_TARGET_LEN];
    unsigned int port:16;   /* 1..65535 for TCP, 0 for Unix domain sockets */
    bool is_unix:1;
} token_t;
static inline int __isspace(int c) { return (c==' '||c=='\t'||c=='\n'||c=='\v'||c=='\f'||c=='\r'); }
static inline char *trim(char *s) {
    while (__isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && __isspace((unsigned char)end[-1])) { *--end = '\0'; }
    return s;
}
/* 1 = found 0 = common line, error(<0) */
static inline int match_and_parse_line(char *line, const char *token, token_t *out) {
    char *clean = trim(line);
    if (*clean == '\0' || *clean == '#') { return 0; }
    char *colon = strchr(clean, ':');
    if (!colon) { return -1; }
    *colon = '\0';
    char *line_token = trim(clean);
    if (strcmp(line_token, token) != 0) { return -2; }
    char *target = trim(colon + 1);
    if (*target == '\0') { return -3; }
    memset(out, 0, sizeof(*out));
    out->port = 0;
    if (strncmp(target, "unix_socket:", 12) == 0) {
        const char *sock_path = target + 12;
        size_t len = strlen(sock_path);
        if (len == 0 || len >= sizeof(out->host)) { return -4; }
        out->host[0]='+';
        memcpy(out->host + 1, sock_path, len + 1);
        out->is_unix = true;
        return 1;
    }
    /* 2. IPv6 ([::1]:5900) vs IPv4/Hostname (127.0.0.1:5900) */
    char *host_str = NULL;
    char *port_str = NULL;
    if (target[0] == '[') {
        char *close_bracket = strchr(target, ']');
        if (!close_bracket || close_bracket[1] != ':') { return -5; }
        *close_bracket = '\0';
        host_str = target + 1;
        port_str = close_bracket + 2;
    } else {
        char *port_sep = strrchr(target, ':');
        if (!port_sep) { return -6; }
        *port_sep = '\0';
        host_str = target;
        port_str = port_sep + 1;
    }
    size_t host_len = strlen(host_str);
    if (host_len == 0) { return -7; }
    if (host_len >= sizeof(out->host)) { return -8; }
    char *endptr = NULL;
    long port = strtol(port_str, &endptr, 10);
    if (*port_str == '\0' || *endptr != '\0' || port <= 0 || port > 65535) { return -9; }
    memcpy(out->host, host_str, host_len + 1);
    out->port = (int)port;
    return 1;
}
/* 1 = found 0 = common line, error(<0) */
static inline int lookup_websockify_token(int fd, const char *token, token_t *out) {
    if (fd < 0 || !token || *token == '\0' || !out) { errno = EINVAL; return -11; }
    char buf[LINE_BUF_SIZE];
    size_t used = 0;
    bool skip_overlong = false;
    for (;;) {
        ssize_t n = read(fd, buf + used, sizeof(buf) - 1 - used);
        if (n < 0) {
            if (errno == EINTR) { continue; }
            return -12;
        }
        if (n == 0) { break; /* EOF */ }
        used += (size_t)n;
        buf[used] = '\0';
        char *line_start = buf;
        char *newline;
        while ((newline = strchr(line_start, '\n')) != NULL) {
            *newline = '\0';
            if (skip_overlong) {
                skip_overlong = false;
            } else {
                int rc = match_and_parse_line(line_start, token, out);
                if (rc != 0) return rc;
            }
            line_start = newline + 1;
        }
        size_t rem = used - (size_t)(line_start - buf);
        if (rem > 0) {
            if (line_start == buf && rem == sizeof(buf) - 1) {
                used = 0;
                skip_overlong = true;
            } else {
                memmove(buf, line_start, rem);
                used = rem;
            }
        } else { used = 0; }
    }
    /* Check final line if file lacks a trailing newline */
    if (used > 0 && !skip_overlong) {
        buf[used] = '\0';
        return match_and_parse_line(buf, token, out);
    }
    return -99;
}
#ifdef __cplusplus
}
#endif
#endif
