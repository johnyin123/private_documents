#include "dbs.h"
#include "misc.h"
#include "utils.h"
#include <pthread.h>
#include <limits.h>
#include <sys/inotify.h>

static char devices[2*MiB]; /* recsize ~100b*3, primary_key:name, kvmhost */
static char golds[200*KiB]; /* recsize ~220b,   primary_key:name, arch */
static char hosts[1*MiB];   /* recsize ~160b,   primary_key:name */
static char iso[100*KiB];   /* recsize ~150b,   primary_key:name */
static struct watch_tgt_t {
    const char *filename;  // e.g., "users.json"
    char *buf;             // Caller-owned static/stack buffer
    size_t capacity;       // Capacity of `buf`
    size_t size;
    pthread_rwlock_t rwlock;
} dbs[] = {
    { .filename = "devices.json", .buf = devices, .capacity = sizeof(devices), .rwlock = PTHREAD_RWLOCK_INITIALIZER, },
    { .filename = "golds.json"  , .buf = golds  , .capacity = sizeof(golds)  , .rwlock = PTHREAD_RWLOCK_INITIALIZER, },
    { .filename = "hosts.json"  , .buf = hosts  , .capacity = sizeof(hosts)  , .rwlock = PTHREAD_RWLOCK_INITIALIZER, },
    { .filename = "iso.json"    , .buf = iso    , .capacity = sizeof(iso)    , .rwlock = PTHREAD_RWLOCK_INITIALIZER, },
};
static bool store_update_from_file(struct watch_tgt_t *dbf, const char *dir_name) {
    int fd = open_file_safely(dir_name, dbf->filename);
    if (fd < 0) { return false; }
    pthread_rwlock_wrlock(&dbf->rwlock);
    bool ret = read_all_str(fd, dbf->buf, dbf->capacity, &(dbf->size));
    close(fd);
    pthread_rwlock_unlock(&dbf->rwlock);
    return ret;
}
#define EVENT_BUF_LEN (N_EVENTS * (sizeof(struct inotify_event) + NAME_MAX + 1))
static int watch_and_read_multi(const char *dir_name, struct watch_tgt_t *targets, size_t num_targets) {
    if (num_targets == 0) { return 0; }
    for (size_t i = 0; i < num_targets; i++) {
        bool ret = store_update_from_file(&targets[i], dir_name);
        log_info("Init(%s) [%s] in [%s]", ret ? "true" : "false", targets[i].filename, dir_name)
    }
    int inotify_fd = inotify_init1(IN_CLOEXEC);
    if (inotify_fd < 0) {
        log_error("inotify_init1 %s", strerror(errno));
        return -1;
    }
    int wd = inotify_add_watch(inotify_fd, dir_name, IN_MOVED_TO | IN_CLOSE_WRITE);
    if (wd < 0) {
        log_error("inotify_add_watch %s", strerror(errno));
        close(inotify_fd);
        return -1;
    }
    char event_buf[EVENT_BUF_LEN] __attribute__((aligned(__alignof__(struct inotify_event))));
    while (1) {
        ssize_t len = read(inotify_fd, event_buf, sizeof(event_buf));
        if (len < 0) {
            if (errno == EINTR) continue;
            log_error("read inotify");
            goto cleanup;
        }
        for (char *ptr = event_buf; ptr < event_buf + len; ) {
            struct inotify_event *event = (struct inotify_event *)ptr;
            if (event->len > 0 && (event->mask & (IN_MOVED_TO | IN_CLOSE_WRITE))) {
                for (size_t i = 0; i < num_targets; i++) {
                    if (strcmp(event->name, targets[i].filename) == 0) {
                        bool ret = store_update_from_file(&targets[i], dir_name);
                        log_info("update (%s) [%s] in [%s]", ret ? "true" : "false", targets[i].filename, dir_name)
                    }
                }
            }
            ptr += sizeof(struct inotify_event) + event->len;
        }
    }
cleanup:
    inotify_rm_watch(inotify_fd, wd);
    close(inotify_fd);
    return 1;
}
void *watch_thread(void *arg) {
    struct watch_args_t *p_watch_args = arg;
    log_info("watch_thread %s", p_watch_args->dir_name);
    watch_and_read_multi(p_watch_args->dir_name, dbs, ARRAY_LEN(dbs));
    log_info("watch_thread exit!");
    return NULL;
}
//////////////////////////////////////////////////////////////////////////////
static struct watch_tgt_t *get_json_by_name(const char *fname) {
    for (size_t i=0;i<ARRAY_LEN(dbs);i++) {
        if (strlen(fname) == strlen(dbs[i].filename) && strcmp(dbs[i].filename, fname) == 0) { return &dbs[i]; }
    }
    return NULL;
}
static bool host_decode(const char *js, size_t js_len, struct host_t *ret) {
    if (!js || !js_len || !ret) { return false; }
    *ret = (struct host_t){0};
    jsmntok_t tokens[20];
    jsmn_parser parser;
    jsmn_init(&parser);
    int tok_cnt = jsmn_parse(&parser, js, js_len, tokens, ARRAY_LEN(tokens));
    if (tok_cnt < 1 || tokens[0].type != JSMN_OBJECT) { return false; }
    for (int i = 1; i + 1 < tok_cnt; i = skip_token(tokens, tok_cnt, i + 1)) {
        if (tokens[i].type != JSMN_STRING) { return false; }
        bool ok = true;
        if (0) {}
        #define X(kind, name, key) \
            else if (tok_eq(js, &tokens[i], key)) ok = CALL_##kind(js, &tokens[i + 1], ret->name);
        HOST_JSON_TYPE_MAP(X)
        #undef X
        if (!ok) { return false; }
    }
    return true;
}
bool db_get_host(const char *name, struct host_t *host) {
    struct watch_tgt_t * target = get_json_by_name("hosts.json");
    if (!target) { return false; }
    bool retval = false;
    json_slice_t record;
    pthread_rwlock_rdlock(&target->rwlock);
    if (query_record(target->buf, target->size, "name", name, NULL, NULL, &record) == 0) {
        retval = host_decode(record.ptr, record.len, host);
    }
    pthread_rwlock_unlock(&target->rwlock);
    return retval;
}
static bool device_decode(const char *js, size_t js_len, struct device_t *ret) {
    if (!js || !js_len || !ret) { return false; }
    *ret = (struct device_t){0};
    jsmntok_t tokens[20];
    jsmn_parser parser;
    jsmn_init(&parser);
    int tok_cnt = jsmn_parse(&parser, js, js_len, tokens, ARRAY_LEN(tokens));
    if (tok_cnt < 1 || tokens[0].type != JSMN_OBJECT) { return false; }
    for (int i = 1; i + 1 < tok_cnt; i = skip_token(tokens, tok_cnt, i + 1)) {
        if (tokens[i].type != JSMN_STRING) { return false; }
        bool ok = true;
        if (0) {}
        #define X(kind, name, key) \
            else if (tok_eq(js, &tokens[i], key)) ok = CALL_##kind(js, &tokens[i + 1], ret->name);
        DEVICE_JSON_TYPE_MAP(X)
        #undef X
        if (!ok) { return false; }
    }
    return true;
}
bool db_get_device(const char *name, const char *kvmhost, struct device_t *dev) {
    struct watch_tgt_t * target = get_json_by_name("devices.json");
    if (!target) { return false; }
    bool retval = false;
    json_slice_t record;
    pthread_rwlock_rdlock(&target->rwlock);
    if (query_record(target->buf, target->size, "name", name, "kvmhost", kvmhost, &record) == 0) {
        retval = device_decode(record.ptr, record.len, dev);
        if (retval) {
            size_t len = strcspn(dev->tpl, ".");
            if (len >= sizeof(dev->devtype)) { retval = false; }
            CPY_MEM_STR(dev->devtype, sizeof(dev->devtype), dev->tpl, len);
        }
    }
    pthread_rwlock_unlock(&target->rwlock);
    return retval;
}
static bool gold_decode(const char *js, size_t js_len, struct gold_t *ret) {
    if (!js || !js_len || !ret) { return false; }
    *ret = (struct host_t){0};
    jsmntok_t tokens[20];
    jsmn_parser parser;
    jsmn_init(&parser);
    int tok_cnt = jsmn_parse(&parser, js, js_len, tokens, ARRAY_LEN(tokens));
    if (tok_cnt < 1 || tokens[0].type != JSMN_OBJECT) { return false; }
    for (int i = 1; i + 1 < tok_cnt; i = skip_token(tokens, tok_cnt, i + 1)) {
        if (tokens[i].type != JSMN_STRING) { return false; }
        bool ok = true;
        if (0) {}
        #define X(kind, name, key) \
            else if (tok_eq(js, &tokens[i], key)) ok = CALL_##kind(js, &tokens[i + 1], ret->name);
        HOST_JSON_TYPE_MAP(X)
        #undef X
        if (!ok) { return false; }
    }
    return true;
}
bool db_get_gold(const char *name, const char *arch, struct gold_t *gold) {
    struct watch_tgt_t * target = get_json_by_name("golds.json");
    if (!target) { return false; }
    bool retval = false;
    json_slice_t record;
    pthread_rwlock_rdlock(&target->rwlock);
    if (query_record(target->buf, target->size, "name", name, "arch", arch, &record) == 0) {
        retval = gold_decode(record.ptr, record.len, gold);
    }
    pthread_rwlock_unlock(&target->rwlock);
    return retval;
}
