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
#ifndef NPU_CLIENT_H
#define NPU_CLIENT_H
#include "npu_ipc.h"

int npu_client_connect(int *out_fd);
int npu_client_handshake(int fd, char **server_info_json);
/* wake the app through `am broadcast` and hand it the auth token */
void npu_client_wake(void);

/* convenience one-shot: connect + JSON request + wait reply, returns
 * reply payload (malloc'd) or NULL */
void *npu_client_rpc(int *fdp, uint16_t type, uint32_t stream,
                     const void *payload, uint32_t len, uint16_t *reply_type);
#endif
