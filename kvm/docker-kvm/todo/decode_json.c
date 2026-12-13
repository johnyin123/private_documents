#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define JSMN_STATIC
#include "jsmn.h"
typedef struct {
    const char *ptr;
    size_t len;
    jsmntype_t type; // JSMN_STRING, JSMN_PRIMITIVE, JSMN_OBJECT, or JSMN_ARRAY
} json_slice_t;
static int tok_eq(const char *json, const jsmntok_t *tok, const char *s) {
    size_t len = (size_t)(tok->end - tok->start);
    return (tok->type == JSMN_STRING && strlen(s) == len && strncmp(json + tok->start, s, len) == 0);
}
static int skip_token(const jsmntok_t *tokens, int tok_count, int idx) {
    int count = 1;
    for (int i = 0; i < count && (idx + i) < tok_count; i++) {
        const jsmntok_t *t = &tokens[idx + i];
        if (t->type == JSMN_OBJECT) {
            count += t->size * 2;
        } else if (t->type == JSMN_ARRAY) {
            count += t->size;
        }
    }
    int next = idx + count;
    return (next > tok_count) ? tok_count : next;
}
int query_record(const char *json, size_t json_len, const char *key1, const char *val1, const char *key2, const char *val2, json_slice_t *out_record) {
    if (!json || !key1 || !val1 || !out_record) { return -1; }
    if ((key2 && !val2) || (!key2 && val2)) { return -1; }
    jsmn_parser parser;
    jsmntok_t tokens[256];
    jsmn_init(&parser);
    int tok_count = jsmn_parse(&parser, json, json_len, tokens, sizeof(tokens) / sizeof(tokens[0]));
    if (tok_count < 1 || tokens[0].type != JSMN_ARRAY) { return -1; }
    int array_len = tokens[0].size;
    int idx = 1;
    for (int i = 0; i < array_len && idx < tok_count; i++) {
        int obj_idx = idx;
        const jsmntok_t *obj = &tokens[obj_idx];
        if (obj->type != JSMN_OBJECT) {
            idx = skip_token(tokens, tok_count, idx);
            continue;
        }
        int matched1 = 0;
        int matched2 = (key2 == NULL); // Already satisfied if second pair is omitted
        int num_pairs = obj->size;
        int pair_idx = obj_idx + 1;
        for (int p = 0; p < num_pairs && (pair_idx + 1) < tok_count; p++) {
            const jsmntok_t *key = &tokens[pair_idx];
            const jsmntok_t *val = &tokens[pair_idx + 1];
            if (!matched1 && tok_eq(json, key, key1) && tok_eq(json, val, val1)) {
                matched1 = 1;
            }
            if (!matched2 && tok_eq(json, key, key2) && tok_eq(json, val, val2)) {
                matched2 = 1;
            }
            if (matched1 && matched2) {
                out_record->ptr = json + obj->start;
                out_record->len = (size_t)(obj->end - obj->start);
                out_record->type = obj->type;
                return 0;
            }
            pair_idx = skip_token(tokens, tok_count, pair_idx + 1);
        }
        idx = skip_token(tokens, tok_count, obj_idx);
    }
    return -1;
}
/**
 * Extracts a top-level field from a JSON object slice.
 * For strings, `out_val->ptr` points inside the quotes (unquoted slice).
 * Returns 0 on success, -1 if the key is not found or on parse error.
 */
int get_object_field(json_slice_t record, const char *field_name, json_slice_t *out_val) {
    jsmn_parser parser;
    jsmntok_t tokens[64]; // Sized for a single record's tokens
    jsmn_init(&parser);
    int tok_count = jsmn_parse(&parser, record.ptr, record.len, tokens, sizeof(tokens) / sizeof(tokens[0]));
    if (tok_count < 1 || tokens[0].type != JSMN_OBJECT) {
        return -1;
    }
    int num_pairs = tokens[0].size;
    int pair_idx = 1;
    for (int p = 0; p < num_pairs && pair_idx < tok_count; p++) {
        const jsmntok_t *key = &tokens[pair_idx];
        const jsmntok_t *val = &tokens[pair_idx + 1];
        if (tok_eq(record.ptr, key, field_name)) {
            out_val->ptr = record.ptr + val->start;
            out_val->len = (size_t)(val->end - val->start);
            out_val->type = val->type;
            return 0;
        }
        pair_idx = skip_token(tokens, pair_idx + 1, pair_idx);
    }
    return -1;
}
#include <errno.h>
#include <limits.h>
int get_object_field_int(json_slice_t record, const char *field_name, int *out_int) {
    json_slice_t val;
    if (get_object_field(record, field_name, &val) != 0) {
        return -1;
    }
    // Numbers in jsmn are always JSMN_PRIMITIVE (as are true, false, null)
    if (val.type != JSMN_PRIMITIVE || val.len == 0) {
        return -1;
    }
    char *endptr = NULL;
    errno = 0;
    long parsed = strtol(val.ptr, &endptr, 10);
    // Ensure every character in the token was consumed and fits in a C int
    if (endptr != val.ptr + val.len || errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX) {
        return -1;
    }
    *out_int = (int)parsed;
    return 0;
}
#include "misc.h"
#include "utils.h"
#include <pthread.h>

