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
 * npu_ipc_server.cpp - the socket server living inside the Termux NPU app.
 *
 * Runs on a dedicated thread started from NpuService. Accepts connections
 * from Termux (same uid via sharedUserId="com.termux"), serves the
 * npu_ipc wire protocol, and forwards requests to the NPU backend layer.
 */
#include <jni.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stddef.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string>
#include <android/log.h>
#include "npu_ipc.h"
#include "npu_backend.h"
#include "npu_llm.h"
#include <map>
#include <vector>
#include <dlfcn.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "NpuServer", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NpuServer", __VA_ARGS__)

static const char *kAbstractAddr = "@termux.npu";
/* Loopback TCP port used when the server runs inside the APK (cross-uid
 * unix-socket connect is blocked by Android, verified on Android 17). */
#define NPU_TCP_PORT 28471
static volatile int g_listen_fd = -1;
static volatile int g_running = 0;
static JavaVM *g_vm = nullptr;
static jobject g_callback = nullptr;   // NpuBridge callback object
static jmethodID g_cb_dispatch = nullptr;
/* uid of the Termux app, passed from Java (different from our own uid now
 * that we are a normal app); -1 means "only same-uid peers allowed" */
static int g_allowed_peer_uid = -1;
/* shared secret set by the Termux client via a broadcast (see README) */
static std::string g_auth_token;

/* ---- graph registry ----------------------------------------------------
 * Pointers must never travel through the wire protocol (truncating a
 * 64-bit heap pointer to 32 bits is unrecoverable).  The server assigns
 * small integer ids and translates them back internally. */
static std::map<int, NpuGraphHandle> g_graphs;
static int g_next_graph_id = 1;

static int graph_register(NpuGraphHandle g) {
    int id = g_next_graph_id++;
    g_graphs[id] = g;
    return id;
}
static NpuGraphHandle graph_lookup(int id) {
    auto it = g_graphs.find(id);
    return it == g_graphs.end() ? nullptr : it->second;
}
static void graph_unregister(int id) {
    g_graphs.erase(id);
}

/* ---- helper: run a JNI call on a thread attached to the JVM ---------- */
struct JniEnv {
    JNIEnv *env;
    bool attached;
    JniEnv(JavaVM *vm) : attached(false) {
        /* standalone mode has no JVM: g_vm == nullptr, skip entirely */
        if (!vm) { env = nullptr; return; }
        if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
            if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
            else env = nullptr;
        }
    }
    ~JniEnv() { if (attached && g_vm) g_vm->DetachCurrentThread(); }
};

/* ---- minimal JSON string escape for responses ------------------------ */
static std::string json_escape(const char *s) {
    std::string out;
    for (; *s; ++s) {
        switch (*s) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if ((unsigned char)*s < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", *s); out += b; }
            else out += *s;
        }
    }
    return out;
}

/* crude JSON field extraction — payloads are small and machine-generated,
 * real client lib always quotes values; good enough for control plane */
static std::string json_get(const std::string &json, const char *key) {
    std::string pat = std::string("\"") + key + "\":";
    size_t p = json.find(pat);
    if (p == std::string::npos) return "";
    p += pat.size();
    while (p < json.size() && json[p] == ' ') p++;
    if (p >= json.size()) return "";
    if (json[p] == '"') {
        size_t e = ++p;
        while (e < json.size() && json[e] != '"') { if (json[e]=='\\') e++; e++; }
        std::string v = json.substr(p, e - p);
        /* unescape */
        std::string out; for (size_t i=0;i<v.size();++i) {
            if (v[i]=='\\' && i+1<v.size()) { i++;
                switch (v[i]) { case 'n': out+='\n'; break; case 't': out+='\t'; break;
                                case 'r': out+='\r'; break; default: out+=v[i]; }
            } else out += v[i];
        }
        return out;
    }
    size_t e = p;
    while (e < json.size() && json[e] != ',' && json[e] != '}') e++;
    return json.substr(p, e - p);
}

/* ---- request handlers ------------------------------------------------ */

static void send_frame(int fd, uint16_t type, uint32_t flags, uint32_t sid,
                       const std::string &payload, const int *fds=nullptr, int nfds=0) {
    npu_send_frame(fd, type, flags, sid, payload.data(), (uint32_t)payload.size(), fds, nfds);
}

