#ifndef __CONSOLE_H_060046_1822673138__INC__
#define __CONSOLE_H_060046_1822673138__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <limits.h>
#include <signal.h>
typedef struct {
    volatile sig_atomic_t exiting;
    unsigned int expire_sec;
    int trace_level;
} g_env_t;

#define EXPIRE_SEC    900
#ifndef XSTR
#define XSTR(s)       STR(s)
#endif
#ifndef STR
#define STR(s)        #s
#endif
#ifndef G_ENV_DEF
    extern g_env_t g_env;
#else
#include "utils.h"
#include <stdlib.h>
#include <stdio.h>
#include <getopt.h>
g_env_t g_env = {
    .exiting = 0,
    .expire_sec = EXPIRE_SEC,
    .trace_level = LOG_ERR,
};
const int *trace_level = &g_env.trace_level;
const char *opt_short="h";
struct option opt_long[] = {
    { "expire",  required_argument, NULL, 257 },
    { "help",    no_argument, NULL, 'h' },
    { "version", no_argument, NULL, 256 }, /* values > 255 */
    { 0, 0, 0, 0 }
};
static inline void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s\n"
        "    --expire      <int>    expire second, default " XSTR(EXPIRE_SEC) "\n"
        "    -h|--help help\n"
        "    --version\n"
        , prog);
}
static inline int parse_command_line(int argc, char **argv) {
    int opt, option_index;
    while ((opt = getopt_long(argc, argv, opt_short, opt_long, &option_index)) != -1) {
        switch (opt) {
            case 257: g_env.expire_sec = strtoul(optarg, NULL, 10); break;
            case 'h': usage(argv[0]); exit(0);
            case 256: fprintf(stdout, "version\n"); exit(0);
            default:  usage(argv[0]); exit(1);
        }
    }
    return (argc - optind);
}
#endif

#ifdef __cplusplus
}
#endif
#endif
