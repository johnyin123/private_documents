#define G_ENV_DEF
#include "proc_job.h"
#include "misc.h"
#include "fcgiutils.h"
#include "virt_oper.h"
#include <unistd.h>
#include <time.h>
#include <poll.h>
#include <errno.h>
#include <sys/wait.h>

#define RESPONSE_ERROR(r, c, name, msg)    ({ int _result; log_error("resp %d,%s,%s", c, name, msg); _result = SEND_RESPONSE((r), (c), MIME_JSON, "{\"result\":\"ERR\",\"code\":%d,\"name\":\"%s\",\"desc\":\"%s\"}", c, name, msg); _result; })
#define SEND_ERR(r, c, name, msg)          ({ int _result; log_error("fcgi %s", msg); _result = FCGX_FPrintF((r)->out, "{\"result\":\"ERR\",\"code\":%d,\"name\":\"%s\",\"desc\":\"%s\"}", c, name, msg); _result; })
#define SEND_OK(r, uuid, msg)              FCGX_FPrintF((r)->out, "{\"result\":\"OK\",\"desc\":\"%s\",\"uuid\":\"%s\"}", msg, uuid)

struct thread_arg_t {
    int sock;
} t_args = { .sock = -1, };
static void int_exit(int sig) {
    UNUSED(sig);
    log_info("EXIT!!");
    g_env.exiting = 1;
    FCGX_ShutdownPending(); // Tells libfcgi to stop retrying accept() on EINTR
    shutdown(t_args.sock, SHUT_RDWR);
}
static void delete_job(const char *vm_uuid) {
    char old_dir[PATH_MAX], new_dir[PATH_MAX];
    int n = snprintf(new_dir, sizeof(new_dir), "%s/%s.%lld", g_env.job_dir, vm_uuid, (long long)time(NULL));
    if (n < 0 || (size_t)n >= sizeof(new_dir)) { log_error("new path too long"); return; }
    n = snprintf(old_dir, sizeof(old_dir), "%s/%s", g_env.job_dir, vm_uuid);
    if (n < 0 || (size_t)n >= sizeof(new_dir)) { log_error("old path too long"); return; }
    if (rename(old_dir, new_dir) != 0) {
        log_error("rename job %s: %s", old_dir, strerror(errno));
    }
}
static int execute_job(FCGX_Request *req, const char *vm_uuid) {
    /* Use request-specific environment req->envp instead of global environ */
    struct env_store_t env = { 0 };
    char buffer[PATH_MAX], cmd[PATH_MAX];
    snprintf(buffer, sizeof(buffer), "%s/%s", g_env.job_dir, vm_uuid);
    int fd = open_file_safely(buffer, "cmd");
    if (fd < 0) { return RESPONSE_ERROR(req, HTTP_404, "cmd nofound", strerror(errno)); }
    bool ret = read_all_str(fd, cmd, sizeof(cmd), NULL);
    close(fd);
    if (!ret) { return RESPONSE_ERROR(req, HTTP_404, "cmd read error", strerror(errno)); }
    log_debug("cmd:%s", cmd);
    fd = open_file_safely(buffer, "env");
    if (fd < 0) { return RESPONSE_ERROR(req, HTTP_404, "env nofound", strerror(errno)); }
    ret = read_all_str(fd, env.buf, sizeof(env.buf), NULL);
    close(fd);
    if (!ret) { return RESPONSE_ERROR(req, HTTP_404, "env read error", strerror(errno)); }
    log_debug("env:%s", env.buf);
    parse_env(&env);
    FCGX_FPrintF(req->out, "Content-Type: text/event-stream\r\nCache-Control: no-cache\r\nX-Accel-Buffering: no\r\n\r\n");
    FCGX_FFlush(req->out);
    int out_pipe[2];
    if (pipe(out_pipe) < 0) {
        return SEND_ERR(req, 998, "pipe(out) failed", strerror(errno));
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        return SEND_ERR(req, 998, "fork failed", strerror(errno));
    }
    if (pid == 0) {
        /* Child */
        setpgid(0, 0);
        /* Redirect file to stdin if exists */
        snprintf(buffer, sizeof(buffer), "%s/%s", g_env.job_dir, vm_uuid);
        fd = open_file_safely(buffer, "input.json");
        if (fd >= 0) {
            if (dup2(fd, STDIN_FILENO) < 0) { _exit(126); }
            if (fd > STDERR_FILENO) { close(fd); }
        }
        /* Redirect STDOUT & STDERR to out_pipe[1] */
        close(out_pipe[0]);
        if (dup2(out_pipe[1], STDOUT_FILENO) < 0 || dup2(out_pipe[1], STDERR_FILENO) < 0) { _exit(126); }
        if (out_pipe[1] > STDERR_FILENO) { close(out_pipe[1]); }
        char *args[] = { "/bin/bash", "-eu", cmd, NULL };
        if (execve(args[0], args, env.envp) == -1) { int saved_errno = errno; log_error("execve failed: %s", strerror(saved_errno)); }
        _exit(127);
    }
    /* Parent */
    close(out_pipe[1]);
    setpgid(pid, pid);
    struct pollfd pfd = { .fd = out_pipe[0], .events = POLLIN };
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    int timed_out = 0;
    while (!g_env.exiting) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        int elapsed_ms = (now.tv_sec - start.tv_sec) * 1000 + (now.tv_nsec - start.tv_nsec) / 1000000;
        int remaining_ms = (TIMEOUT_SEC * 1000) - elapsed_ms;
        if (remaining_ms <= 0) { timed_out = 1; break; }
        int ret = poll(&pfd, 1, remaining_ms);
        if (ret > 0) {
            if (pfd.revents & POLLIN) {
                ssize_t n = read(out_pipe[0], buffer, sizeof(buffer));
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
    close(out_pipe[0]);
    if (timed_out) { kill(-pid, SIGKILL); }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        /* Retry if interrupted */
    }
    if (!timed_out && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        snprintf(buffer, sizeof(buffer), "%s/%s", g_env.job_dir, vm_uuid);
        fd = open_file_safely(buffer, "dev.xml");
        if (fd < 0) { return SEND_ERR(req, 998, "PROC", "dev.xml nofound"); }
        ret = read_all_str(fd, buffer, sizeof(buffer), NULL);
        close(fd);
        if (!ret) { return SEND_ERR(req, 998, "PROC", "dev.xml read error"); }
        const char *uri = env_store_get(&env, "URL");
        if (!uri) { return SEND_ERR(req, 998, "PROC", "env uri nofound"); }
        struct virt_ctx ctx;
        if (!virt_ctx_init(&ctx, uri, vm_uuid)) { return SEND_ERR(req, 998, "virt_ctx_init failed", virt_strerror()); }
        ret = virt_attach(&ctx, buffer);
        virt_ctx_cleanup(&ctx);
        if (!ret) { return SEND_ERR(req, 998, "attach error", virt_strerror()); }
        return SEND_OK(req, vm_uuid, "attach device ok, if live attach, maybe need reboot");
    }
    log_error("%s %swith exit code: %d", vm_uuid, timed_out ? "timeout ":"",  WEXITSTATUS(status));
    return SEND_ERR(req, WEXITSTATUS(status), "PROC", "Job exit failed");
}
#include <regex.h>
int handle_request(FCGX_Request *req) {
    const char* method = req_method(req); 
    if (!method || strcmp(method, "GET") != 0) { return RESPONSE_ERROR(req, HTTP_403, "method", "Only inner GET support"); }
    const char* uri = req_uri(req);
    const char *pattern = "/proc_job/([0-9a-f]{8}-[0-9a-f]{4}-[1-5][0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12})$";
    regex_t regex;
    regmatch_t pmatch[2]; // 0 = full match, 1 = resource, 2 = UUID
    if (regcomp(&regex, pattern, REG_EXTENDED | REG_ICASE) != 0) { return RESPONSE_ERROR(req, HTTP_403, "regex", "uri error"); }
    char buf[40] = {0};
    if (uri && regexec(&regex, uri, 2, pmatch, 0) == 0) {
        CPY_MEM_STR(buf, sizeof(buf), uri + pmatch[1].rm_so, pmatch[1].rm_eo - pmatch[1].rm_so);
    }
    regfree(&regex);
    if (buf[0]) { execute_job(req, buf); delete_job(buf); }
    return 0;
}
#include <pthread.h>
void *worker_thread(void *arg) {
    struct thread_arg_t *p_args = arg;
    FCGX_Request req;
    if (FCGX_InitRequest(&req, p_args->sock, 0) != 0) {
        log_error("FCGX_InitRequest failed");
        return NULL;
    }
    /* Thread-safe accept loop (FCGX_Accept_r serializes accept internally) */
    while (!g_env.exiting && FCGX_Accept_r(&req) == 0 ) {
        handle_request(&req);
        FCGX_Finish_r(&req);
    }
    FCGX_Free(&req, 0);
    return NULL;
}
int main(int argc, char *argv[]) {
    const char* e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    for(int i=0;i<parse_command_line(argc, argv);i++) {
        fprintf(stderr, "argument %d [%s]", i, argv[optind+i]);
    }
    signal(SIGINT, int_exit);
    signal(SIGTERM, int_exit);
    signal(SIGPIPE, SIG_IGN); /* Ignore SIGPIPE client disconnects don't crash */
    g_env.job_dir = get_env("JOB_DIR", JOB_DIR);
    if (!init_virt()) { return 2; }
    if (FCGX_Init()!=0 || (t_args.sock = FCGX_OpenSocket(g_env.socket_path, 128))<0) {
        log_error("FCGX_Init failed");
        return 3;
    }
    if (is_unix_socket(t_args.sock)) { chmod(g_env.socket_path, SOCK_MODE); }
    pthread_t threads[N_WORKERS];
    for (int i = 0; i < N_WORKERS; i++) {
        int err = pthread_create(&threads[i], NULL, worker_thread, &t_args);
        if (err != 0) {
            log_error("pthread_create %d, failed: %s\n", i, strerror(err));
        }
    }
    for (int i = 0; i < N_WORKERS; i++) {
        pthread_join(threads[i], NULL);
    }
    close(t_args.sock);
    return 0;
}
