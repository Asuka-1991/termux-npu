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
#include "npu_client.h"
#include <stdlib.h>
#include <string.h>

void *npu_client_rpc(int *fdp, uint16_t type, uint32_t stream,
                     const void *payload, uint32_t len, uint16_t *reply_type) {
    int fd = *fdp;
    int rc = npu_send_frame(fd, type, len ? NPU_FLAG_JSON : 0, stream,
                            payload, len, NULL, 0);
    if (rc) return NULL;
    npu_frame_hdr_t hdr; void *pl = NULL;
    rc = npu_recv_frame(fd, &hdr, &pl, NULL, 0, NULL);
    if (rc < 0) return NULL;
    if (reply_type) *reply_type = hdr.type;
    return pl;
}
