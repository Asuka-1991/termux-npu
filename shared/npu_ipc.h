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
 * npu_ipc.h - Wire protocol shared by the Termux NPU app (server) and
 * the Termux-side client (libnpuipc / termux-npu CLI).
 *
 * Transport: long-lived SOCK_SEQPACKET or SOCK_STREAM unix socket in the
 * ABSTRACT namespace ("@termux.npu"), falling back to a filesystem socket
 * at $PREFIX/var/run/npu.sock.  Both endpoints run under the same uid
 * (android:sharedUserId="com.termux"), so both namespaces are reachable.
 *
 * Design goals (see docs/PROTOCOL.md):
 *   * one persistent connection, request/response multiplexed by stream id
 *   * control-plane messages carry JSON, data-plane tensors never do
 *   * large I/O via SCM_RIGHTS fd passing (memfd / ashmem) => zero copy
 */
#ifndef NPU_IPC_H
#define NPU_IPC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NPU_MAGIC       0x4E505553u   /* "NPUS" */
#define NPU_VERSION     1u

/* frame header: 24 bytes, little-endian, no padding required fields */
typedef struct npu_frame_hdr {
    uint32_t magic;       /* NPU_MAGIC */
    uint16_t version;     /* NPU_VERSION */
    uint16_t type;        /* npu_msg_type */
    uint32_t flags;       /* npu_frame_flags */
    uint32_t stream_id;   /* request/response pairing, 0 = server events */
    uint32_t payload_len; /* bytes following this header */
    uint32_t reserved;
} npu_frame_hdr_t;

enum npu_msg_type {
    /* control plane (JSON payload) */
    NPU_MSG_HANDSHAKE      = 1,  /* c->s: client hello      */
    NPU_MSG_HANDSHAKE_ACK  = 2,  /* s->c: server caps       */
    NPU_MSG_LIST_DEVICES   = 3,
    NPU_MSG_DEVICE_INFO    = 4,
    NPU_MSG_LIST_BACKENDS  = 5,
    NPU_MSG_BACKEND_INFO   = 6,
    /* model lifecycle */
    NPU_MSG_LOAD_MODEL     = 10, /* JSON: backend, path, io meta */
    NPU_MSG_LOAD_MODEL_OK  = 11, /* JSON: graph_id, io meta      */
    NPU_MSG_UNLOAD_MODEL   = 12,
    NPU_MSG_OK             = 13,
    /* inference */
    NPU_MSG_RUN            = 20, /* JSON meta + optional inline blob */
    NPU_MSG_RUN_EVENT      = 21, /* s->c streaming chunk / token     */
    NPU_MSG_RUN_DONE       = 22, /* JSON summary (timings, shape)    */
    /* LLM (MNN-LLM runtime) */
    NPU_MSG_LLM_LOAD       = 40, /* JSON: dir (model dir)            */
    NPU_MSG_LLM_LOAD_OK    = 41, /* JSON: llm_id                     */
    NPU_MSG_LLM_RUN        = 42, /* JSON: llm_id, prompt, max_tokens */
    NPU_MSG_LLM_RESULT     = 43, /* JSON: text + timings             */
    NPU_MSG_LLM_UNLOAD     = 44,
    /* fd-passing data plane */
    NPU_MSG_FD_REQUEST     = 30, /* ask server to alloc memfd of size N */
    NPU_MSG_FD_OFFER       = 31, /* fd attached via SCM_RIGHTS          */
    /* errors & lifecycle */
    NPU_MSG_ERROR          = 100,
    NPU_MSG_PING           = 101,
    NPU_MSG_PONG           = 102,
    NPU_MSG_SHUTDOWN       = 103,
};

enum npu_frame_flags {
    NPU_FLAG_NONE          = 0,
    NPU_FLAG_JSON          = 1 << 0,  /* payload is UTF-8 JSON    */
    NPU_FLAG_HAS_FD        = 1 << 1,  /* ancillary fd attached    */
    NPU_FLAG_LAST          = 1 << 2,  /* final chunk of a stream  */
    NPU_FLAG_INLINE_BLOB   = 1 << 3,  /* raw tensor after JSON    */
};

/* error codes carried in NPU_MSG_ERROR JSON as "code" */
enum npu_err {
    NPU_ERR_NONE        = 0,
    NPU_ERR_BAD_FRAME   = 1,
    NPU_ERR_NO_BACKEND  = 2,
    NPU_ERR_BACKEND_FAIL= 3,
    NPU_ERR_MODEL_OPEN  = 4,
    NPU_ERR_BAD_GRAPH   = 5,
    NPU_ERR_BAD_TENSOR  = 6,
    NPU_ERR_OOM         = 7,
    NPU_ERR_BUSY        = 8,
    NPU_ERR_UNSUPPORTED = 9,
    NPU_ERR_INTERNAL    = 10,
};

/* ---- client-side helpers (libnpuipc) ------------------------------- */

/* returns 0 on success; socket fd stored in *out_fd */
int npu_connect(const char *addr /* "@termux.npu" or path */, int *out_fd);

/* blocking send of one frame; returns 0 or -errno */
int npu_send_frame(int fd, uint16_t type, uint32_t flags, uint32_t stream_id,
                   const void *payload, uint32_t len,
                   const int *fds, int nfds);

/* blocking recv of one frame (header + payload malloc'd into *payload,
 * caller frees). fds received via SCM_RIGHTS are returned in out_fds[]
 * (up to max_fds), count in *out_nfds.  returns payload_len or -errno */
int npu_recv_frame(int fd, npu_frame_hdr_t *hdr, void **payload,
                   int *out_fds, int max_fds, int *out_nfds);

const char *npu_strerror(int err);

#ifdef __cplusplus
}
#endif
#endif /* NPU_IPC_H */
