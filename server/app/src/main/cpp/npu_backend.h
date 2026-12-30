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
/* npu_backend.h - backend-agnostic NPU abstraction used by the IPC server */
#ifndef NPU_BACKEND_H
#define NPU_BACKEND_H

#include <stdint.h>
#include <stddef.h>
#include "npu_ipc.h"   /* NPU_ERR_* error codes */

#ifdef __cplusplus
extern "C" {
#endif

typedef void *NpuGraphHandle;

typedef struct npu_io_meta {
    char name[64];
    char dtype[16];
    int  shape[4];
} NpuIoMeta;

typedef struct npu_tensor {
    char     name[64];
    char     dtype[16];
    int      shape[4];
    void    *data;
    uint32_t size;
    int64_t  exec_us;   /* out: execution time */
} NpuTensor;

typedef struct npu_backend_info {
    char backend[32];
    char chipset[64];
    char name[128];
    char soc_generation[32];
    int  available;
    char detail[256];
} NpuBackendInfo;

/* full NpuIoMeta with both input and output for the LOAD_MODEL_OK reply */
typedef struct npu_graph_meta {
    NpuIoMeta input;
    NpuIoMeta output;
} NpuGraphMeta;

/* flattened view for the LOAD_MODEL_OK JSON reply */
typedef struct npu_meta_shim {
    const char *input_name;  const char *input_dtype;  int input_shape[4];
    const char *output_name; const char *output_dtype; int output_shape[4];
} NpuMetaShim;

int  npu_backend_probe(NpuBackendInfo *out, int max);
int  npu_backend_load(const char *backend, const char *path, NpuGraphHandle *out);
/* Extended load with optional backend-specific options.  Currently "perf"
 * (low|high) is understood by qnn; other backends ignore it. */
int  npu_backend_load_ex(const char *backend, const char *path,
                         const char *perf, NpuGraphHandle *out);
void npu_graph_full_meta(NpuGraphHandle g, NpuGraphMeta *meta);
size_t npu_graph_usage_bytes(NpuGraphHandle g);
int  npu_graph_execute(NpuGraphHandle g, NpuTensor *inputs, int n_in,
                       NpuTensor *outputs, int n_out);
int  npu_graph_unload(NpuGraphHandle g);

#ifdef __cplusplus
}
#endif
#endif