/* raw-byte overload: explicit, so a length arg is never mistaken for fds */
static void send_raw(int fd, uint16_t type, uint32_t flags, uint32_t sid,
                     const void *data, uint32_t len) {
    npu_send_frame(fd, type, flags, sid, data, len, nullptr, 0);
}

static void send_error(int fd, uint32_t sid, int code, const char *msg) {
    char buf[512];
    snprintf(buf, sizeof buf, "{\"code\":%d,\"error\":\"%s\"}", code, json_escape(msg).c_str());
    send_frame(fd, NPU_MSG_ERROR, NPU_FLAG_JSON, sid, buf);
}

static bool handle_handshake(int fd, uint32_t sid, const std::string &req) {
#ifndef STANDALONE
    std::string token = json_get(req, "token");
    if (g_auth_token.empty() || token != g_auth_token) {
        LOGE("handshake rejected: token mismatch");
        send_error(fd, sid, NPU_ERR_BACKEND_FAIL, "auth failed");
        return false;
    }
#else
    (void)req;
#endif
    const char *ack =
        "{\"server\":\"termux-npu\",\"protocol\":%d,\"backends\":[\"mnn\",\"qnn\",\"nnapi\",\"litert\"],"
        "\"features\":[\"memfd\",\"streaming\",\"mmap-model\"]}";
    char buf[256];
    snprintf(buf, sizeof buf, ack, NPU_VERSION);
    send_frame(fd, NPU_MSG_HANDSHAKE_ACK, NPU_FLAG_JSON, sid, buf);
    return true;
}

/* ---- LLM (MNN-LLM runtime) ------------------------------------------- */

static void handle_llm_load(int fd, uint32_t sid, const std::string &req) {
    std::string dir = json_get(req, "dir");
    if (dir.empty()) { send_error(fd, sid, NPU_ERR_MODEL_OPEN, "missing llm dir"); return; }
    int id = 0;
    if (npu_llm_load(dir.c_str(), &id) != 0) {
        send_error(fd, sid, NPU_ERR_BACKEND_FAIL, "llm load failed");
        return;
    }
    char buf[128];
    snprintf(buf, sizeof buf, "{\"llm_id\":%d}", id);
    send_frame(fd, NPU_MSG_LLM_LOAD_OK, NPU_FLAG_JSON, sid, buf);
}

static void handle_llm_run(int fd, uint32_t sid, const std::string &req) {
    int id = atoi(json_get(req, "llm_id").c_str());
    std::string prompt = json_get(req, "prompt");
    int max_tokens = atoi(json_get(req, "max_tokens").c_str());
    if (max_tokens <= 0) max_tokens = 64;
    NpuLlmResult r;
    if (npu_llm_run(id, prompt.c_str(), max_tokens, &r) != 0) {
        send_error(fd, sid, NPU_ERR_BAD_GRAPH, "llm run failed");
        return;
    }
    char head[256];
    snprintf(head, sizeof head,
        "{\"prompt_tokens\":%d,\"gen_tokens\":%d,\"prefill_us\":%lld,"
        "\"decode_us\":%lld,\"ttfa_us\":%lld,\"status\":%d,\"text\":\"",
        r.prompt_tokens, r.gen_tokens, r.prefill_us, r.decode_us, r.ttfa_us, r.status);
    std::string out = head;
    out += json_escape(r.text.c_str());
    out += "\"}";
    send_frame(fd, NPU_MSG_LLM_RESULT, NPU_FLAG_JSON, sid, out);
}

static void handle_list_devices(int fd, uint32_t sid) {
    NpuBackendInfo infos[8];
    int n = npu_backend_probe(infos, 8);
    std::string out = "{\"devices\":[";
    for (int i = 0; i < n; i++) {
        char buf[768];
        snprintf(buf, sizeof buf,
            "%s{\"backend\":\"%s\",\"chipset\":\"%s\",\"name\":\"%s\","
            "\"soc_generation\":\"%s\",\"available\":%s,\"detail\":\"%s\"}",
            i ? "," : "", infos[i].backend, infos[i].chipset, infos[i].name,
            infos[i].soc_generation, infos[i].available ? "true" : "false",
            json_escape(infos[i].detail).c_str());
        out += buf;
    }
    out += "]}";
    send_frame(fd, NPU_MSG_DEVICE_INFO, NPU_FLAG_JSON, sid, out);
}

