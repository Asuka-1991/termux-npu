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
 * npu_llm.cpp - minimal MNN-LLM session wrapper used by the RPC server.
 *
 * The model directory is a MNN-LLM package (config.json + llm_config.json +
 * llm.mnn + llm.mnn.weight + tokenizer.txt).  config.json must select
 * "backend_type": "hexagon" to run on the cDSP; otherwise MNN falls back to
 * CPU.
 */
#include <MNN/llm/llm.hpp>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <android/log.h>

#define LLOGI(...) __android_log_print(ANDROID_LOG_INFO,  "NpuLlm", __VA_ARGS__)
#define LLOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NpuLlm", __VA_ARGS__)

namespace {
struct Entry {
    std::string dir;
    MNN::Transformer::Llm *llm = nullptr;
};
std::map<int, Entry> g_sessions;
int g_next_id = 1;
std::mutex g_mutex;
} // namespace

struct NpuLlmResult {
    std::string text;
    int prompt_tokens = 0;
    int gen_tokens = 0;
    long long prefill_us = 0;
    long long decode_us = 0;
    long long ttfa_us = 0;
    int status = -1;
};

extern "C" int npu_llm_load(const char *dir, int *out_id) {
    std::string d = dir ? dir : "";
    if (d.empty()) return -1;
    std::string cfg = d + "/config.json";
    LLOGI("LLM load: %s", cfg.c_str());
    MNN::Transformer::Llm *llm = MNN::Transformer::Llm::createLLM(cfg);
    if (!llm) { LLOGE("createLLM failed: %s", cfg.c_str()); return -1; }
    if (!llm->load()) {
        LLOGE("llm->load() failed: %s", cfg.c_str());
        MNN::Transformer::Llm::destroy(llm);
        return -1;
    }
    std::lock_guard<std::mutex> lk(g_mutex);
    int id = g_next_id++;
    g_sessions[id] = Entry{d, llm};
    *out_id = id;
    LLOGI("LLM loaded: id=%d dir=%s", id, d.c_str());
    return 0;
}

extern "C" int npu_llm_run(int id, const char *prompt, int max_tokens, NpuLlmResult *res) {
    if (!res) return -1;
    MNN::Transformer::Llm *llm = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_sessions.find(id);
        if (it == g_sessions.end() || !it->second.llm) return -2;
        llm = it->second.llm;
    }
    std::ostringstream os;
    LLOGI("LLM run: id=%d max_tokens=%d", id, max_tokens);
    llm->response(std::string(prompt ? prompt : ""), &os, nullptr, max_tokens);
    const MNN::Transformer::LlmContext *ctx = llm->getContext();
    res->text = os.str();
    if (ctx) {
        res->prompt_tokens = ctx->prompt_len;
        res->gen_tokens = ctx->gen_seq_len;
        res->prefill_us = ctx->prefill_us;
        res->decode_us = ctx->decode_us;
        res->ttfa_us = ctx->ttfa_us;
        res->status = (int)ctx->status;
    }
    LLOGI("LLM run done: prompt_tokens=%d gen_tokens=%d prefill_us=%lld decode_us=%lld status=%d",
          res->prompt_tokens, res->gen_tokens, res->prefill_us, res->decode_us, res->status);
    return 0;
}

extern "C" int npu_llm_unload(int id) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_sessions.find(id);
    if (it == g_sessions.end()) return -1;
    if (it->second.llm) MNN::Transformer::Llm::destroy(it->second.llm);
    g_sessions.erase(it);
    return 0;
}
