#ifndef __GLOBAL_H_125819_3830165247__INC__
#define __GLOBAL_H_125819_3830165247__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif
#include <limits.h>
#include <signal.h>

typedef struct {
    char socket_path[PATH_MAX];
    const char *job_dir;
    volatile sig_atomic_t exiting;
    int trace_level;
} g_env_t;
#define UNIX_SOCK     "/tmp/proc_job.sock"
#define SOCK_MODE     0600
#define JOB_DIR       "/dev/shm/simplekvm/job"
#define TIMEOUT_SEC   900
#define THREAD_COUNT  5

#ifndef G_ENV_DEF
    extern g_env_t g_env;
#else
#include "utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <getopt.h>
g_env_t g_env = {
    .socket_path = UNIX_SOCK,
    .exiting = 0,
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

#define MAX_ENV_VARS  32     // Maximum number of variables
#define MAX_ENV_BYTES 4096   // Maximum total file size in bytes
struct env_store_t {
    char buf[MAX_ENV_BYTES];
    char *envp[MAX_ENV_VARS + 1]; // +1, trailing NULL
};
static inline char *skip_ws(char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}
#include <string.h>
static inline void parse_env(struct env_store_t *env) {
    size_t count = 0;
    char *line = env->buf;
    while (*line != '\0' && count < MAX_ENV_VARS) {
        char *next = strpbrk(line, "\r\n");
        if (next) {
            *next = '\0';
            next++;
            next = skip_ws(next);
        }
        // Save valid KEY=VALUE lines (ignoring empty lines and comments)
        line=skip_ws(line); 
        if (*line != '\0' && *line != '#' && strchr(line, '=') != NULL) {
            env->envp[count++] = line;
        }
        if (!next) { break; }
        line = next;
    }
    env->envp[count] = NULL; // Terminate the pointer array for execve
}
static inline const char *env_store_get(const struct env_store_t *store, const char *key) {
    if (!store || !key || *key == '\0') { return NULL; }
    size_t key_len = strlen(key);
    for (size_t i = 0; store->envp[i] != NULL; i++) {
        if (strncmp(store->envp[i], key, key_len) == 0 && store->envp[i][key_len] == '=') {
            return store->envp[i] + key_len + 1;
        }
    }
    return NULL;
}
#ifdef __cplusplus
}
#endif
#endif
