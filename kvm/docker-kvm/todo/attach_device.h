#ifndef __GLOBAL_H_140621_2863396993__INC__
#define __GLOBAL_H_140621_2863396993__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif
#include <limits.h>
typedef struct {
    char socket_path[PATH_MAX];
    int trace_level;
} g_env_t;
#define UNIX_SOCK     "/tmp/test.sock"
#define SOCK_MODE     0666

#ifndef G_ENV_DEF
    extern g_env_t g_env;
#else
#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <getopt.h>
g_env_t g_env = {
    .socket_path = UNIX_SOCK,
    .trace_level = LOG_ERR,
};
const int *trace_level = &g_env.trace_level;
const char *opt_short="hu:";
struct option opt_long[] = {
    { "sock",    required_argument, NULL, 'u' },
    { "help",    no_argument, NULL, 'h' },
    { "version", no_argument, NULL, 256 }, // values > 255
    { 0, 0, 0, 0 }
};
static inline void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s\n"
        "    -u|--sock     <path>   unix socket, default " UNIX_SOCK "\n" 
        "    -h|--help help\n"
        "    --version\n"
        , prog);
}
static inline int parse_command_line(int argc, char **argv) {
    int opt, option_index;
    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {
        switch (opt) {
            case 'u': STR_CPY(g_env.socket_path, ARRAY_LEN(g_env.socket_path), optarg); break;
            case 'h': usage(argv[0]); exit(0);
            case 256:
                fprintf(stdout, "version\n");
                exit(0);
            default: usage(argv[0]); exit(1);
        }
    }
    return (argc - optind);
}
#endif

#ifdef __cplusplus
}
#endif
#endif
