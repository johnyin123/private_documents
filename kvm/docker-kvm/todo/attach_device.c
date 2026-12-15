#define G_ENV_DEF
#include "attach_device.h"
#include "fcgiutils.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <poll.h>
#include <time.h>
#include <errno.h>
#include "dbs.h"
#define TIMEOUT_SEC  10
#define THREAD_COUNT 5
#define DATA_DIR     "/dev/shm/simplekvm/work"

#define MAX_ENV_VARS 8
#define MAX_ENV_LEN  512
struct env_store_t {
    char storage[MAX_ENV_VARS][MAX_ENV_LEN];
    char *ptrs[MAX_ENV_VARS + 1]; /* +1 for trailing NULL */
    int count;
};
static bool env_add(struct env_store_t *env, const char *key, const char *val) {
    if (env->count >= MAX_ENV_VARS) { return false; }
    if (!val) { val = ""; }
    int written = snprintf(env->storage[env->count], MAX_ENV_LEN, "%s=%s", key, val);
    if (written < 0 || written >= MAX_ENV_LEN) { return false; }
    env->ptrs[env->count] = env->storage[env->count];
    env->count++;
    env->ptrs[env->count] = NULL; /* Always keep NULL-terminated */
    return true;
}
#include "json_utils.h"
struct req_gold_t {
    char gold[128];
    char vm_disk_type[10];
    uint16_t size;
};
#define REQ_GOLD_JSON_TYPE_MAP(X)        \
    X(STR, gold   , "gold")              \
    X(STR, vm_disk_type, "vm_disk_type") \
    X(INT, size, "size")