static void handle_load_model(int fd, uint32_t sid, const std::string &req) {
    std::string backend = json_get(req, "backend");
    std::string path    = json_get(req, "path");
    std::string perf    = json_get(req, "perf");
    if (backend.empty()) backend = "auto";
    if (path.empty()) { send_error(fd, sid, NPU_ERR_MODEL_OPEN, "missing model path"); return; }

    NpuGraphHandle g = nullptr;
    int rc = npu_backend_load_ex(backend.c_str(), path.c_str(),
                                 perf.empty() ? nullptr : perf.c_str(), &g);
    if (rc != 0) {
        char msg[256];
        snprintf(msg, sizeof msg, "load failed (%s): %s", backend.c_str(), npu_strerror(rc));
        send_error(fd, sid, rc, msg);
        return;
    }
    char buf[1024];
    NpuMetaShim meta;
    memset(&meta, 0, sizeof meta);
    {
        NpuGraphMeta full;
        memset(&full, 0, sizeof full);
        npu_graph_full_meta(g, &full);
        meta.input_name  = full.input.name;
        meta.input_dtype = full.input.dtype;
        memcpy(meta.input_shape,  full.input.shape,  sizeof meta.input_shape);
        meta.output_name  = full.output.name;
        meta.output_dtype = full.output.dtype;
        memcpy(meta.output_shape, full.output.shape, sizeof meta.output_shape);
    }
    int gid = graph_register(g);
    char perf_extra[64] = "";
    if (backend == "qnn") {
        snprintf(perf_extra, sizeof perf_extra, ",\"perf\":\"%s\"",
                 perf.empty() ? "high" : perf.c_str());
    }
    snprintf(buf, sizeof buf,
        "{\"graph_id\":%d,\"backend\":\"%s\",\"inputs\":[{\"name\":\"%s\",\"dtype\":\"%s\","
        "\"shape\":[%d,%d,%d,%d]}],\"outputs\":[{\"name\":\"%s\",\"dtype\":\"%s\","
        "\"shape\":[%d,%d,%d,%d]}],\"usage_bytes\":%lld%s}",
        gid, backend.c_str(),
        meta.input_name, meta.input_dtype, meta.input_shape[0], meta.input_shape[1],
        meta.input_shape[2], meta.input_shape[3],
        meta.output_name, meta.output_dtype, meta.output_shape[0], meta.output_shape[1],
        meta.output_shape[2], meta.output_shape[3], (long long)npu_graph_usage_bytes(g),
        perf_extra);
    send_frame(fd, NPU_MSG_LOAD_MODEL_OK, NPU_FLAG_JSON, sid, buf);
}

