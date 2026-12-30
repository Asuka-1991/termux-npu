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
#ifndef NPU_LLM_H
#define NPU_LLM_H
#include <string>

struct NpuLlmResult {
    std::string text;
    int prompt_tokens = 0;
    int gen_tokens = 0;
    long long prefill_us = 0;
    long long decode_us = 0;
    long long ttfa_us = 0;
    int status = -1;
};

extern "C" int npu_llm_load(const char *dir, int *out_id);
extern "C" int npu_llm_run(int id, const char *prompt, int max_tokens, NpuLlmResult *res);
extern "C" int npu_llm_unload(int id);
#endif
