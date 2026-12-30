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
 * npu_backend_mnn.cpp - Alibaba MNN backend via the Module/Express API.
 *
 * Real-device findings (SM8750 / Android 17 / Termux, 2026-12-29):
 *  - Session (V2) API fails on ANY MNN build here: session tensors get no
 *    backend binding (copyFromHostTensor -> bn == nullptr, host() == NULL).
 *  - The Module/Express API works perfectly (verified with a 33MB ESRGAN).
 *  - benchmark/models/*.mnn in the MNN repo are weight-stripped placeholders
 *    ("has no weight or bias... benchmark model") �� use real models.
 *  - Vulkan backend SIGSEGVs inside Termux; OpenCL and CPU are fine.
 *    Backend selection therefore never uses MNN_FORWARD_AUTO.
 *
 * Wire format: input/output are NCHW float32 unless the model's own input
 * config differs; shapes come from Module inputInfo after load.
 */
#include "npu_backend.h"
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <android/log.h>
#include <dlfcn.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "NpuMnn", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NpuMnn", __VA_ARGS__)

static int64_t mnn_now_us() {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* probe entry shared by both build variants */
extern "C" void mnn_probe(NpuBackendInfo *info) {
    memset(info, 0, sizeof *info);
    strcpy(info->backend, "mnn");
    strcpy(info->name, "Alibaba MNN (cpu/opencl; module API)");
    strcpy(info->soc_generation, "generic");
#ifdef HAVE_MNN
    info->available = 1;
    strcpy(info->detail, "libMNN.so linked; module API; mnn/mnncl/mnncpu subtypes");
#else
    void *h = dlopen("libMNN.so", RTLD_NOW | RTLD_LOCAL);
    info->available = h ? 1 : 0;
    if (h) dlclose(h);
    strcpy(info->detail, info->available
        ? "libMNN.so detected; full path requires HAVE_MNN build (-DMNN_DIR)"
        : "bundle MNN into jniLibs to enable (see jniLibs/arm64-v8a/README.md)");
#endif
}

#ifdef HAVE_MNN

#include <MNN/expr/Expr.hpp>
#include <MNN/expr/Module.hpp>
#include <MNN/expr/ExprCreator.hpp>

using namespace MNN;

struct MnnGraph {
    std::shared_ptr<Express::Module> module;
    Express::VARP input;              // persistent input variable
    std::vector<int> in_shape;        // model-own layout
    bool in_nchw = true;
    size_t in_bytes = 0, out_bytes = 0;
    NpuGraphMeta meta{};
    /* cached result for the output-buffer-retry protocol */
    std::vector<float> cached_out;
    int64_t last_exec_us = 0;
    bool retry_pending = false;
};

extern "C" int mnn_load(const char *backend_name, const char *path, NpuGraphHandle *out_g) {
    MnnGraph *g = new MnnGraph();

    Express::Module::Config mcfg;
    mcfg.shapeMutable = true;          // allow dynamic-shape models (ESRGAN)
    Express::Module::BackendInfo binfo;
    const char *sub = backend_name + 3;  /* after "mnn" */
    if      (strcmp(sub, "cl") == 0)  binfo.type = MNN_FORWARD_OPENCL;
    else if (strcmp(sub, "hex") == 0) binfo.type = MNN_FORWARD_HEXAGON;
    else                              binfo.type = MNN_FORWARD_CPU;
    binfo.config = nullptr;
    mcfg.backend = &binfo;

    g->module.reset(Express::Module::load({}, {}, path, &mcfg));
    if (!g->module) { LOGE("Module::load failed: %s", path); delete g; return NPU_ERR_MODEL_OPEN; }

    auto *minfo = g->module->getInfo();
    if (!minfo || minfo->inputs.empty()) { LOGE("no input info"); delete g; return NPU_ERR_BACKEND_FAIL; }
    auto &vi = minfo->inputs[0];
    g->in_shape = vi.dim;
    g->in_nchw  = (vi.order == Express::NCHW);   /* Variable::Info::order */

    /* fill wire metadata; -1 dims mean dynamic -> resolved at run */
    snprintf(g->meta.input.name,  sizeof g->meta.input.name,  "input");
    snprintf(g->meta.output.name, sizeof g->meta.output.name, "output");
    snprintf(g->meta.input.dtype,  sizeof g->meta.input.dtype,  "float32");
    snprintf(g->meta.output.dtype, sizeof g->meta.output.dtype, "float32");
    for (int i = 0; i < 4; i++)
        g->meta.input.shape[i] = i < (int)g->in_shape.size() ? g->in_shape[i] : 1;
    memset(g->meta.output.shape, 0, sizeof g->meta.output.shape);
    g->in_bytes = 0; g->out_bytes = 0;  /* resolved per-run for dynamic models */

    *out_g = (NpuGraphHandle)g;
    LOGI("mnn module loaded: %s (fwd=%d dims=%zu order=%s)", path,
         binfo.type, g->in_shape.size(), g->in_nchw ? "NCHW" : "NHWC");
    return 0;
}

static bool write_input(MnnGraph *g, const NpuTensor &in_t) {
    LOGI("write_input: size=%u shape=[%d,%d,%d,%d]", in_t.size,
         in_t.shape[0], in_t.shape[1], in_t.shape[2], in_t.shape[3]);
    /* resolve dynamic dims from client shape (wire = NCHW always) */
    std::vector<int> shape = g->in_shape;
    bool dyn = false;
    for (auto d : shape) if (d <= 0) dyn = true;
    if (dyn) {
        shape.clear();
        if (g->in_shape.size() == 4) {
            shape = {in_t.shape[0], in_t.shape[1], in_t.shape[2], in_t.shape[3]}; /* NCHW */
        } else {
            for (int i = 0; i < 4 && in_t.shape[i] > 0; i++) shape.push_back(in_t.shape[i]);
        }
        if (shape.empty()) return false;
    }
    size_t elems = 1;
    for (auto d : shape) elems *= (size_t)(d > 0 ? d : 1);
    LOGI("write_input: resolved shape=[%d,%d,%d,%d] elems=%zu want=%zu",
         shape.size() > 0 ? shape[0] : 0, shape.size() > 1 ? shape[1] : 0,
         shape.size() > 2 ? shape[2] : 0, shape.size() > 3 ? shape[3] : 0,
         elems, elems * 4);
    if (in_t.size != elems * 4) {
        LOGE("input size mismatch: got %u want %zu", in_t.size, elems * 4);
        return false;
    }
    g->input = Express::_Input(shape, g->in_nchw ? Express::NCHW : Express::NHWC);
    float *ip = g->input->writeMap<float>();
    if (!ip) { LOGE("writeMap null"); return false; }
    memcpy(ip, in_t.data, in_t.size);
    g->input->unMap();
    return true;
}

extern "C" int mnn_execute_full(NpuGraphHandle gh, NpuTensor *inputs, int n_in,
                                NpuTensor *outputs, int n_out) {
    MnnGraph *g = (MnnGraph*)gh;
    if (!g || !g->module) return NPU_ERR_BAD_GRAPH;
    if (n_in < 1 || n_out < 1) return NPU_ERR_BAD_TENSOR;
    /* retry after BAD_TENSOR: serve the cached result once, without
     * re-running the model.  A fresh call with a new input must NOT reuse
     * a previous result, so the cache only lives for one retry. */
    if (g->retry_pending && !g->cached_out.empty()) {
        size_t oneed = g->cached_out.size() * 4;
        if (outputs[0].size >= (uint32_t)oneed) {
            memcpy(outputs[0].data, g->cached_out.data(), oneed);
            outputs[0].size = (uint32_t)oneed;
            outputs[0].exec_us = g->last_exec_us;
            snprintf(outputs[0].name, sizeof outputs[0].name, "output");
            snprintf(outputs[0].dtype, sizeof outputs[0].dtype, "float32");
            g->retry_pending = false;
            LOGI("exec ok (cached): out=%zu us=%lld", oneed,
                 (long long)g->last_exec_us);
            return 0;
        }
        return NPU_ERR_BAD_TENSOR;
    }
    g->cached_out.clear();
    g->retry_pending = false;
    if (!write_input(g, inputs[0])) return NPU_ERR_BAD_TENSOR;

    LOGI("pre-forward: cached=%zu input=%p", g->cached_out.size(),
         (void*)g->input.get());
    int64_t t0 = mnn_now_us();
    auto out_varp = g->module->forward(g->input);
    int64_t t1 = mnn_now_us();
    if (out_varp == nullptr) { LOGE("forward returned null"); return NPU_ERR_BACKEND_FAIL; }

    auto *oi = out_varp->getInfo();
    if (!oi) { LOGE("no output info"); return NPU_ERR_BACKEND_FAIL; }
    /* MNN Variable::Info::size is an element count; our wire protocol
     * reports bytes.  (The old code used it as bytes and truncated the
     * output to one quarter for float32.) */
    size_t elements = oi->size;
    size_t oneed = elements * sizeof(float);
    const float *op = out_varp->readMap<float>();
    if (!op) { LOGE("readMap null"); return NPU_ERR_BACKEND_FAIL; }
    /* cache the result before the buffer-size check: a retry after
     * BAD_TENSOR must not re-run the model */
    g->cached_out.assign(op, op + elements);
    g->last_exec_us = t1 - t0;
    if (outputs[0].size < (uint32_t)oneed) {
        outputs[0].size = (uint32_t)oneed;
        outputs[0].exec_us = t1 - t0;
        /* tell client the output shape too */
        for (int i = 0; i < 4; i++)
            outputs[0].shape[i] = i < (int)oi->dim.size() ? oi->dim[i] : 1;
        snprintf(outputs[0].dtype, sizeof outputs[0].dtype, "float32");
        g->retry_pending = true;
        return NPU_ERR_BAD_TENSOR;  /* client retries with bigger buffer */
    }
    memcpy(outputs[0].data, g->cached_out.data(), oneed);
    outputs[0].size = (uint32_t)oneed;
    outputs[0].exec_us = t1 - t0;
    for (int i = 0; i < 4; i++)
        outputs[0].shape[i] = i < (int)oi->dim.size() ? oi->dim[i] : 1;
    snprintf(outputs[0].name, sizeof outputs[0].name, "output");
    snprintf(outputs[0].dtype, sizeof outputs[0].dtype, "float32");
    LOGI("exec ok: in=%u out=%zu us=%lld", inputs[0].size, oneed,
         (long long)(t1 - t0));
    return 0;
}

extern "C" void mnn_full_meta(NpuGraphHandle gh, NpuGraphMeta *meta) {
    MnnGraph *g = (MnnGraph*)gh;
    if (g) *meta = g->meta; else memset(meta, 0, sizeof *meta);
}

extern "C" size_t mnn_usage_bytes(NpuGraphHandle gh) {
    MnnGraph *g = (MnnGraph*)gh;
    return g ? g->in_bytes + g->out_bytes : 0;
}

extern "C" int mnn_unload(NpuGraphHandle gh) {
    MnnGraph *g = (MnnGraph*)gh;
    if (!g) return NPU_ERR_BAD_GRAPH;
    delete g;
    return 0;
}

#else /* !HAVE_MNN skeleton */

extern "C" int mnn_load(const char *backend_name, const char *path, NpuGraphHandle *out_g) {
    (void)backend_name; (void)path; (void)out_g;
    void *h = dlopen("libMNN.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        LOGE("libMNN.so not bundled; add MNN AAR or source build to jniLibs");
        return NPU_ERR_NO_BACKEND;
    }
    dlclose(h);
    return NPU_ERR_UNSUPPORTED;
}
extern "C" int mnn_execute_full(NpuGraphHandle gh, NpuTensor *inputs, int n_in,
                                NpuTensor *outputs, int n_out) {
    (void)gh; (void)inputs; (void)n_in; (void)outputs; (void)n_out;
    return NPU_ERR_UNSUPPORTED;
}
extern "C" void mnn_full_meta(NpuGraphHandle gh, NpuGraphMeta *meta) {
    (void)gh; memset(meta, 0, sizeof *meta);
}
extern "C" size_t mnn_usage_bytes(NpuGraphHandle gh) { (void)gh; return 0; }
extern "C" int mnn_unload(NpuGraphHandle gh) { (void)gh; return 0; }

#endif /* HAVE_MNN */