static void handle_run(int fd, uint32_t sid, const std::string &req,
                       const uint8_t *inline_data, uint32_t inline_len) {
    NpuGraphHandle g = graph_lookup(atoi(json_get(req, "graph_id").c_str()));
    std::string dtype = json_get(req, "dtype");
    if (dtype.empty()) dtype = "float32";
    std::string shape_s = json_get(req, "shape");

    int shape[4] = {1,1,1,1};
    if (sscanf(shape_s.c_str(), "[%d,%d,%d,%d]", &shape[0], &shape[1], &shape[2], &shape[3]) != 4) {
        /* tolerate partial shapes */
        int n = sscanf(shape_s.c_str(), "[%d,%d,%d", &shape[0], &shape[1], &shape[2]);
        (void)n;
    }

    NpuTensor in, out;
    memset(&in, 0, sizeof in);
    memset(&out, 0, sizeof out);
    snprintf(in.name, sizeof in.name, "input");
    snprintf(in.dtype, sizeof in.dtype, "%s", dtype.c_str());
    memcpy(in.shape, shape, sizeof shape);
    in.data = (void*)inline_data;
    in.size = inline_len;

    /* client's output buffer size is not on the wire; give the backend a
     * generous scratch buffer so dynamic-shape outputs always fit.  The
     * data is streamed back in chunks afterwards, so no client-side
     * pre-sized buffer is needed. */
    static std::vector<uint8_t> out_scratch;
    out_scratch.resize(256u * 1024u * 1024u);
    out.data = out_scratch.data();
    out.size = (uint32_t)out_scratch.size();

    int rc = npu_graph_execute(g, &in, 1, &out, 1);
    if (rc != 0) { send_error(fd, sid, rc, "execute failed"); return; }

    /* stream the output back: header JSON frame, then raw tensor inline */
    char meta[512];
    snprintf(meta, sizeof meta,
        "{\"graph_id\":%d,\"output\":\"%s\",\"dtype\":\"%s\",\"shape\":[%d,%d,%d,%d],"
        "\"bytes\":%u,\"exec_us\":%lld}",
        atoi(json_get(req, "graph_id").c_str()), out.name, out.dtype, out.shape[0], out.shape[1], out.shape[2],
        out.shape[3], out.size, (long long)out.exec_us);
    send_frame(fd, NPU_MSG_RUN_EVENT, NPU_FLAG_JSON, sid, meta);

    uint32_t off = 0;
    while (off < out.size) {
        uint32_t chunk = out.size - off > 262144 ? 262144 : out.size - off;
        bool last = (off + chunk == out.size);
        send_raw(fd, NPU_MSG_RUN_EVENT, last ? NPU_FLAG_LAST : 0, sid,
                 (const char*)out.data + off, chunk);
        off += chunk;
    }
    send_frame(fd, NPU_MSG_RUN_DONE, NPU_FLAG_JSON, sid, "{}");
}

/* ---- per-connection loop -------------------------------------------- */

struct ConnCtx { int fd; };

static void *conn_thread(void *arg) {
    ConnCtx *ctx = (ConnCtx*)arg;
    int fd = ctx->fd;
    delete ctx;

    JniEnv jenv(g_vm);
    (void)jenv;

    for (;;) {
        npu_frame_hdr_t hdr;
        void *payload = nullptr;
        int n = npu_recv_frame(fd, &hdr, &payload, nullptr, 0, nullptr);
        if (n < 0) { LOGI("conn closed: %s", strerror(-n)); break; }

        std::string req;
        if (payload && (hdr.flags & NPU_FLAG_JSON)) {
            req.assign((const char*)payload, (size_t)hdr.payload_len);
        }

        switch (hdr.type) {
        case NPU_MSG_HANDSHAKE:
            if (!handle_handshake(fd, hdr.stream_id, req)) { free(payload); goto done; }
            break;
        case NPU_MSG_LIST_DEVICES: handle_list_devices(fd, hdr.stream_id); break;
        case NPU_MSG_LOAD_MODEL:   handle_load_model(fd, hdr.stream_id, req); break;
        case NPU_MSG_RUN: {
            /* inline tensor (if any) follows the JSON frame */
            void *blob = nullptr;
            uint32_t blob_len = 0;
            if (hdr.flags & NPU_FLAG_INLINE_BLOB) {
                npu_frame_hdr_t h2;
                int n2 = npu_recv_frame(fd, &h2, &blob, nullptr, 0, nullptr);
                if (n2 > 0) blob_len = (uint32_t)n2;
            }
            handle_run(fd, hdr.stream_id, req, (const uint8_t*)blob, blob_len);
            free(blob);
            break;
        }
        case NPU_MSG_UNLOAD_MODEL: {
            int gid = atoi(json_get(req, "graph_id").c_str());
            NpuGraphHandle g = graph_lookup(gid);
            if (g) { npu_graph_unload(g); graph_unregister(gid); }
            send_frame(fd, NPU_MSG_OK, NPU_FLAG_JSON, hdr.stream_id, "{\"unloaded\":true}");
            break;
        }
        case NPU_MSG_LLM_LOAD: handle_llm_load(fd, hdr.stream_id, req); break;
        case NPU_MSG_LLM_RUN:  handle_llm_run(fd, hdr.stream_id, req); break;
        case NPU_MSG_LLM_UNLOAD: {
            int id = atoi(json_get(req, "llm_id").c_str());
            npu_llm_unload(id);
            send_frame(fd, NPU_MSG_OK, NPU_FLAG_JSON, hdr.stream_id, "{\"unloaded\":true}");
            break;
        }
        case NPU_MSG_PING:  send_frame(fd, NPU_MSG_PONG, 0, hdr.stream_id, ""); break;
        case NPU_MSG_SHUTDOWN: goto done;
        default:
            send_error(fd, hdr.stream_id, NPU_ERR_UNSUPPORTED, "unknown message type");
        }
        free(payload);
    }
done:
    close(fd);
    return nullptr;
}

