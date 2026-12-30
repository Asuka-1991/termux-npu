/*
 * Copyright 2026 Termux NPU contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
/*
 * npu_client.c - Termux-side client library (libnpuipc).
 *
 * Transport selection (normal-app deployment):
 *   1. abstract unix socket @termux.npu   (same-uid / standalone server)
 *   2. loopback TCP 127.0.0.1:28471       (APK server; cross-uid allowed)
 *   3. filesystem socket $PREFIX/var/run/npu.sock (legacy fallback)
 *   4. `am broadcast` wake + token, then retry (cold start)
 *
 * The APK server authenticates the client with a random token.  The client
 * generates it once, stores it in $HOME/.termux-npu.token and hands it to
 * the app through a broadcast whose sender uid the app verifies.
 */
#include "npu_ipc.h"
#include "npu_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static const char *kAbstract = "@termux.npu";
#define NPU_TCP_PORT 28471

/* ---------------- auth token -------------------------------------- */
static char g_token[64];

static const char *client_token(void) {
    if (g_token[0]) return g_token;

    const char *home = getenv("HOME");
    if (!home) home = "/data/data/com.termux/files/home";
    char path[256];
    snprintf(path, sizeof path, "%s/.termux-npu.token", home);

    FILE *f = fopen(path, "r");
    if (f) {
        if (fgets(g_token, sizeof g_token, f)) {
            size_t n = strlen(g_token);
            while (n > 0 && (g_token[n-1] == '\n' || g_token[n-1] == '\r'))
                g_token[--n] = '\0';
        }
        fclose(f);
    }
    if (strlen(g_token) < 16) {
        unsigned char rnd[16];
        memset(rnd, 0, sizeof rnd);
        FILE *u = fopen("/dev/urandom", "rb");
        if (u) { (void)fread(rnd, 1, sizeof rnd, u); fclose(u); }
        for (int i = 0; i < 16; i++) snprintf(g_token + i * 2, 3, "%02x", rnd[i]);
        g_token[32] = '\0';
        f = fopen(path, "w");
        if (f) { fputs(g_token, f); fputc('\n', f); fclose(f); }
    }
    return g_token;
}

/* ---------------- transports -------------------------------------- */
static int try_abstract(void) {
    int fd = -1;
    if (npu_connect(kAbstract, &fd) == 0) return fd;
    return -1;
}

static int try_tcp(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(NPU_TCP_PORT);
    if (connect(fd, (struct sockaddr*)&sa, sizeof sa) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int try_filesystem(void) {
    const char *prefix = getenv("PREFIX");
    if (!prefix) prefix = "/data/data/com.termux/files/usr";
    char path[256];
    snprintf(path, sizeof path, "%s/var/run/npu.sock", prefix);
    int fd = -1;
    if (npu_connect(path, &fd) == 0) return fd;
    return -1;
}

void npu_client_wake(void) {
    /* Wake the app and deliver the auth token through a directed broadcast.
     * Termux's `am` sends as the Termux uid; the app checks that uid. */
    const char *tok = client_token();
    pid_t pid = fork();
    if (pid == 0) {
        char *argv[] = {
            "am", "broadcast",
            "-n", "com.termux.npu/com.termux.npu.BootReceiver",
            "-a", "com.termux.npu.WAKE",
            "--es", "token", (char*)tok,
            NULL
        };
        execvp("am", argv);
        _exit(127);
    }
    if (pid > 0) { int st; (void)waitpid(pid, &st, 0); }
}

int npu_client_connect(int *out_fd) {
    int fd = try_abstract();
    if (fd >= 0) { *out_fd = fd; return 0; }
    fd = try_tcp();
    if (fd >= 0) { *out_fd = fd; return 0; }
    fd = try_filesystem();
    if (fd >= 0) { *out_fd = fd; return 0; }

    /* cold start: wake the app, then retry */
    npu_client_wake();
    usleep(800 * 1000);
    fd = try_abstract();
    if (fd >= 0) { *out_fd = fd; return 0; }
    fd = try_tcp();
    if (fd >= 0) { *out_fd = fd; return 0; }
    fd = try_filesystem();
    if (fd >= 0) { *out_fd = fd; return 0; }
    return -NPU_ERR_NO_BACKEND;
}

int npu_client_handshake(int fd, char **server_info_json) {
    char req[256];
    snprintf(req, sizeof req,
             "{\"client\":\"termux-npu\",\"protocol\":1,\"token\":\"%s\"}",
             client_token());
    int rc = npu_send_frame(fd, NPU_MSG_HANDSHAKE, NPU_FLAG_JSON, 1,
                            req, (uint32_t)strlen(req), NULL, 0);
    if (rc) return rc;
    npu_frame_hdr_t hdr; void *pl = NULL;
    rc = npu_recv_frame(fd, &hdr, &pl, NULL, 0, NULL);
    if (rc < 0) return rc;
    if (hdr.type == NPU_MSG_ERROR) {
        free(pl);
        return -EACCES;
    }
    if (hdr.type != NPU_MSG_HANDSHAKE_ACK) { free(pl); return -NPU_ERR_BAD_FRAME; }
    if (server_info_json) *server_info_json = (char*)pl; else free(pl);
    return 0;
}
