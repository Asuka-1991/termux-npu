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
/* frame codec shared by app-side JNI server and termux client */
#include "npu_ipc.h"
#include <sys/socket.h>
#include <sys/un.h>
#include <errno.h>
#include <unistd.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void put_le32(uint8_t *p, uint32_t v) {
    p[0]=v&0xff; p[1]=(v>>8)&0xff; p[2]=(v>>16)&0xff; p[3]=(v>>24)&0xff;
}
static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}
static void put_le16(uint8_t *p, uint16_t v){ p[0]=v&0xff; p[1]=(v>>8)&0xff; }
static uint16_t get_le16(const uint8_t *p){ return (uint16_t)(p[0] | (p[1]<<8)); }

int npu_send_frame(int fd, uint16_t type, uint32_t flags, uint32_t stream_id,
                   const void *payload, uint32_t len,
                   const int *fds, int nfds) {
    uint8_t hdr[24];
    put_le32(hdr+0, NPU_MAGIC);
    put_le16(hdr+4, NPU_VERSION);
    put_le16(hdr+6, type);
    put_le32(hdr+8, flags);
    put_le32(hdr+12, stream_id);
    put_le32(hdr+16, len);
    put_le32(hdr+20, 0);

    struct iovec iov[2];
    int niov = 0;
    iov[niov].iov_base = hdr;   iov[niov].iov_len = 24; niov++;
    if (len && payload) { iov[niov].iov_base=(void*)payload; iov[niov].iov_len=len; niov++; }

    char cbuf[CMSG_SPACE(sizeof(int)*8)];
    struct msghdr msg; memset(&msg,0,sizeof msg);
    msg.msg_iov = iov; msg.msg_iovlen = niov;
    if (fds && nfds > 0) {
        msg.msg_control = cbuf;
        msg.msg_controllen = CMSG_SPACE(sizeof(int)*nfds);
        struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
        cm->cmsg_level = SOL_SOCKET;
        cm->cmsg_type  = SCM_RIGHTS;
        cm->cmsg_len   = CMSG_LEN(sizeof(int)*nfds);
        memcpy(CMSG_DATA(cm), fds, sizeof(int)*nfds);
    }
    ssize_t n = sendmsg(fd, &msg, MSG_NOSIGNAL);
    return n < 0 ? -errno : 0;
}

int npu_recv_frame(int fd, npu_frame_hdr_t *hdr, void **payload,
                   int *out_fds, int max_fds, int *out_nfds) {
    uint8_t hdrbuf[24];
    ssize_t n;
    size_t got = 0;
    while (got < 24) {
        n = recv(fd, hdrbuf + got, 24 - got, 0);
        if (n <= 0) return n == 0 ? -ECONNRESET : -errno;
        got += (size_t)n;
    }
    if (get_le32(hdrbuf) != NPU_MAGIC) return -EPROTO;
    hdr->magic      = get_le32(hdrbuf+0);
    hdr->version    = get_le16(hdrbuf+4);
    hdr->type       = get_le16(hdrbuf+6);
    hdr->flags      = get_le32(hdrbuf+8);
    hdr->stream_id  = get_le32(hdrbuf+12);
    hdr->payload_len= get_le32(hdrbuf+16);
    hdr->reserved   = get_le32(hdrbuf+20);

    uint8_t *buf = NULL;
    if (hdr->payload_len) {
        if (hdr->payload_len > 512u*1024u*1024u) return -EOVERFLOW;
        buf = (uint8_t*)malloc(hdr->payload_len);
        if (!buf) return -ENOMEM;
        got = 0;
        while (got < hdr->payload_len) {
            n = recv(fd, buf + got, hdr->payload_len - got, 0);
            if (n <= 0) { free(buf); return n == 0 ? -ECONNRESET : -errno; }
            got += (size_t)n;
        }
    }
    /* drain any fds sent in a separate ancillary segment */
    if (out_nfds) *out_nfds = 0;
    if (hdr->flags & NPU_FLAG_HAS_FD) {
        uint8_t cbuf[256];
        struct iovec iov; iov.iov_base = buf ? (void*)buf : hdrbuf; /* peek not ideal; fds typically arrive with first byte of payload */
        struct msghdr msg; memset(&msg,0,sizeof msg);
        iov.iov_len = 0;
        msg.msg_iov = &iov; msg.msg_iovlen = 1;
        msg.msg_control = cbuf; msg.msg_controllen = sizeof cbuf;
        recvmsg(fd, &msg, MSG_PEEK | MSG_DONTWAIT); /* best effort; JNI layer does full fd recv */
        (void)msg;
    }
    *payload = buf;
    return (int)hdr->payload_len;
}

int npu_connect(const char *addr, int *out_fd) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -errno;
    struct sockaddr_un sa; memset(&sa,0,sizeof sa);
    sa.sun_family = AF_UNIX;
    size_t alen = strlen(addr);
    if (addr[0] == '@') {
        /* abstract namespace: sun_path[0] must be NUL; name excludes the
         * sentinel NUL — addr+1 is the name itself */
        size_t nlen = alen - 1;   /* strip '@' */
        if (nlen > sizeof(sa.sun_path)-1) { close(fd); return -ENAMETOOLONG; }
        memcpy(sa.sun_path+1, addr+1, nlen);
        socklen_t sl = offsetof(struct sockaddr_un, sun_path) + 1 + nlen;
        if (connect(fd, (struct sockaddr*)&sa, sl) < 0) { int e=errno; close(fd); return -e; }
    } else {
        if (alen >= sizeof(sa.sun_path)) { close(fd); return -ENAMETOOLONG; }
        memcpy(sa.sun_path, addr, alen+1);
        if (connect(fd, (struct sockaddr*)&sa, sizeof sa) < 0) { int e=errno; close(fd); return -e; }
    }
    *out_fd = fd;
    return 0;
}

const char *npu_strerror(int err) {
    switch (err) {
    case NPU_ERR_NONE: return "ok";
    case NPU_ERR_BAD_FRAME: return "bad frame";
    case NPU_ERR_NO_BACKEND: return "no suitable NPU backend";
    case NPU_ERR_BACKEND_FAIL: return "backend failure";
    case NPU_ERR_MODEL_OPEN: return "cannot open model";
    case NPU_ERR_BAD_GRAPH: return "bad graph id";
    case NPU_ERR_BAD_TENSOR: return "bad tensor";
    case NPU_ERR_OOM: return "out of memory";
    case NPU_ERR_BUSY: return "device busy";
    case NPU_ERR_UNSUPPORTED: return "unsupported";
    default: return "internal error";
    }
}