static void *listen_thread(void *) {
#ifdef STANDALONE
    int lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (lfd < 0) { LOGE("socket: %s", strerror(errno)); return nullptr; }

    struct sockaddr_un sa; memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    const char *a = kAbstractAddr + 1; /* skip '@' */
    size_t alen = strlen(a);
    memcpy(sa.sun_path + 1, a, alen);
    socklen_t sl = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + alen);

    if (bind(lfd, (struct sockaddr*)&sa, sl) < 0) {
        LOGE("bind %s: %s", kAbstractAddr, strerror(errno));
        fprintf(stderr, "npu-server: bind %s failed: %s (errno=%d)\n",
                kAbstractAddr, strerror(errno), errno);
        close(lfd);
        return nullptr;
    }
    listen(lfd, 4);
    g_listen_fd = lfd;
    LOGI("listening on %s", kAbstractAddr);
#else
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) { LOGE("socket: %s", strerror(errno)); return nullptr; }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(NPU_TCP_PORT);
    if (bind(lfd, (struct sockaddr*)&sa, sizeof sa) < 0) {
        LOGE("bind 127.0.0.1:%d: %s", NPU_TCP_PORT, strerror(errno));
        close(lfd);
        return nullptr;
    }
    listen(lfd, 8);
    g_listen_fd = lfd;
    LOGI("listening on 127.0.0.1:%d", NPU_TCP_PORT);
#endif

    while (g_running) {
        int cfd = accept(lfd, nullptr, nullptr);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            LOGE("accept: %s", strerror(errno));
            break;
        }
        /* only our own uid or the whitelisted Termux uid may talk to us */
        struct ucred cred; socklen_t cl = sizeof cred;
        if (getsockopt(cfd, SOL_SOCKET, SO_PEERCRED, &cred, &cl) == 0) {
            /* on AF_INET this kernel reports uid == -1; only enforce the
             * uid check when a real credential is available */
            if (cred.uid != (uid_t)-1 &&
                cred.uid != getuid() &&
                cred.uid != (uid_t)g_allowed_peer_uid) {
                LOGE("rejected uid %d", cred.uid);
                close(cfd);
                continue;
            }
        }
        pthread_t t;
        ConnCtx *ctx = new ConnCtx{cfd};
        pthread_create(&t, nullptr, conn_thread, ctx);
        pthread_detach(t);
    }
    close(lfd);
    g_listen_fd = -1;
    return nullptr;
}

/* ---- JNI entry points from NpuService -------------------------------- */

