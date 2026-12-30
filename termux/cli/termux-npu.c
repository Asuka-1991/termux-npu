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
 * termux-npu.c - CLI frontend, mirrors the termux-api-package layout:
 * one binary, subcommands dispatched in argv[1].
 *
 *   termux-npu devices                list NPU backends
 *   termux-npu load <model> [opts]    load a model, print graph_id
 *   termux-npu run <graph_id> [opts]  one inference (stdin = input tensor)
 *   termux-npu unload <graph_id>
 *   termux-npu ping                   RTT measurement
 */
#include "../lib/npu_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>

static int64_t now_us(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static int cmd_devices(int fd) {
    char *reply = npu_client_rpc(&fd, NPU_MSG_LIST_DEVICES, 1, NULL, 0, NULL);
    if (reply) { puts(reply); free(reply); return 0; }
    fprintf(stderr, "termux-npu: no reply (is the Termux NPU app running?)\n");
    return 1;
}

static int cmd_load(int fd, const char *model, const char *backend, const char *perf) {
    char req[1200];
    if (perf) {
        snprintf(req, sizeof req,
                 "{\"backend\":\"%s\",\"path\":\"%s\",\"perf\":\"%s\"}",
                 backend ? backend : "auto", model, perf);
    } else {
        snprintf(req, sizeof req, "{\"backend\":\"%s\",\"path\":\"%s\"}",
                 backend ? backend : "auto", model);
    }
    uint16_t rt;
    char *reply = npu_client_rpc(&fd, NPU_MSG_LOAD_MODEL, 1, req, strlen(req), &rt);
    if (!reply) return 1;
    puts(reply);
    free(reply);
    return rt == NPU_MSG_LOAD_MODEL_OK ? 0 : 1;
}

static int cmd_run(int fd, int graph_id, const char *shape, const char *dtype) {
    /* read input tensor from stdin */
    static char inbuf[64 * 1024 * 1024];
    static char outbuf[256 * 1024 * 1024];
    size_t inlen = fread(inbuf, 1, sizeof inbuf, stdin);

    char req[512];
    snprintf(req, sizeof req,
        "{\"graph_id\":%d,\"shape\":\"%s\",\"dtype\":\"%s\"}",
        graph_id, shape ? shape : "[1,256]", dtype ? dtype : "float32");

    int64_t t0 = now_us();
    /* server may reply BAD_TENSOR once with the required output size
     * (dynamic-shape models: output dims unknown before first run);
     * the server caches its result — a retry with bigger buffer hits it */
    for (int attempt = 0; attempt < 2; attempt++) {
        int rc = npu_send_frame(fd, NPU_MSG_RUN, NPU_FLAG_JSON | NPU_FLAG_INLINE_BLOB,
                                1, req, strlen(req), NULL, 0);
        if (rc) return 1;
        rc = npu_send_frame(fd, NPU_MSG_RUN, 0, 1, inbuf, (uint32_t)inlen, NULL, 0);
        if (rc) return 1;

        int got_error = 0, need = 0;
        /* stream reply frames: RUN_EVENT(JSON) -> RUN_EVENT(raw chunks) -> RUN_DONE */
        for (;;) {
            npu_frame_hdr_t hdr; void *pl = NULL;
            rc = npu_recv_frame(fd, &hdr, &pl, NULL, 0, NULL);
            if (rc < 0) return 1;
            if (hdr.stream_id != 1 && hdr.type != NPU_MSG_ERROR) { free(pl); continue; }
            if (hdr.type == NPU_MSG_ERROR) {
                /* {"code":6} = output buffer too small; retry is cached */
                if (pl && strstr((char*)pl, "\"code\":6")) { got_error = 1; need = 1; }
                free(pl);
                break;
            }
            switch (hdr.type) {
            case NPU_MSG_RUN_EVENT:
                if (hdr.flags & NPU_FLAG_JSON) fprintf(stderr, "%s\n", (char*)pl);
                else fwrite(pl, 1, rc, stdout);
                break;
            case NPU_MSG_RUN_DONE:
                fprintf(stderr, "# total round-trip %lldus\n", (long long)(now_us() - t0));
                free(pl);
                return 0;
            default: break;
            }
            free(pl);
        }
        if (!got_error || !need) return 1;
        /* retry: server has cached output; supply full-sized buffer */
        continue;
    }
    return 1;
}

static int cmd_unload(int fd, int graph_id) {
    char req[64];
    snprintf(req, sizeof req, "{\"graph_id\":%d}", graph_id);
    char *reply = npu_client_rpc(&fd, NPU_MSG_UNLOAD_MODEL, 1, req, strlen(req), NULL);
    if (reply) { puts(reply); free(reply); }
    return 0;
}

static int cmd_ping(int fd, int iters) {
    double total = 0;
    for (int i = 0; i < iters; i++) {
        int64_t t0 = now_us();
        char *reply = npu_client_rpc(&fd, NPU_MSG_PING, 1, NULL, 0, NULL);
        int64_t t1 = now_us();
        /* empty PONG payload arrives as NULL — that is success */
        free(reply);
        printf("ping %d: %lld us\n", i, (long long)(t1 - t0));
        total += (t1 - t0);
    }
    printf("avg: %.1f us\n", total / iters);
    return 0;
}

static int cmd_llm_load(int fd, const char *dir) {
    char req[1024];
    snprintf(req, sizeof req, "{\"dir\":\"%s\"}", dir);
    char *reply = npu_client_rpc(&fd, NPU_MSG_LLM_LOAD, 1, req, strlen(req), NULL);
    if (!reply) { fprintf(stderr, "llm load: no reply\n"); return 1; }
    puts(reply);
    free(reply);
    return 0;
}

static int cmd_llm_run(int fd, int llm_id, const char *prompt, int max_tokens) {
    char pbuf[8192];
    size_t j = 0;
    for (const char *p = prompt; *p && j < sizeof(pbuf) - 8; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { pbuf[j++] = '\\'; pbuf[j++] = (char)c; }
        else if (c == '\n') { pbuf[j++] = '\\'; pbuf[j++] = 'n'; }
        else if (c == '\r') { pbuf[j++] = '\\'; pbuf[j++] = 'r'; }
        else if (c == '\t') { pbuf[j++] = '\\'; pbuf[j++] = 't'; }
        else pbuf[j++] = (char)c;
    }
    pbuf[j] = 0;
    char req[10000];
    snprintf(req, sizeof req,
             "{\"llm_id\":%d,\"max_tokens\":%d,\"prompt\":\"%s\"}",
             llm_id, max_tokens, pbuf);
    char *reply = npu_client_rpc(&fd, NPU_MSG_LLM_RUN, 1, req, strlen(req), NULL);
    if (!reply) { fprintf(stderr, "llm run: no reply\n"); return 1; }
    puts(reply);
    free(reply);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr,
            "usage: termux-npu <devices|load|run|unload|ping|llmload|llmrun> [args]\n"
            "  devices                 list NPU backends\n"
            "  load <model> [backend] [--perf low|high]\n"
            "                          load model (backend: auto|mnn|qnn|nnapi);\n"
            "                          --perf selects QNN HTP power mode\n"
            "  run <graph_id> [--shape S] [--dtype D]  (stdin = tensor)\n"
            "  unload <graph_id>\n"
            "  llmload <model_dir>     load MNN-LLM model package\n"
            "  llmrun <llm_id> <prompt> [max_tokens]\n"
            "  ping [n]                measure IPC RTT\n");
        return 2;
    }

    int fd = -1;
    int rc = npu_client_connect(&fd);
    if (rc != 0) {
        fprintf(stderr, "termux-npu: cannot reach @termux.npu (%s); "
                        "install and open the Termux NPU app first\n", npu_strerror(-rc));
        return 1;
    }

    char *info = NULL;
    if (npu_client_handshake(fd, &info) != 0) {
        /* the app may not know our auth token yet: wake it with the token
         * (broadcast), then reconnect and retry the handshake */
        npu_client_wake();
        usleep(600 * 1000);
        close(fd);
        fd = -1;
        if (npu_client_connect(&fd) != 0 ||
            npu_client_handshake(fd, &info) != 0) {
            fprintf(stderr, "termux-npu: handshake failed (auth or protocol)\n");
            if (fd >= 0) close(fd);
            return 1;
        }
    }
    if (info) {
        fprintf(stderr, "# %s\n", info);
        free(info);
    }

    int ret = 1;
    if (!strcmp(argv[1], "devices"))      ret = cmd_devices(fd);
    else if (!strcmp(argv[1], "load") && argc >= 3) {
        const char *backend = NULL, *perf = NULL;
        for (int i = 3; i < argc; i++) {
            if (!strcmp(argv[i], "--perf") && i + 1 < argc) {
                perf = argv[++i];
            } else if (!backend) {
                backend = argv[i];
            } else {
                fprintf(stderr, "load: unexpected argument: %s\n", argv[i]);
                return 2;
            }
        }
        if (perf && strcmp(perf, "low") && strcmp(perf, "high")) {
            fprintf(stderr, "load: --perf must be low or high\n");
            return 2;
        }
        ret = cmd_load(fd, argv[2], backend, perf);
    }
    else if (!strcmp(argv[1], "run") && argc >= 3) {
        const char *shape = "[1,256]", *dtype = "float32";
        for (int i = 3; i < argc - 1; i++) {
            if (!strcmp(argv[i], "--shape")) shape = argv[++i];
            else if (!strcmp(argv[i], "--dtype")) dtype = argv[++i];
        }
        ret = cmd_run(fd, atoi(argv[2]), shape, dtype);
    }
    else if (!strcmp(argv[1], "unload") && argc >= 3) ret = cmd_unload(fd, atoi(argv[2]));
    else if (!strcmp(argv[1], "llmload") && argc >= 3) ret = cmd_llm_load(fd, argv[2]);
    else if (!strcmp(argv[1], "llmrun") && argc >= 4)
        ret = cmd_llm_run(fd, atoi(argv[2]), argv[3], argc > 4 ? atoi(argv[4]) : 64);
    else if (!strcmp(argv[1], "ping"))    ret = cmd_ping(fd, argc > 2 ? atoi(argv[2]) : 10);
    else fprintf(stderr, "unknown command: %s\n", argv[1]);

    close(fd);
    return ret;
}
