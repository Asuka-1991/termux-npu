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
 * npu_backend_nnapi.cpp - NNAPI fallback backend.
 *
 * Android 16 (API 36) removed NNAPI from the platform: the NDK header
 * remains but libneuralnetworks.so is gone on those devices.  Every call
 * below is resolved via dlsym at runtime so this TU links on any SDK and
 * cleanly reports NPU_ERR_NO_BACKEND on Android 16+.
 */
#include "npu_backend.h"
#include <android/NeuralNetworks.h>
#include <dlfcn.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <android/log.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "NpuNnapi", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NpuNnapi", __VA_ARGS__)

struct NnapiGraph {
    ANeuralNetworksModel *model = nullptr;
    ANeuralNetworksCompilation *comp = nullptr;
    ANeuralNetworksEvent *event = nullptr;
    NpuGraphMeta meta{};
    uint32_t in_bytes = 0, out_bytes = 0;
};

static int64_t now_us() {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static void set_shape(NpuIoMeta &m, const char *name, const char *dtype, int b, int c, int h, int w) {
    snprintf(m.name, sizeof m.name, "%s", name);
    snprintf(m.dtype, sizeof m.dtype, "%s", dtype);
    m.shape[0]=b; m.shape[1]=c; m.shape[2]=h; m.shape[3]=w;
}

/* ---- runtime symbol table (libneuralnetworks.so) --------------------- */
namespace {
struct NnApi {
    void *lib = nullptr;
    int32_t (*Model_create)(ANeuralNetworksModel**) = nullptr;
    void (*Model_free)(ANeuralNetworksModel*) = nullptr;
    int32_t (*Model_addOperand)(ANeuralNetworksModel*, const ANeuralNetworksOperandType*) = nullptr;
    int32_t (*Model_addOperation)(ANeuralNetworksModel*, ANeuralNetworksOperationType, uint32_t, const uint32_t*, uint32_t, const uint32_t*) = nullptr;
    int32_t (*Model_identifyInputsAndOutputs)(ANeuralNetworksModel*, uint32_t, const uint32_t*, uint32_t, const uint32_t*) = nullptr;
    int32_t (*Model_finish)(ANeuralNetworksModel*) = nullptr;
    int32_t (*Compilation_create)(ANeuralNetworksModel*, ANeuralNetworksCompilation**) = nullptr;
    void (*Compilation_free)(ANeuralNetworksCompilation*) = nullptr;
    int32_t (*Compilation_setPreference)(ANeuralNetworksCompilation*, int32_t) = nullptr;
    int32_t (*Compilation_finish)(ANeuralNetworksCompilation*) = nullptr;
    int32_t (*Execution_create)(ANeuralNetworksCompilation*, ANeuralNetworksExecution**) = nullptr;
    void (*Execution_free)(ANeuralNetworksExecution*) = nullptr;
    int32_t (*Execution_setInput)(ANeuralNetworksExecution*, int32_t, const ANeuralNetworksOperandType*, const void*, size_t) = nullptr;
    int32_t (*Execution_setOutput)(ANeuralNetworksExecution*, int32_t, const ANeuralNetworksOperandType*, void*, size_t) = nullptr;
    int32_t (*Execution_startCompute)(ANeuralNetworksExecution*, ANeuralNetworksEvent**) = nullptr;
    int32_t (*Event_wait)(ANeuralNetworksEvent*, uint64_t) = nullptr;
    void (*Event_free)(ANeuralNetworksEvent*) = nullptr;

    bool ok() const { return lib != nullptr; }
};

NnApi g_nn;
bool g_probed = false;

#define SYM(field, name) \
    g_nn.field = (decltype(g_nn.field))dlsym(lib, name)

bool probe() {
    if (g_probed) return g_nn.ok();
    g_probed = true;
    void *lib = dlopen("libneuralnetworks.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        LOGI("libneuralnetworks.so not present (Android 16+); nnapi unavailable");
        return false;
    }
    g_nn.lib = lib;
    SYM(Model_create, "ANeuralNetworksModel_create");
    SYM(Model_free, "ANeuralNetworksModel_free");
    SYM(Model_addOperand, "ANeuralNetworksModel_addOperand");
    SYM(Model_addOperation, "ANeuralNetworksModel_addOperation");
    SYM(Model_identifyInputsAndOutputs, "ANeuralNetworksModel_identifyInputsAndOutputs");
    SYM(Model_finish, "ANeuralNetworksModel_finish");
    SYM(Compilation_create, "ANeuralNetworksCompilation_create");
    SYM(Compilation_free, "ANeuralNetworksCompilation_free");
    SYM(Compilation_setPreference, "ANeuralNetworksCompilation_setPreference");
    SYM(Compilation_finish, "ANeuralNetworksCompilation_finish");
    SYM(Execution_create, "ANeuralNetworksExecution_create");
    SYM(Execution_free, "ANeuralNetworksExecution_free");
    SYM(Execution_setInput, "ANeuralNetworksExecution_setInput");
    SYM(Execution_setOutput, "ANeuralNetworksExecution_setOutput");
    SYM(Execution_startCompute, "ANeuralNetworksExecution_startCompute");
    SYM(Event_wait, "ANeuralNetworksEvent_wait");
    SYM(Event_free, "ANeuralNetworksEvent_free");
    return true;
}
#undef SYM
} // namespace

extern "C" int nnapi_load(const char *path, NpuGraphHandle *out) {
    if (!probe()) return NPU_ERR_NO_BACKEND;
    (void)path; /* skeleton: validates pipeline with a demo RELU graph */
    NnApi &nn = g_nn;

    /* Android 16+ reality check (verified on a live SM8750 / Android 17
     * device): libneuralnetworks.so is still present in the
     * com.android.neuralnetworks APEX but behaves as a functional stub —
     * every Model_addOperand is a no-op returning 0, and any model build
     * fails with BAD_STATE.  Real inference is impossible, so we gate the
     * backend off rather than report a confusing backend failure.
     * Detection: two addOperand calls MUST return distinct indices. */
    {
        NnapiGraph *t = new NnapiGraph();
        if (nn.Model_create(&t->model) == ANEURALNETWORKS_NO_ERROR) {
            uint32_t d[1] = {4};
            ANeuralNetworksOperandType ty{ANEURALNETWORKS_TENSOR_FLOAT32, 1, d, 0, 0};
            int32_t a = nn.Model_addOperand(t->model, &ty);
            int32_t b = nn.Model_addOperand(t->model, &ty);
            nn.Model_free(t->model);
            delete t;
            if (a == b) {
                LOGI("nnapi stub detected (addOperand %d == %d); Android 16+ "
                     "removed real NNAPI — use mnn/qnn/litert backends", a, b);
                return NPU_ERR_NO_BACKEND;
            }
        }
    }

    NnapiGraph *g = new NnapiGraph();
    int32_t rc = nn.Model_create(&g->model);
    if (rc != ANEURALNETWORKS_NO_ERROR) { delete g; return NPU_ERR_BACKEND_FAIL; }

    uint32_t dims[2] = {1, 256};
    ANeuralNetworksOperandType f32{ANEURALNETWORKS_TENSOR_FLOAT32, 2, dims, 0, 0};
    int32_t idx_in  = nn.Model_addOperand(g->model, &f32);
    int32_t idx_out = nn.Model_addOperand(g->model, &f32);
    if (idx_in < 0 || idx_out < 0) {
        LOGE("Model_addOperand failed: in=%d out=%d", idx_in, idx_out);
        nn.Model_free(g->model); delete g; return NPU_ERR_BACKEND_FAIL;
    }
    uint32_t op_in = (uint32_t)idx_in, op_out = (uint32_t)idx_out;
    int32_t rc2 = nn.Model_addOperation(g->model, ANEURALNETWORKS_RELU, 1, &op_in, 1, &op_out);
    if (rc2 != ANEURALNETWORKS_NO_ERROR) {
        LOGE("Model_addOperation failed: %d", rc2);
        nn.Model_free(g->model); delete g; return NPU_ERR_BACKEND_FAIL;
    }
    rc2 = nn.Model_identifyInputsAndOutputs(g->model, 1, &op_in, 1, &op_out);
    if (rc2 != ANEURALNETWORKS_NO_ERROR) {
        LOGE("Model_identifyInputsAndOutputs failed: %d", rc2);
        nn.Model_free(g->model); delete g; return NPU_ERR_BACKEND_FAIL;
    }
    int32_t rc3 = nn.Model_finish(g->model);
    if (rc3 != ANEURALNETWORKS_NO_ERROR) {
        LOGE("Model_finish failed: %d", rc3);
        nn.Model_free(g->model); delete g; return NPU_ERR_BACKEND_FAIL;
    }
    rc = nn.Compilation_create(g->model, &g->comp);
    if (rc != ANEURALNETWORKS_NO_ERROR) {
        LOGE("Compilation_create failed: %d", rc);
        nn.Model_free(g->model); delete g; return NPU_ERR_BACKEND_FAIL;
    }
    nn.Compilation_setPreference(g->comp, ANEURALNETWORKS_PREFER_LOW_POWER);
    nn.Compilation_finish(g->comp);

    set_shape(g->meta.input,  "input",  "float32", 1, 256, 1, 1);
    set_shape(g->meta.output, "output", "float32", 1, 256, 1, 1);
    g->in_bytes = g->out_bytes = 256 * 4;
    *out = (NpuGraphHandle)g;
    LOGI("nnapi graph ready");
    return 0;
}

extern "C" int nnapi_execute_full(NpuGraphHandle gh, NpuTensor *inputs, int n_in,
                                  NpuTensor *outputs, int n_out) {
    NnApi &nn = g_nn;
    NnapiGraph *g = (NnapiGraph*)gh;
    if (!g || !g->comp) return NPU_ERR_BAD_GRAPH;
    if (n_in < 1 || n_out < 1) return NPU_ERR_BAD_TENSOR;

    ANeuralNetworksExecution *exec = nullptr;
    int rc = nn.Execution_create(g->comp, &exec);
    if (rc != ANEURALNETWORKS_NO_ERROR) return NPU_ERR_BACKEND_FAIL;
    nn.Execution_setInput(exec, 0, nullptr, inputs[0].data, inputs[0].size);
    nn.Execution_setOutput(exec, 0, nullptr, outputs[0].data, outputs[0].size);
    nn.Execution_startCompute(exec, &g->event);
    nn.Event_wait(g->event, UINT64_MAX);
    nn.Execution_free(exec);

    outputs[0].exec_us = 0; /* caller measures end-to-end */
    snprintf(outputs[0].name, sizeof outputs[0].name, "output");
    outputs[0].size = g->out_bytes;
    return 0;
}

extern "C" void nnapi_full_meta(NpuGraphHandle gh, NpuGraphMeta *meta) {
    NnapiGraph *g = (NnapiGraph*)gh;
    if (g) *meta = g->meta; else memset(meta, 0, sizeof *meta);
}
extern "C" size_t nnapi_usage_bytes(NpuGraphHandle gh) {
    NnapiGraph *g = (NnapiGraph*)gh;
    return g ? (size_t)(g->in_bytes + g->out_bytes) : 0;
}
extern "C" int nnapi_unload(NpuGraphHandle gh) {
    NnApi &nn = g_nn;
    NnapiGraph *g = (NnapiGraph*)gh;
    if (!g) return NPU_ERR_BAD_GRAPH;
    if (g->event) nn.Event_free(g->event);
    if (g->comp)  nn.Compilation_free(g->comp);
    if (g->model) nn.Model_free(g->model);
    delete g;
    return 0;
}
