#ifndef __GLOBAL_H_073022_2554885919__INC__
#define __GLOBAL_H_073022_2554885919__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <limits.h>
typedef struct {
    char ip_str[46];
    int port;
    char socket_path[PATH_MAX];
    char token_path[PATH_MAX];
    int trace_level;
} g_env_t;

#ifndef G_ENV_DEF
    extern g_env_t g_env;
#else
#include "utils.h"
#include <stdlib.h>
#include <stdio.h>
#include <getopt.h>
g_env_t g_env = {
    .ip_str = "127.0.0.1",
    .port = 18080,
    .trace_level = LOG_ERR,
};
const int *trace_level = &g_env.trace_level;
const char *opt_short="hl:p:u:t:";
struct option opt_long[] = {
    { "listen",  required_argument, NULL, 'l' },
    { "port",    required_argument, NULL, 'p' },
    { "sock",    required_argument, NULL, 'u' },
    { "token",   required_argument, NULL, 't' },
    { "help",    no_argument, NULL, 'h' },
    { "version", no_argument, NULL, 256 }, /* values > 255 */
    { 0, 0, 0, 0 }
};
static inline void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s\n"
        "    -l|--listen   <ip str> listen ip, default 127.0.0.1\n"
        "    -p|--port     <int>    listen port, default 18080\n"
        "    -u|--sock     <path>   unix socket forward to\n" 
        "    -t|--token *  <path>   unix socket forward to\n" 
        "    -h|--help help\n"
        "    --version\n"
        , prog);
}
static inline int parse_command_line(int argc, char **argv) {
    int opt, option_index;
    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {
        switch (opt) {
            case 'l': STR_CPY(g_env.ip_str, ARRAY_LEN(g_env.ip_str), optarg); break;
            case 'p': g_env.port = strtol(optarg, NULL, 10); break;
            case 'u': STR_CPY(g_env.socket_path, ARRAY_LEN(g_env.socket_path), optarg); break;
            case 't': STR_CPY(g_env.token_path, ARRAY_LEN(g_env.token_path), optarg); break;
            case 'h': usage(argv[0]); exit(0);
            case 256: fprintf(stdout, "version\n"); exit(0);
            default:  usage(argv[0]); exit(1);
        }
    }
    return (argc - optind);
}
#endif

#define LINE_BUF_SIZE 1024
#define MAX_TARGET_LEN 512
#include <stdbool.h>
typedef struct {
    char host[MAX_TARGET_LEN];
    unsigned int port:16;   /* 1..65535 for TCP, 0 for Unix domain sockets */
    bool is_unix:1;
} token_t;
int lookup_websockify_token(int fd, const char *token, token_t *out);

#ifdef __cplusplus
}
#endif
#endif
