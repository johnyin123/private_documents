#define G_ENV_DEF
#include "console.h"
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>
#include <signal.h>
#include <poll.h>
#include "misc.h"
#define VM_WAIT_SEC    10
#define BUFFER_SIZE    4096
#define CTRL_Q         0x11
#ifndef UNIX_PATH_MAX
#define UNIX_PATH_MAX  108
#endif
struct console_ctx {
    virConnectPtr virt_conn;
    virDomainPtr domain;
    virStreamPtr stream;
    struct { struct stat srv_stat; int srv_fd; };
    struct { int cli_fd; int cli_watch; };
    bool stream_opened:1;
    bool session_active:1;
    char uuid[VIR_UUID_STRING_BUFLEN];
    char socket_path[UNIX_PATH_MAX];
};
static bool guest_is_running(struct console_ctx *ctx) {
    int state = 0, reason = 0;
    if (virDomainGetState(ctx->domain, &state, &reason, 0) < 0) { return false; }
    return state == VIR_DOMAIN_RUNNING || state == VIR_DOMAIN_PAUSED;
}
static int wait_for_guest(struct console_ctx *ctx) {
    for (int i = 0; i < VM_WAIT_SEC && !g_env.exiting; i++) {
        if (guest_is_running(ctx)) { return 0; }
        log_info("Waiting for VM %s ...", ctx->uuid);
        sleep(1);
    }
    return -1;
}
static int send_all(int fd, const void *buf, size_t len) {
    const char *p = buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) { continue; }
            return -1;
        }
        if (n == 0) { return -1; }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}