#define KiB     (1024)
#define MiB     (1024*1024)
static char devices[2*MiB]; /* recsize ~100b*3, primary_key:name, kvmhost */
static char golds[200*KiB]; /* recsize ~220b,   primary_key:name, arch */
static char hosts[1*MiB];   /* recsize ~160b,   primary_key:name */
static char iso[100*KiB];   /* recsize ~150b,   primary_key:name */

typedef struct {
    pthread_rwlock_t rwlock;
    const char *filename;  // e.g., "users.json"
    char *buf;             // Caller-owned static/stack buffer
    size_t buf_size;       // Capacity of `buf`
    size_t bytes_read;    // Populated when read completes
} watch_target_t;
watch_target_t dbs[] = {
    { .rwlock = PTHREAD_RWLOCK_INITIALIZER, .filename = "devices.json", .buf = devices, .buf_size = sizeof(devices) },
    { .rwlock = PTHREAD_RWLOCK_INITIALIZER, .filename = "golds.json"  , .buf = golds  , .buf_size = sizeof(golds)   },
    { .rwlock = PTHREAD_RWLOCK_INITIALIZER, .filename = "hosts.json"  , .buf = hosts  , .buf_size = sizeof(hosts)   },
    { .rwlock = PTHREAD_RWLOCK_INITIALIZER, .filename = "iso.json"    , .buf = iso    , .buf_size = sizeof(iso)     },
};
static bool read_all_fd(int fd, char *buf, size_t len, size_t *total) {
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
static bool store_update_from_file(watch_target_t *dbf, const char *dir_name) {
    int fd = open_file_safely(dir_name, dbf->filename);
    if (fd < 0) { return false; }
    pthread_rwlock_wrlock(&dbf->rwlock);
    bool ret = read_all_fd(fd, dbf->buf, dbf->buf_size, &(dbf->bytes_read));
    close(fd);
    pthread_rwlock_unlock(&dbf->rwlock);
    return ret;
}
#include <sys/inotify.h>
#define EVENT_BUF_LEN (5 * (sizeof(struct inotify_event) + NAME_MAX + 1))
int watch_and_read_multi(const char *dir_name, watch_target_t *targets, size_t num_targets) {
    if (num_targets == 0) { return 0; }
    int inotify_fd = inotify_init1(IN_CLOEXEC);
    if (inotify_fd < 0) {
        log_error("inotify_init1");
        return -1;
    }
    int wd = inotify_add_watch(inotify_fd, dir_name, IN_MOVED_TO | IN_CLOSE_WRITE);
    if (wd < 0) {
        log_error("inotify_add_watch");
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
                        store_update_from_file(&targets[i], dir_name);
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
int reader_lookup_age(watch_target_t *store) {
    pthread_rwlock_rdlock(&store->rwlock);
    if (store->bytes_read > 0) {
        /* Call your zero-copy jsmn query functions while holding rdlock:
         * json_slice_t record;
         * if (query_record_by_id(store->buf, store->len, target_id, &record) == 0) {
         *     status = get_object_field_int(record, "age", out_age);
         * }
         */
    }
    pthread_rwlock_unlock(&store->rwlock);
    return 0;
}
#define G_ENV_DEF
#include "global.h"
int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    const char *dir_name = "/home/johnyin/disk/mygit/github-private/kvm/docker-kvm/";
    for (size_t i=0;i<ARRAY_LEN(dbs);i++) {
        if (!store_update_from_file(&dbs[i], dir_name)) {
            log_error("%s read error", dbs[i].filename);
            return -1; 
        }
        log_info("%s read ok", dbs[i].filename);
    }
    json_slice_t record;
    watch_target_t *jfile = &dbs[1];;
    if (query_record(jfile->buf, jfile->bytes_read, "name", "debian12", "arch", "aarch64", &record) == 0) {
        printf("Record: %.*s\n", (int)record.len, record.ptr);
        json_slice_t url;
        if (get_object_field(record, "uri", &url) == 0) {
            printf("Name: %.*s\n", (int)url.len, url.ptr);
        }
        int port = 0;
        if (get_object_field_int(record, "size", &port) == 0) {
            printf("port: %d\n",port);
        }
    } else {
        printf("Record not found ----.\n");
    }
    // watch_and_read_multi(dir_name, dbs, ARRAY_LEN(dbs)) == 0) {
    return 0;
}