static bool req_gold_decode(const char *js, size_t js_len, struct req_gold_t *ret) {
    if (!js || !js_len || !ret) { return false; }
    *ret = (struct req_gold_t){0};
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
        REQ_GOLD_JSON_TYPE_MAP(X)
        #undef X
        if (!ok) { return false; }
    }
    return true;
}
static int execute_job(FCGX_Request *req, struct host_t *host, struct device_t *dev, struct req_gold_t *gold, const char *vm_uuid) {
    FCGX_FPrintF(req->out, "Content-Type: text/plain\r\n"
            "X-Accel-Buffering: no\r\n\r\n");
    FCGX_FFlush(req->out);
    FCGX_FPrintF(req->out, "%s,%s,%s,%s,%s,%s\n", host->name, host->tpl, host->url, host->arch, vm_uuid, dev->desc);
    FCGX_FPrintF(req->out, "%s,%s,%d\n", gold->gold, gold->vm_disk_type, gold->size);
    int pipefd[2];
    if (pipe(pipefd) < 0) {
        FCGX_FPrintF(req->out, "Error: pipe() failed\n");
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        FCGX_FPrintF(req->out, "Error: fork() failed\n");
        close(pipefd[0]);
        close(pipefd[1]);
        return -2;
    }
    if (pid == 0) {
        /* Child: create new process group & redirect output */
        setpgid(0, 0);
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        char *args[] = { "/bin/bash", "-euxc", "env;for i in 1 2 3 4 5 6 7 8 9; do echo \"Step $i\"; sleep 1; done", NULL };
        /* Use request-specific environment req->envp instead of global environ */
        struct env_store_t env = { 0 };

        char s_port[7];
        snprintf(s_port, sizeof(s_port), "%d", host->sshport);
        if (!env_add(&env, "URL", host->url)
                || !env_add(&env, "HOSTIP", host->ipaddr)
                || !env_add(&env, "SSHUSER", host->sshuser)
                || !env_add(&env, "SSHPORT", s_port)
                || !env_add(&env, "TYPE", dev->devtype)) {
            // TODO: extern char **environ; for(char **env=environ;*env!=NULL;env++){}
            FCGX_FPrintF(req->out, "env_add failed\n");
            return -3;
        }
        execve(args[0], args, env.ptrs);
        _exit(127);
    }
    /* Parent */
    close(pipefd[1]);
    setpgid(pid, pid);
    struct pollfd pfd = { .fd = pipefd[0], .events = POLLIN };
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    int timed_out = 0;
    while (1) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        int elapsed_ms = (now.tv_sec - start.tv_sec) * 1000 + (now.tv_nsec - start.tv_nsec) / 1000000;
        int remaining_ms = (TIMEOUT_SEC * 1000) - elapsed_ms;
        if (remaining_ms <= 0) { timed_out = 1; break; }
        int ret = poll(&pfd, 1, remaining_ms);
        if (ret > 0) {
            if (pfd.revents & POLLIN) {
                char buffer[1024];
                ssize_t n = read(pipefd[0], buffer, sizeof(buffer));
                if (n > 0) {
                    FCGX_PutStr(buffer, (int)n, req->out);
                    FCGX_FFlush(req->out);
                } else {
                    break; /* EOF */
                }
            } else if (pfd.revents & (POLLHUP | POLLERR)) {
                break;
            }
        } else if (ret == 0) {
            timed_out = 1;
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    close(pipefd[0]);
    if (timed_out) {
        kill(-pid, SIGKILL);
        FCGX_FPrintF(req->out, "\n[Error: Job timed out after %d seconds]\n", TIMEOUT_SEC);
    }
    int status;
    waitpid(pid, &status, 0);
    if (!timed_out && WIFEXITED(status)) {
        FCGX_FPrintF(req->out, "\n[Finished with exit code: %d]\n", WEXITSTATUS(status));
    }
    return 0;
}
#include <regex.h>
static int handle_request(FCGX_Request *req) {
    const char *pattern = "/vm/attach_device/([^/]{1,64})/([0-9a-f]{8}-[0-9a-f]{4}-[1-5][0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12})$";
    struct host_t host = {0};
    struct device_t dev = {0};
    struct gold_t gold = {0};
    struct req_gold_t req_gold = {0};
    const char* method = req_method(req); 
    if (!method || strcmp(method, "POST") != 0) {
        return SEND_RESPONSE(req, HTTP_403, MIME_TEXT, "post method");
    }
    const char* uri = req_uri(req);
    const char* query = req_query(req);
    char dev_name[64];
    if (!query_get(query, "dev", dev_name, sizeof(dev_name))) {
        return SEND_RESPONSE(req, HTTP_404, MIME_TEXT, "dev not exists");
    }
    char req_json[1024]; 
    int len = req_body(req, req_json, sizeof(req_json));
    if (len > 0) {
        if (!req_gold_decode(req_json, len, &req_gold)) {
            return SEND_RESPONSE(req, HTTP_403, MIME_TEXT, "req gold decode error");
        }
        if (strlen(req_gold.gold)>0) {
            if (!db_get_gold(req_gold.gold, host.arch, &gold)) {
                return SEND_RESPONSE(req, HTTP_404, MIME_TEXT, "gold nofound");
            }
        }
    }
    regex_t regex;
    regmatch_t pmatch[3]; // 0 = full match, 1 = resource, 2 = UUID
    if (regcomp(&regex, pattern, REG_EXTENDED | REG_ICASE) != 0) {
        return SEND_RESPONSE(req, HTTP_403, MIME_TEXT, "uri error");
    }
    if (regexec(&regex, uri, 3, pmatch, 0) == 0) {
        char buf[128];
        CPY_MEM_STR(buf, sizeof(buf), uri + pmatch[1].rm_so, pmatch[1].rm_eo - pmatch[1].rm_so);
        if (!db_get_host(buf, &host) || !db_get_device(dev_name, buf, &dev)) {
            regfree(&regex);
            return SEND_RESPONSE(req, HTTP_404, MIME_TEXT, "kvmhost/device not exists");
        }
        CPY_MEM_STR(buf, sizeof(buf), uri + pmatch[2].rm_so, pmatch[2].rm_eo - pmatch[2].rm_so);
    {"size":%d,"gold":"%s","vm_disk_type":"%s"}
"vm_uuid":"%s", "gold": "http://{config.LOCAL_NGX}%s"

    req_gold.gold,

        execute_job(req, &host, &dev, &gold, buf);
    } else {
        regfree(&regex);
        return SEND_RESPONSE(req, HTTP_403, MIME_TEXT, "uri no match");
    }
    regfree(&regex);
    return 0;
}
#include <pthread.h>
struct thread_arg_t {
    int sock;
};
static void *worker_thread(void *arg) {
    struct thread_arg_t *p_args = arg;
    FCGX_Request req;
    if (FCGX_InitRequest(&req, p_args->sock, 0) != 0) {
        log_error("FCGX_InitRequest failed");
        return NULL;
    }
    /* Thread-safe accept loop (FCGX_Accept_r serializes accept internally) */
    while (FCGX_Accept_r(&req) == 0) {
        handle_request(&req);
        FCGX_Finish_r(&req);
    }
    FCGX_Free(&req, 0);
    return NULL;
}
#include <pthread.h>
#include "misc.h"

int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    signal(SIGPIPE, SIG_IGN); /* Ignore SIGPIPE client disconnects don't crash */
    struct thread_arg_t t_args = { .sock = -1, };
    if (FCGX_Init()!=0 || (t_args.sock = FCGX_OpenSocket(g_env.socket_path, 128))<0) {
        log_error("FCGX_Init failed");
        return 3;
    }
    if (is_unix_socket(t_args.sock)) { chmod(g_env.socket_path, SOCK_MODE); }
    struct watch_args_t t_watch_args = {
        .dir_name = get_env("DATA_DIR", DATA_DIR),
    };
    pthread_t threads[THREAD_COUNT+1];
    pthread_create(&threads[THREAD_COUNT], NULL, watch_thread, &t_watch_args);
    for (int i = 0; i < THREAD_COUNT; i++) {
        int err = pthread_create(&threads[i], NULL, worker_thread, &t_args);
        if (err != 0) {
            log_error("pthread_create %d, failed: %s\n", i, strerror(err));
        }
    }
    for (int i = 0; i < THREAD_COUNT+1; i++) {
        pthread_join(threads[i], NULL);
    }
    close(t_args.sock);
    return 0;
}