/* Callback triggered when the libvirt console stream has data to read or errors */
static void on_stream_event(virStreamPtr stream, int events, void *opaque) {
    struct console_ctx *ctx = opaque;
    char buffer[BUFFER_SIZE];
    if (events & VIR_STREAM_EVENT_READABLE) {
        while (1) {
            int n = virStreamRecv(stream, buffer, sizeof(buffer));
            if (n == -2) {
                /* EAGAIN / EWOULDBLOCK: drained all currently available data */
                break;
            }
            if (n < 0) {
                log_error("Console receive failed: %s", virGetLastErrorMessage());
                ctx->session_active = false;
                return;
            }
            if (n == 0) {
                log_info("Console stream closed");
                ctx->session_active = false;
                return;
            }
            if (send_all(ctx->cli_fd, buffer, (size_t)n) < 0) {
                log_info("Client disconnected during write");
                ctx->session_active = false;
                return;
            }
        }
    }
    if (events & (VIR_STREAM_EVENT_ERROR | VIR_STREAM_EVENT_HANGUP)) {
        log_info("Console stream hangup or error");
        ctx->session_active = false;
    }
}
/* Callback triggered when the UNIX socket client sends data or disconnects */
static void on_client_event(int watch, int fd, int events, void *opaque) {
    (void)watch;
    struct console_ctx *ctx = opaque;
    char buffer[BUFFER_SIZE];
    if (events & (VIR_EVENT_HANDLE_ERROR | VIR_EVENT_HANDLE_HANGUP)) {
        ctx->session_active = false;
        return;
    }
    if (events & VIR_EVENT_HANDLE_READABLE) {
        ssize_t n = recv(fd, buffer, sizeof(buffer), 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) { return; }
            log_error("Client receive failed: %s", strerror(errno));
            ctx->session_active = false;
            return;
        }
        if (n == 0) {
            ctx->session_active = false;
            return;
        }
        /* Ctrl-Q disconnect */
        if (n == 1 && (unsigned char)buffer[0] == CTRL_Q) {
            ctx->session_active = false;
            return;
        }
        size_t offset = 0;
        while (offset < (size_t)n) {
            int sent = virStreamSend(ctx->stream, buffer + offset, (size_t)n - offset);
            if (sent == -2) {
                /* Stream buffer temporarily full; yield briefly and retry */
                usleep(1000);
                continue;
            }
            if (sent <= 0) {
                log_error("Console send failed: %s", virGetLastErrorMessage());
                ctx->session_active = false;
                return;
            }
            offset += (size_t)sent;
        }
    }
}
/* Periodic timer to verify guest state */
static void guest_check_timer_cb(int timer, void *opaque) {
    (void)timer;
    struct console_ctx *ctx = opaque;
    if (!guest_is_running(ctx)) {
        log_info("Guest stopped");
        ctx->session_active = false;
    }
}
static int ctx_init(struct console_ctx *ctx, const char *uri, const char *uuid) {
    *ctx = (struct console_ctx){ .srv_fd = -1, .cli_fd = -1, .cli_watch = -1, };
    if (!uuid || strlen(uuid) != VIR_UUID_STRING_BUFLEN - 1) {
        log_error("Invalid UUID: %s", uuid ? uuid : "(null)");
        return -1;
    }
    STR_CPY(ctx->uuid, sizeof(ctx->uuid), uuid);
    if (snprintf(ctx->socket_path, sizeof(ctx->socket_path), "/tmp/console.display.%s", uuid) >= (int)sizeof(ctx->socket_path)) {
        log_error("Socket path too long");
        return -1;
    }
    if ((ctx->srv_fd = create_unix_server(ctx->socket_path, 0600, 8)) < 0) {
        log_error("Cannot create UNIX socket %s: %s", ctx->socket_path, strerror(errno));
        return -1;
    }
    if (stat(ctx->socket_path, &ctx->srv_stat) < 0) {
        log_error("stat %s: %s", ctx->socket_path, strerror(errno));
        return -1;
    }
    if ((ctx->virt_conn = virConnectOpen(uri)) == NULL) {
        log_error("Cannot connect to libvirt: %s", virGetLastErrorMessage());
        return -1;
    }
    if ((ctx->domain = virDomainLookupByUUIDString(ctx->virt_conn, uuid)) == NULL) {
        log_error("Cannot find VM %s: %s", uuid, virGetLastErrorMessage());
        return -1;
    }
    if (wait_for_guest(ctx) < 0) {
        log_error("VM is not running");
        return -1;
    }
    log_info("Socket server created: %s", ctx->socket_path);
    return 0;
}
static void ctx_cleanup(struct console_ctx *ctx) {
    if (ctx->cli_fd >= 0) { close(ctx->cli_fd); }
    if (ctx->stream) {
        if (ctx->stream_opened) { virStreamAbort(ctx->stream); }
        virStreamFree(ctx->stream);
    }
    if (ctx->srv_fd >= 0) { close(ctx->srv_fd); }
    if (ctx->domain) { virDomainFree(ctx->domain); }
    if (ctx->virt_conn) { virConnectClose(ctx->virt_conn); }
    if (ctx->socket_path[0]) { unlink(ctx->socket_path); }
    log_info("Server stopped");
}
static int console_session(struct console_ctx *ctx) {
    int timer_id = -1;
    struct pollfd pfd = { .fd = ctx->srv_fd, .events = POLLIN };
    for(;;) {
        int ret = poll(&pfd, 1, 1000);
        if (ret < 0) {
            if (errno == EINTR) continue;
            log_error("Poll failed: %s", strerror(errno));
            return -1;
        }
        if (ret > 0 && (pfd.revents & POLLIN)) {
            ctx->cli_fd = accept4(ctx->srv_fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (ctx->cli_fd < 0) {
                log_error("Accept failed: %s", strerror(errno));
                return -2;
            }
            break;
        }
        /* Check every <= 1s if socket file was deleted or replaced by a new process */
        struct stat path_st;
        if (stat(ctx->socket_path, &path_st) < 0 || ctx->srv_stat.st_ino != path_st.st_ino || ctx->srv_stat.st_dev != path_st.st_dev) {
            log_error("Socket [%s] deleted or replaced by new process. Exiting...", ctx->socket_path);
            close(ctx->srv_fd);
            // Do NOT unlink(SOCK_PATH) so we don't delete the new process's socket
            exit(EXIT_SUCCESS);
        }
    }
    log_info("Client connected to VM %s", ctx->uuid);
    ctx->stream = virStreamNew(ctx->virt_conn, VIR_STREAM_NONBLOCK);
    if (!ctx->stream) {
        log_error("Cannot create libvirt stream: %s", virGetLastErrorMessage());
        goto cleanup;
    }
    if (virDomainOpenConsole(ctx->domain, NULL, ctx->stream, VIR_DOMAIN_CONSOLE_FORCE | VIR_DOMAIN_CONSOLE_SAFE) < 0) {
        log_error("Cannot open VM console: %s", virGetLastErrorMessage());
        goto cleanup;
    }
    ctx->stream_opened = true;
    if (virStreamEventAddCallback(ctx->stream, VIR_STREAM_EVENT_READABLE | VIR_STREAM_EVENT_ERROR | VIR_STREAM_EVENT_HANGUP, on_stream_event, ctx, NULL) < 0) {
        log_error("Cannot register stream callback: %s", virGetLastErrorMessage());
        goto cleanup;
    }
    ctx->cli_watch = virEventAddHandle(ctx->cli_fd, VIR_EVENT_HANDLE_READABLE | VIR_EVENT_HANDLE_ERROR | VIR_EVENT_HANDLE_HANGUP, on_client_event, ctx, NULL);
    if (ctx->cli_watch < 0) {
        log_error("Cannot register client socket watch");
        goto cleanup;
    }
    timer_id = virEventAddTimeout(1000, guest_check_timer_cb, ctx, NULL);
    ctx->session_active = true;
    while (!g_env.exiting && ctx->session_active) {
        if (virEventRunDefaultImpl() < 0) {
            log_error("Event loop failed: %s", virGetLastErrorMessage());
            break;
        }
    }
cleanup:
    log_info("Closing console session");
    if (timer_id >= 0) { virEventRemoveTimeout(timer_id); }
    if (ctx->cli_watch >= 0) {
        virEventRemoveHandle(ctx->cli_watch);
        ctx->cli_watch = -1;
    }
    if (ctx->stream) {
        if (ctx->stream_opened) {
            virStreamEventRemoveCallback(ctx->stream);
            virStreamAbort(ctx->stream);
            ctx->stream_opened = false;
        }
        virStreamFree(ctx->stream);
        ctx->stream = NULL;
    }
    if (ctx->cli_fd >= 0) {
        shutdown(ctx->cli_fd, SHUT_RDWR);
        close(ctx->cli_fd);
        ctx->cli_fd = -1;
    }
    log_info("Client disconnected");
    return 0;
}
static void signal_handler(int signo) {
    (void)signo;
    g_env.exiting = 1;
}
int main(int argc, char **argv) {
    const char *e_val = getenv("TRACE");
    if (e_val) g_env.trace_level = atoi(e_val);
    if (2 != parse_command_line(argc, argv)) { usage(argv[0]); return EXIT_FAILURE; }
    if (make_daemon() < 0) { return EXIT_FAILURE; }
    e_val = get_home_dir();
    if (e_val) { setenv("HOME", e_val, 1); }
    else { log_error("$HOME not set!!!"); }
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);
    if (g_env.expire_sec > 0 && setup_max_runtime(g_env.expire_sec, signal_handler) < 0) {
        log_error("Alerm Initialization failed");
        return EXIT_FAILURE;
   }
    if (virInitialize() < 0) {
        log_error("Virt Initialization failed");
        return EXIT_FAILURE;
    }
    /* Must be called BEFORE virConnectOpen() to enable virStreamEventAddCallback */
    if (virEventRegisterDefaultImpl() < 0) {
        log_error("Failed to register libvirt event loop: %s", virGetLastErrorMessage());
        return EXIT_FAILURE;
    }
    struct console_ctx ctx;
    int rc = 0;
    if ((rc = ctx_init(&ctx, argv[1], argv[2])) >= 0) {
        rc = console_session(&ctx);
    }
    ctx_cleanup(&ctx);
    return rc;
}