extern "C" JNIEXPORT jboolean JNICALL
Java_com_termux_npu_NpuBridge_startIpcServer(JNIEnv *env, jobject thiz,
                                             jobject callback, jint allowed_uid) {
    if (g_running) return JNI_TRUE;
    g_allowed_peer_uid = (int)allowed_uid;
    env->GetJavaVM(&g_vm);
    g_callback = env->NewGlobalRef(callback);
    jclass cls = env->GetObjectClass(g_callback);
    g_cb_dispatch = env->GetMethodID(cls, "onEvent", "(ILjava/lang/String;)V");
    g_running = 1;
    pthread_t t;
    pthread_create(&t, nullptr, listen_thread, nullptr);
    pthread_detach(t);
    return JNI_TRUE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_termux_npu_NpuBridge_probeBackendsJson(JNIEnv *env, jobject) {
    NpuBackendInfo infos[8];
    int n = npu_backend_probe(infos, 8);
    std::string out = "[";
    for (int i = 0; i < n; i++) {
        char buf[768];
        snprintf(buf, sizeof buf,
            "%s{\"backend\":\"%s\",\"name\":\"%s\",\"available\":%s,\"detail\":\"%s\"}",
            i ? "," : "", infos[i].backend, infos[i].name,
            infos[i].available ? "true" : "false",
            json_escape(infos[i].detail).c_str());
        out += buf;
    }
    out += "]";
    return env->NewStringUTF(out.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_termux_npu_NpuBridge_setAuthToken(JNIEnv *env, jobject, jstring jtoken) {
    if (!jtoken) { g_auth_token.clear(); return; }
    const char *s = env->GetStringUTFChars(jtoken, nullptr);
    if (s) {
        g_auth_token = s;
        env->ReleaseStringUTFChars(jtoken, s);
    }
    LOGI("auth token set (%zu chars)", g_auth_token.size());
}

/* Probe the vendor DSP path.  Apps cannot open /dev/fastrpc-cdsp directly
 * (they only have ioctl/read on it); libcdsprpc.so falls back to the
 * vendor.qti.hardware.dsp.IDspService HAL, which opens the node and hands
 * the fd back.  This probe only checks that the HAL fallback + unsigned PD
 * request work from our process, without any DSP skeleton. */
extern "C" JNIEXPORT jstring JNICALL
Java_com_termux_npu_NpuBridge_probeDsp(JNIEnv *env, jobject) {
    char out[512];
    void *lib = dlopen("libcdsprpc.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        snprintf(out, sizeof out, "dlopen libcdsprpc.so failed: %s", dlerror());
        return env->NewStringUTF(out);
    }
    typedef int (*session_control_fn)(uint32_t, void *, uint32_t);
    session_control_fn sc = (session_control_fn)dlsym(lib, "remote_session_control");
    if (!sc) {
        snprintf(out, sizeof out, "dlsym remote_session_control failed");
        return env->NewStringUTF(out);
    }
    struct { int domain; int enable; } ctl = { 3, 1 };  /* CDSP, enable */
    int rc = sc(2 /* DSPRPC_CONTROL_UNSIGNED_MODULE */, &ctl, sizeof ctl);
    snprintf(out, sizeof out,
             "remote_session_control(UNSIGNED_MODULE, cdsp) = 0x%x", (unsigned)rc);
    return env->NewStringUTF(out);
}

extern "C" JNIEXPORT void JNICALL
Java_com_termux_npu_NpuBridge_setAdspPath(JNIEnv *env, jobject, jstring jdir) {
    if (!jdir) return;
    const char *dir = env->GetStringUTFChars(jdir, nullptr);
    if (!dir) return;
    std::string path = std::string(dir) +
        ";/vendor/dsp/cdsp;/vendor/lib/rfsa/adsp;/vendor/dsp;/system/lib/rfsa/adsp";
    setenv("ADSP_LIBRARY_PATH", path.c_str(), 1);
    setenv("DSP_LIBRARY_PATH", path.c_str(), 1);
    LOGI("ADSP_LIBRARY_PATH=%s", path.c_str());
    env->ReleaseStringUTFChars(jdir, dir);
}

extern "C" JNIEXPORT void JNICALL
Java_com_termux_npu_NpuBridge_stopIpcServer(JNIEnv *, jobject) {
    g_running = 0;
    if (g_listen_fd >= 0) { shutdown(g_listen_fd, SHUT_RDWR); }
}

/* ---- standalone mode ---------------------------------------------------
 * Same server compiled as an executable for running directly inside the
 * Termux environment (plan B: no APK, same uid by construction, abstract
 * socket fully available).  Used for debugging and for devices where the
 * shared-userId signing dance is impractical.
 *   build: clang++ -std=c++17 npu_ipc_server.cpp npu_backend_*.cpp \
 *          npu_frame.c -o npu-server -lpthread -llog -DSTANDALONE
 *   run:   ./npu-server &      (then: termux-npu ping)
 */
#ifdef STANDALONE
#include <signal.h>

static void on_sigint(int) { g_running = 0; if (g_listen_fd >= 0) shutdown(g_listen_fd, SHUT_RDWR); }

int main() {
    signal(SIGINT, on_sigint);
    signal(SIGTERM, on_sigint);
    g_running = 1;
    listen_thread(nullptr);
    return 0;
}
#endif /* STANDALONE */
