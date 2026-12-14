#ifndef __DBS_H_095004_3101146383__INC__
#define __DBS_H_095004_3101146383__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#define KiB      (1024)
#define MiB      (1024*1024)
#define N_EVENTS 5
struct watch_args_t {
    const char *dir_name;
};
void *watch_thread(void *arg);
#include "json_utils.h"
struct host_t {
    char name[128];
    char tpl[64];
    char url[128];
    char arch[128];
    char ipaddr[32];
    char sshuser[32];
    uint16_t sshport;
};
#define HOST_JSON_TYPE_MAP(X)  \
    X(STR, name   , "name")    \
    X(STR, tpl    , "tpl")     \
    X(STR, url    , "url")     \
    X(STR, arch   , "arch")    \
    X(STR, ipaddr , "ipaddr")  \
    X(STR, sshuser, "sshuser") \
    X(INT, sshport, "sshport")

bool db_get_host(const char *name, struct host_t *host);
#ifdef __cplusplus
}
#endif
#endif

