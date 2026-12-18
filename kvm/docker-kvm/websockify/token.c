#include "websockify.h"
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
static int __isspace(int c) { return (c==' '||c=='\t'||c=='\n'||c=='\v'||c=='\f'||c=='\r'); }
static char *trim(char *s) {
    while (__isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && __isspace((unsigned char)end[-1])) { *--end = '\0'; }
    return s;
}
/* 1 = found 0 = common line, error(<0) */
static int match_and_parse_line(char *line, const char *token, token_t *out) {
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
int lookup_websockify_token(int fd, const char *token, token_t *out) {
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
