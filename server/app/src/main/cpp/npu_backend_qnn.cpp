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
 * npu_backend_qnn.cpp - Qualcomm QNN (QAIRT) HTP backend.
 *
 * Loads a QAIRT context binary directly and executes its first graph.
 * The QAIRT libraries are shipped in the APK (jniLibs) and loaded with
 * dlopen; the HTP DSP skeleton is copied to the app files dir by
 * NpuService and found through ADSP_LIBRARY_PATH.
 */
#include "npu_backend.h"

#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <chrono>
#include <string>
#include <vector>

#include <android/log.h>

#include <QNN/QnnInterface.h>
#include <QNN/QnnLog.h>
#include <QNN/QnnBackend.h>
#include <QNN/QnnDevice.h>
#include <QNN/QnnContext.h>
#include <QNN/QnnGraph.h>
#include <QNN/QnnTypes.h>
#include <QNN/QnnTypeMacros.hpp>
#include <QNN/System/QnnSystemInterface.h>
#include <QNN/System/QnnSystemContext.h>
#include <QNN/HTP/QnnHtpDevice.h>
#include <QNN/HTP/QnnHtpPerfInfrastructure.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "NpuQnn", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NpuQnn", __VA_ARGS__)

namespace {

typedef Qnn_ErrorHandle_t (*QnnInterfaceGetProvidersFn_t)(
        const QnnInterface_t*** providerList, uint32_t* numProviders);
typedef Qnn_ErrorHandle_t (*QnnSystemInterfaceGetProvidersFn_t)(
        const QnnSystemInterface_t*** providerList, uint32_t* numProviders);

void *g_lib_backend = nullptr;
void *g_lib_system = nullptr;
bool g_libs_tried = false;
bool g_libs_ok = false;

QNN_INTERFACE_VER_TYPE g_iface{};
QNN_SYSTEM_INTERFACE_VER_TYPE g_sys{};
Qnn_LogHandle_t g_log = nullptr;
Qnn_BackendHandle_t g_backend = nullptr;
Qnn_DeviceHandle_t g_device = nullptr;
bool g_runtime_tried = false;
bool g_runtime_ok = false;
QnnHtpDevice_PerfInfrastructure_t g_perf_infra{};
bool g_perf_infra_ok = false;

void qnn_log_callback(const char* fmt, QnnLog_Level_t level,
                      uint64_t timestamp, va_list args) {
    (void)timestamp;
    char buf[1024];
    vsnprintf(buf, sizeof buf, fmt, args);
    __android_log_print(ANDROID_LOG_INFO, "NpuQnn", "[log %d] %s", (int)level, buf);
}

bool qnn_load_libs() {
    if (g_libs_tried) return g_libs_ok;
    g_libs_tried = true;

    g_lib_backend = dlopen("libQnnHtp.so", RTLD_NOW | RTLD_GLOBAL);
    if (!g_lib_backend) {
        LOGE("libQnnHtp.so not loaded: %s", dlerror());
        return false;
    }
    g_lib_system = dlopen("libQnnSystem.so", RTLD_NOW | RTLD_LOCAL);
    if (!g_lib_system) {
        LOGE("libQnnSystem.so not loaded: %s", dlerror());
        return false;
    }

    auto getProviders = (QnnInterfaceGetProvidersFn_t)dlsym(g_lib_backend, "QnnInterface_getProviders");
    if (!getProviders) {
        LOGE("QnnInterface_getProviders missing");
        return false;
    }
    QnnInterface_t** providers = nullptr;
    uint32_t numProviders = 0;
    if (QNN_SUCCESS != getProviders((const QnnInterface_t***)&providers, &numProviders)
        || !providers || numProviders == 0) {
        LOGE("QNN interface providers not found");
        return false;
    }
    bool found = false;
    for (uint32_t i = 0; i < numProviders; ++i) {
        auto* p = providers[i];
        if (!p) continue;
        if (p->apiVersion.coreApiVersion.major == QNN_API_VERSION_MAJOR &&
            p->apiVersion.coreApiVersion.minor >= QNN_API_VERSION_MINOR) {
            g_iface = p->QNN_INTERFACE_VER_NAME;
            found = true;
            break;
        }
    }
    if (!found) {
        LOGE("no compatible QNN interface");
        return false;
    }

    auto getSystemProviders = (QnnSystemInterfaceGetProvidersFn_t)dlsym(
            g_lib_system, "QnnSystemInterface_getProviders");
    if (!getSystemProviders) {
        LOGE("QnnSystemInterface_getProviders missing");
        return false;
    }
    QnnSystemInterface_t** sysProviders = nullptr;
    uint32_t numSys = 0;
    if (QNN_SUCCESS != getSystemProviders((const QnnSystemInterface_t***)&sysProviders, &numSys)
        || !sysProviders || numSys == 0) {
        LOGE("QNN system interface providers not found");
        return false;
    }
    bool sysFound = false;
    for (uint32_t i = 0; i < numSys; ++i) {
        auto* p = sysProviders[i];
        if (!p) continue;
        if (p->systemApiVersion.major == QNN_SYSTEM_API_VERSION_MAJOR &&
            p->systemApiVersion.minor >= QNN_SYSTEM_API_VERSION_MINOR) {
            g_sys = p->QNN_SYSTEM_INTERFACE_VER_NAME;
            sysFound = true;
            break;
        }
    }
    if (!sysFound) {
        LOGE("no compatible QNN system interface");
        return false;
    }

    g_libs_ok = true;
    return true;
}

void qnn_init_perf_infra() {
    if (!g_iface.deviceGetInfrastructure || !g_device) {
        LOGE("QNN deviceGetInfrastructure unavailable");
        return;
    }
    QnnDevice_Infrastructure_t device_infra = nullptr;
    Qnn_ErrorHandle_t rc = g_iface.deviceGetInfrastructure(&device_infra);
    if (QNN_SUCCESS != rc || !device_infra) {
        LOGE("QnnDevice_getInfrastructure failed: 0x%llx", (unsigned long long)rc);
        return;
    }
    auto* htp_infra = static_cast<QnnHtpDevice_Infrastructure_t*>(device_infra);
    if (!htp_infra ||
        htp_infra->infraType != QNN_HTP_DEVICE_INFRASTRUCTURE_TYPE_PERF) {
        LOGE("QNN HTP perf infrastructure not reported");
        return;
    }
    g_perf_infra = htp_infra->perfInfra;
    g_perf_infra_ok = g_perf_infra.createPowerConfigId &&
                      g_perf_infra.destroyPowerConfigId &&
                      g_perf_infra.setPowerConfig;
    if (g_perf_infra_ok) {
        LOGI("QNN HTP perf infrastructure available");
    } else {
        LOGE("QNN HTP perf infrastructure is incomplete");
    }
}

bool qnn_runtime_init() {
    if (g_runtime_tried) return g_runtime_ok;
    g_runtime_tried = true;
    if (!qnn_load_libs()) return false;

    if (g_iface.logCreate) {
        if (QNN_SUCCESS != g_iface.logCreate(qnn_log_callback, QNN_LOG_LEVEL_INFO, &g_log)) {
            g_log = nullptr;
        }
    }
    if (!g_iface.backendCreate || !g_iface.contextCreateFromBinary ||
        !g_iface.graphRetrieve || !g_iface.graphExecute) {
        LOGE("QNN interface is missing required functions");
        return false;
    }
    Qnn_ErrorHandle_t rc = g_iface.backendCreate(g_log, nullptr, &g_backend);
    if (QNN_SUCCESS != rc) {
        LOGE("QnnBackend_create failed: 0x%llx", (unsigned long long)rc);
        g_backend = nullptr;
        return false;
    }
    if (g_iface.deviceCreate) {
        rc = g_iface.deviceCreate(g_log, nullptr, &g_device);
        if (QNN_SUCCESS != rc && QNN_DEVICE_ERROR_UNSUPPORTED_FEATURE != rc) {
            LOGE("QnnDevice_create failed: 0x%llx", (unsigned long long)rc);
            g_device = nullptr;
            return false;
        }
        if (QNN_SUCCESS != rc) {
            LOGE("QnnDevice_create unsupported feature: 0x%llx", (unsigned long long)rc);
            g_device = nullptr;
        }
    }
    qnn_init_perf_infra();
    g_runtime_ok = true;
    LOGI("QNN HTP runtime ready");
    return true;
}

const char* qnn_dtype_name(Qnn_DataType_t dt) {
    switch (dt) {
        case QNN_DATATYPE_FLOAT_32: return "float32";
        case QNN_DATATYPE_FLOAT_16: return "float16";
        case QNN_DATATYPE_UINT_8: return "uint8";
        case QNN_DATATYPE_INT_8: return "int8";
        case QNN_DATATYPE_UINT_16: return "uint16";
        case QNN_DATATYPE_INT_16: return "int16";
        case QNN_DATATYPE_INT_32: return "int32";
        case QNN_DATATYPE_UINT_32: return "uint32";
        case QNN_DATATYPE_SFIXED_POINT_8: return "int8";
        case QNN_DATATYPE_UFIXED_POINT_8: return "uint8";
        case QNN_DATATYPE_SFIXED_POINT_16: return "int16";
        case QNN_DATATYPE_UFIXED_POINT_16: return "uint16";
        case QNN_DATATYPE_SFIXED_POINT_32: return "int32";
        case QNN_DATATYPE_UFIXED_POINT_32: return "uint32";
        default: return "unsupported";
    }
}

uint32_t qnn_dtype_size(Qnn_DataType_t dt) {
    switch (dt) {
        case QNN_DATATYPE_FLOAT_32: return 4;
        case QNN_DATATYPE_FLOAT_16: return 2;
        case QNN_DATATYPE_UINT_8:
        case QNN_DATATYPE_INT_8: return 1;
        case QNN_DATATYPE_UINT_16:
        case QNN_DATATYPE_INT_16: return 2;
        case QNN_DATATYPE_INT_32:
        case QNN_DATATYPE_UINT_32: return 4;
        case QNN_DATATYPE_SFIXED_POINT_8:
        case QNN_DATATYPE_UFIXED_POINT_8: return 1;
        case QNN_DATATYPE_SFIXED_POINT_16:
        case QNN_DATATYPE_UFIXED_POINT_16: return 2;
        case QNN_DATATYPE_SFIXED_POINT_32:
        case QNN_DATATYPE_UFIXED_POINT_32: return 4;
        default: return 0;
    }
}

bool clone_qnn_tensor(Qnn_Tensor_t* dst, const Qnn_Tensor_t* src,
                      std::string* name_out) {
    if (!dst || !src) return false;
    memset(dst, 0, sizeof(*dst));
    dst->version = src->version;
    const char* name = QNN_TENSOR_GET_NAME(src);
    if (name) {
        char* dup = strdup(name);
        if (!dup) return false;
        QNN_TENSOR_SET_NAME(dst, dup);
        if (name_out) *name_out = name;
    }
    QNN_TENSOR_SET_ID(dst, QNN_TENSOR_GET_ID(src));
    QNN_TENSOR_SET_TYPE(dst, QNN_TENSOR_GET_TYPE(src));
    QNN_TENSOR_SET_DATA_FORMAT(dst, QNN_TENSOR_GET_DATA_FORMAT(src));
    QNN_TENSOR_SET_DATA_TYPE(dst, QNN_TENSOR_GET_DATA_TYPE(src));
    QNN_TENSOR_SET_QUANT_PARAMS(dst, QNN_TENSOR_GET_QUANT_PARAMS(src));
    uint32_t rank = QNN_TENSOR_GET_RANK(src);
    QNN_TENSOR_SET_RANK(dst, rank);
    QNN_TENSOR_SET_DIMENSIONS(dst, nullptr);
    const uint32_t* dims = QNN_TENSOR_GET_DIMENSIONS(src);
    if (rank > 0 && dims) {
        uint32_t* copy = (uint32_t*)malloc(rank * sizeof(uint32_t));
        if (!copy) return false;
        memcpy(copy, dims, rank * sizeof(uint32_t));
        QNN_TENSOR_SET_DIMENSIONS(dst, copy);
    }
    return true;
}

void free_qnn_tensor(Qnn_Tensor_t* t) {
    if (!t) return;
    if (t->version == QNN_TENSOR_VERSION_1) {
        if (t->v1.name) { free((void*)t->v1.name); t->v1.name = nullptr; }
        if (t->v1.dimensions) { free(t->v1.dimensions); t->v1.dimensions = nullptr; }
    } else if (t->version == QNN_TENSOR_VERSION_2) {
        if (t->v2.name) { free((void*)t->v2.name); t->v2.name = nullptr; }
        if (t->v2.dimensions) { free(t->v2.dimensions); t->v2.dimensions = nullptr; }
    }
}

struct QnnGraphSession {
    Qnn_ContextHandle_t context = nullptr;
    Qnn_GraphHandle_t graph = nullptr;
    char* graph_name = nullptr;
    Qnn_Tensor_t input{};
    Qnn_Tensor_t output{};
    NpuGraphMeta meta{};
    uint32_t input_bytes = 0;
    uint32_t output_bytes = 0;
    Qnn_DataType_t input_dtype = QNN_DATATYPE_UNDEFINED;
    Qnn_DataType_t output_dtype = QNN_DATATYPE_UNDEFINED;
    uint32_t power_config_id = 0;
    bool perf_configured = false;
};

enum class QnnPerfMode { Low, High };

bool qnn_parse_perf_mode(const char* perf, QnnPerfMode* mode) {
    if (!perf || !*perf || strcasecmp(perf, "high") == 0) {
        *mode = QnnPerfMode::High;
        return true;
    }
    if (strcasecmp(perf, "low") == 0) {
        *mode = QnnPerfMode::Low;
        return true;
    }
    return false;
}

bool qnn_apply_perf_mode(QnnGraphSession* s, QnnPerfMode mode) {
    if (!g_perf_infra_ok) {
        LOGE("QNN HTP perf infrastructure unavailable; leaving default power mode");
        return false;
    }
    if (!s->power_config_id) {
        Qnn_ErrorHandle_t rc = g_perf_infra.createPowerConfigId(
                0, 0, &s->power_config_id);
        if (QNN_SUCCESS != rc || !s->power_config_id) {
            LOGE("createPowerConfigId failed: 0x%llx", (unsigned long long)rc);
            s->power_config_id = 0;
            return false;
        }
    }

    const bool high = (mode == QnnPerfMode::High);
    QnnHtpPerfInfrastructure_PowerConfig_t dcvs{};
    dcvs.option = QNN_HTP_PERF_INFRASTRUCTURE_POWER_CONFIGOPTION_DCVS_V3;
    auto& d = dcvs.dcvsV3Config;
    d.contextId = s->power_config_id;
    d.setDcvsEnable = 1;
    d.setSleepLatency = 1;
    d.setSleepDisable = 1;
    d.setBusParams = 1;
    d.setCoreParams = 1;
    if (high) {
        /* Equivalent to the QNN HTP "burst" vote: maximum corners, low
         * sleep latency, sleep disabled and RPC polling on. */
        d.dcvsEnable = 0;
        d.powerMode = QNN_HTP_PERF_INFRASTRUCTURE_POWERMODE_PERFORMANCE_MODE;
        d.sleepLatency = 40;
        d.sleepDisable = 1;
        d.busVoltageCornerMin = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
        d.busVoltageCornerTarget = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
        d.busVoltageCornerMax = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
        d.coreVoltageCornerMin = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
        d.coreVoltageCornerTarget = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
        d.coreVoltageCornerMax = DCVS_VOLTAGE_VCORNER_MAX_VOLTAGE_CORNER;
    } else {
        /* Power-saver vote: low SVS corners, sleep allowed, no RPC polling. */
        d.dcvsEnable = 0;
        d.powerMode = QNN_HTP_PERF_INFRASTRUCTURE_POWERMODE_POWER_SAVER_MODE;
        d.sleepLatency = 1000;
        d.sleepDisable = 0;
        d.busVoltageCornerMin = DCVS_VOLTAGE_VCORNER_SVS;
        d.busVoltageCornerTarget = DCVS_VOLTAGE_VCORNER_SVS;
        d.busVoltageCornerMax = DCVS_VOLTAGE_VCORNER_SVS;
        d.coreVoltageCornerMin = DCVS_VOLTAGE_VCORNER_SVS;
        d.coreVoltageCornerTarget = DCVS_VOLTAGE_VCORNER_SVS;
        d.coreVoltageCornerMax = DCVS_VOLTAGE_VCORNER_SVS;
    }
    const QnnHtpPerfInfrastructure_PowerConfig_t* power_configs[] = {&dcvs, nullptr};
    Qnn_ErrorHandle_t rc = g_perf_infra.setPowerConfig(
            s->power_config_id, power_configs);
    if (QNN_SUCCESS != rc) {
        LOGE("setPowerConfig(dcvs) failed: 0x%llx", (unsigned long long)rc);
        return false;
    }

    QnnHtpPerfInfrastructure_PowerConfig_t rpc_control{};
    rpc_control.option = QNN_HTP_PERF_INFRASTRUCTURE_POWER_CONFIGOPTION_RPC_CONTROL_LATENCY;
    rpc_control.rpcControlLatencyConfig = 100;
    const QnnHtpPerfInfrastructure_PowerConfig_t* rpc_control_configs[] = {
            &rpc_control, nullptr};
    rc = g_perf_infra.setPowerConfig(s->power_config_id, rpc_control_configs);
    if (QNN_SUCCESS != rc) {
        LOGE("setPowerConfig(rpc control) failed: 0x%llx", (unsigned long long)rc);
        return false;
    }

    QnnHtpPerfInfrastructure_PowerConfig_t rpc_polling{};
    rpc_polling.option = QNN_HTP_PERF_INFRASTRUCTURE_POWER_CONFIGOPTION_RPC_POLLING_TIME;
    rpc_polling.rpcPollingTimeConfig = high ? 9999 : 0;
    const QnnHtpPerfInfrastructure_PowerConfig_t* rpc_polling_configs[] = {
            &rpc_polling, nullptr};
    rc = g_perf_infra.setPowerConfig(s->power_config_id, rpc_polling_configs);
    if (QNN_SUCCESS != rc) {
        LOGE("setPowerConfig(rpc polling) failed: 0x%llx", (unsigned long long)rc);
        return false;
    }

    s->perf_configured = true;
    LOGI("QNN perf mode=%s powerConfigId=%u", high ? "high" : "low",
         s->power_config_id);
    return true;
}

struct GraphMetaView {
    const char* name = nullptr;
    uint32_t num_inputs = 0;
    const Qnn_Tensor_t* inputs = nullptr;
    uint32_t num_outputs = 0;
    const Qnn_Tensor_t* outputs = nullptr;
};

bool get_binary_graphs(const QnnSystemContext_BinaryInfo_t* bi,
                       const QnnSystemContext_GraphInfo_t** graphs,
                       uint32_t* num_graphs) {
    if (!bi || !graphs || !num_graphs) return false;
    switch (bi->version) {
        case QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_1:
            *graphs = bi->contextBinaryInfoV1.graphs;
            *num_graphs = bi->contextBinaryInfoV1.numGraphs;
            return true;
        case QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_2:
            *graphs = bi->contextBinaryInfoV2.graphs;
            *num_graphs = bi->contextBinaryInfoV2.numGraphs;
            return true;
        case QNN_SYSTEM_CONTEXT_BINARY_INFO_VERSION_3:
            *graphs = bi->contextBinaryInfoV3.graphs;
            *num_graphs = bi->contextBinaryInfoV3.numGraphs;
            return true;
        default:
            return false;
    }
}

bool get_graph_view(const QnnSystemContext_GraphInfo_t* gi, GraphMetaView* view) {
    if (!gi || !view) return false;
    switch (gi->version) {
        case QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_1:
            view->name = gi->graphInfoV1.graphName;
            view->num_inputs = gi->graphInfoV1.numGraphInputs;
            view->inputs = gi->graphInfoV1.graphInputs;
            view->num_outputs = gi->graphInfoV1.numGraphOutputs;
            view->outputs = gi->graphInfoV1.graphOutputs;
            return true;
        case QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_2:
            view->name = gi->graphInfoV2.graphName;
            view->num_inputs = gi->graphInfoV2.numGraphInputs;
            view->inputs = gi->graphInfoV2.graphInputs;
            view->num_outputs = gi->graphInfoV2.numGraphOutputs;
            view->outputs = gi->graphInfoV2.graphOutputs;
            return true;
        case QNN_SYSTEM_CONTEXT_GRAPH_INFO_VERSION_3:
            view->name = gi->graphInfoV3.graphName;
            view->num_inputs = gi->graphInfoV3.numGraphInputs;
            view->inputs = gi->graphInfoV3.graphInputs;
            view->num_outputs = gi->graphInfoV3.numGraphOutputs;
            view->outputs = gi->graphInfoV3.graphOutputs;
            return true;
        default:
            return false;
    }
}

bool qnn_tensor_shape(const Qnn_Tensor_t* t, NpuIoMeta* meta, uint32_t* bytes,
                      Qnn_DataType_t* dtype) {
    if (!t || !meta || !bytes || !dtype) return false;
    const char* dims_name = qnn_dtype_name(QNN_TENSOR_GET_DATA_TYPE(t));
    if (!strcmp(dims_name, "unsupported")) return false;
    uint32_t rank = QNN_TENSOR_GET_RANK(t);
    if (rank == 0 || rank > 4) return false;
    const uint32_t* dims = QNN_TENSOR_GET_DIMENSIONS(t);
    if (!dims) return false;
    Qnn_DataType_t dt = QNN_TENSOR_GET_DATA_TYPE(t);
    uint32_t sz = qnn_dtype_size(dt);
    if (!sz) return false;
    uint64_t total = 1;
    for (uint32_t i = 0; i < rank; ++i) {
        meta->shape[i] = (int)dims[i];
        total *= dims[i] ? dims[i] : 1;
    }
    for (uint32_t i = rank; i < 4; ++i) meta->shape[i] = 1;
    const char* name = QNN_TENSOR_GET_NAME(t);
    if (name) snprintf(meta->name, sizeof meta->name, "%s", name);
    snprintf(meta->dtype, sizeof meta->dtype, "%s", dims_name);
    *bytes = (uint32_t)(total * sz);
    *dtype = dt;
    return true;
}

bool parse_graph_metadata(const QnnSystemContext_BinaryInfo_t* bi,
                          QnnGraphSession* s) {
    const QnnSystemContext_GraphInfo_t* graphs = nullptr;
    uint32_t num_graphs = 0;
    if (!get_binary_graphs(bi, &graphs, &num_graphs) || !graphs || num_graphs == 0) {
        LOGE("context binary has no graph");
        return false;
    }
    GraphMetaView gv;
    if (!get_graph_view(&graphs[0], &gv) || !gv.name) {
        LOGE("unsupported graph metadata");
        return false;
    }
    if (gv.num_inputs != 1 || gv.num_outputs != 1 || !gv.inputs || !gv.outputs) {
        LOGE("QNN test backend expects 1 input / 1 output (got %u/%u)",
             gv.num_inputs, gv.num_outputs);
        return false;
    }
    s->graph_name = strdup(gv.name);
    if (!s->graph_name) return false;
    std::string in_name, out_name;
    if (!clone_qnn_tensor(&s->input, &gv.inputs[0], &in_name) ||
        !clone_qnn_tensor(&s->output, &gv.outputs[0], &out_name)) {
        LOGE("failed to copy tensor metadata");
        return false;
    }
    if (!qnn_tensor_shape(&s->input, &s->meta.input, &s->input_bytes,
                          &s->input_dtype) ||
        !qnn_tensor_shape(&s->output, &s->meta.output, &s->output_bytes,
                          &s->output_dtype)) {
        LOGE("unsupported QNN tensor type/shape");
        return false;
    }
    LOGI("QNN graph=%s input=%s [%d,%d,%d,%d] %s; output=%s [%d,%d,%d,%d] %s",
         s->graph_name, s->meta.input.name,
         s->meta.input.shape[0], s->meta.input.shape[1],
         s->meta.input.shape[2], s->meta.input.shape[3],
         s->meta.input.dtype, s->meta.output.name,
         s->meta.output.shape[0], s->meta.output.shape[1],
         s->meta.output.shape[2], s->meta.output.shape[3],
         s->meta.output.dtype);
    return true;
}

int qnn_load(const char* path, const char* perf, NpuGraphHandle* out) {
    if (!path || !out) return NPU_ERR_BAD_TENSOR;
    QnnPerfMode perf_mode;
    if (!qnn_parse_perf_mode(perf, &perf_mode)) {
        LOGE("invalid QNN perf mode: %s", perf ? perf : "(null)");
        return NPU_ERR_UNSUPPORTED;
    }
    if (!qnn_runtime_init()) return NPU_ERR_NO_BACKEND;

    FILE* f = fopen(path, "rb");
    if (!f) {
        LOGE("cannot open QNN context: %s", path);
        return NPU_ERR_MODEL_OPEN;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(f);
        return NPU_ERR_MODEL_OPEN;
    }
    std::vector<uint8_t> buf((size_t)sz);
    if (fread(buf.data(), 1, buf.size(), f) != buf.size()) {
        fclose(f);
        return NPU_ERR_MODEL_OPEN;
    }
    fclose(f);

    QnnSystemContext_Handle_t sys = nullptr;
    if (!g_sys.systemContextCreate || !g_sys.systemContextGetBinaryInfo ||
        !g_sys.systemContextFree) {
        LOGE("QNN system interface incomplete");
        return NPU_ERR_NO_BACKEND;
    }
    if (QNN_SUCCESS != g_sys.systemContextCreate(&sys)) {
        LOGE("systemContextCreate failed");
        return NPU_ERR_BACKEND_FAIL;
    }
    const QnnSystemContext_BinaryInfo_t* bi = nullptr;
    Qnn_ContextBinarySize_t bi_size = 0;
    if (QNN_SUCCESS != g_sys.systemContextGetBinaryInfo(sys, buf.data(), buf.size(),
                                                       &bi, &bi_size) || !bi) {
        LOGE("systemContextGetBinaryInfo failed");
        g_sys.systemContextFree(sys);
        return NPU_ERR_MODEL_OPEN;
    }

    QnnGraphSession* s = new QnnGraphSession();
    if (!parse_graph_metadata(bi, s)) {
        g_sys.systemContextFree(sys);
        delete s;
        return NPU_ERR_UNSUPPORTED;
    }
    g_sys.systemContextFree(sys);

    if (!qnn_apply_perf_mode(s, perf_mode)) {
        LOGI("QNN perf mode was not applied; continuing with default power settings");
    }

    Qnn_ErrorHandle_t rc = g_iface.contextCreateFromBinary(
        g_backend, g_device, nullptr, buf.data(), buf.size(), &s->context, nullptr);
    if (QNN_SUCCESS != rc) {
        LOGE("contextCreateFromBinary failed: 0x%llx", (unsigned long long)rc);
        if (s->power_config_id && g_perf_infra.destroyPowerConfigId) {
            g_perf_infra.destroyPowerConfigId(s->power_config_id);
        }
        if (s->graph_name) free(s->graph_name);
        free_qnn_tensor(&s->input);
        free_qnn_tensor(&s->output);
        delete s;
        return NPU_ERR_BACKEND_FAIL;
    }
    rc = g_iface.graphRetrieve(s->context, s->graph_name, &s->graph);
    if (QNN_SUCCESS != rc) {
        LOGE("graphRetrieve(%s) failed: 0x%llx", s->graph_name,
             (unsigned long long)rc);
        g_iface.contextFree(s->context, nullptr);
        s->context = nullptr;
        if (s->power_config_id && g_perf_infra.destroyPowerConfigId) {
            g_perf_infra.destroyPowerConfigId(s->power_config_id);
        }
        if (s->graph_name) free(s->graph_name);
        free_qnn_tensor(&s->input);
        free_qnn_tensor(&s->output);
        delete s;
        return NPU_ERR_BACKEND_FAIL;
    }
    LOGI("QNN context loaded: %s", path);
    *out = (NpuGraphHandle)s;
    return 0;
}

void qnn_full_meta(NpuGraphHandle gh, NpuGraphMeta* meta) {
    auto* s = (QnnGraphSession*)gh;
    if (s && meta) *meta = s->meta;
}

size_t qnn_usage_bytes(NpuGraphHandle) { return 0; }

int qnn_execute_full(NpuGraphHandle gh, NpuTensor* inputs, int n_in,
                     NpuTensor* outputs, int n_out) {
    auto* s = (QnnGraphSession*)gh;
    if (!s || !s->graph) return NPU_ERR_BAD_GRAPH;
    if (n_in != 1 || n_out != 1 || !inputs || !outputs) return NPU_ERR_BAD_TENSOR;
    NpuTensor& in = inputs[0];
    NpuTensor& out = outputs[0];
    if (!in.data || in.size != s->input_bytes) {
        LOGE("QNN input size mismatch: got %u want %u", in.size, s->input_bytes);
        return NPU_ERR_BAD_TENSOR;
    }
    if (!out.data || out.size < s->output_bytes) {
        LOGE("QNN output buffer too small: got %u want %u", out.size, s->output_bytes);
        return NPU_ERR_BAD_TENSOR;
    }
    Qnn_Tensor_t tin = s->input;
    Qnn_Tensor_t tout = s->output;
    Qnn_ClientBuffer_t in_cb{};
    in_cb.data = in.data;
    in_cb.dataSize = s->input_bytes;
    Qnn_ClientBuffer_t out_cb{};
    out_cb.data = out.data;
    out_cb.dataSize = s->output_bytes;
    QNN_TENSOR_SET_MEM_TYPE(tin, QNN_TENSORMEMTYPE_RAW);
    QNN_TENSOR_SET_CLIENT_BUF(tin, in_cb);
    QNN_TENSOR_SET_MEM_TYPE(tout, QNN_TENSORMEMTYPE_RAW);
    QNN_TENSOR_SET_CLIENT_BUF(tout, out_cb);

    auto t0 = std::chrono::steady_clock::now();
    Qnn_ErrorHandle_t rc = g_iface.graphExecute(
        s->graph, &tin, 1, &tout, 1, nullptr, nullptr);
    auto t1 = std::chrono::steady_clock::now();
    if (QNN_SUCCESS != rc) {
        LOGE("graphExecute failed: 0x%llx", (unsigned long long)rc);
        return NPU_ERR_BACKEND_FAIL;
    }
    out.size = s->output_bytes;
    out.exec_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
    snprintf(out.name, sizeof out.name, "%s", s->meta.output.name);
    snprintf(out.dtype, sizeof out.dtype, "%s", s->meta.output.dtype);
    memcpy(out.shape, s->meta.output.shape, sizeof out.shape);
    return 0;
}

int qnn_unload(NpuGraphHandle gh) {
    auto* s = (QnnGraphSession*)gh;
    if (!s) return 0;
    if (s->context && g_iface.contextFree) g_iface.contextFree(s->context, nullptr);
    if (s->power_config_id && g_perf_infra.destroyPowerConfigId) {
        g_perf_infra.destroyPowerConfigId(s->power_config_id);
        s->power_config_id = 0;
    }
    if (s->graph_name) free(s->graph_name);
    free_qnn_tensor(&s->input);
    free_qnn_tensor(&s->output);
    delete s;
    return 0;
}

/* MNN presence check used by auto backend selection. */
extern "C" int mnn_lib_present_public() {
    void* h = dlopen("libMNN.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) return 0;
    dlclose(h);
    return 1;
}

} // namespace

extern "C" int mnn_load(const char* backend_name, const char* path,
                        NpuGraphHandle* out);
extern "C" int mnn_unload(NpuGraphHandle gh);
extern "C" int nnapi_load(const char* path, NpuGraphHandle* out);
extern "C" int nnapi_unload(NpuGraphHandle gh);

extern "C" int qnn_available() {
    /*
     * The UI probes backends before NpuService has copied the QNN DSP
     * skeleton and set ADSP_LIBRARY_PATH.  Do not initialize HTP here:
     * just verify that the QAIRT shared libraries/interface are present.
     * qnn_load() performs the real HTP initialization after the service
     * has prepared the DSP skeleton path.
     */
    return qnn_load_libs() ? 1 : 0;
}

struct BackendGraph {
    enum Kind { KIND_MNN = 0, KIND_QNN = 1, KIND_NNAPI = 2 } kind;
    void* raw;
};

static int unload_raw(int kind, void* raw) {
    if (!raw) return 0;
    if (kind == BackendGraph::KIND_MNN) return mnn_unload(raw);
    if (kind == BackendGraph::KIND_QNN) return qnn_unload(raw);
    return nnapi_unload(raw);
}

extern "C" int npu_backend_probe(NpuBackendInfo *out, int max) {
    int n = 0;
    if (n < max) {
        extern void mnn_probe(NpuBackendInfo*);
        mnn_probe(&out[n++]);
    }
    if (n < max) {
        NpuBackendInfo &i = out[n++];
        memset(&i, 0, sizeof i);
        strcpy(i.backend, "qnn");
        strcpy(i.name, "Qualcomm QNN (Hexagon HTP)");
        strcpy(i.soc_generation, "auto");
        i.available = qnn_available() ? 1 : 0;
        snprintf(i.detail, sizeof i.detail, "%s",
                 i.available ? "QAIRT 2.52 QNN libs; load qnn to initialize HTP"
                             : "QNN HTP runtime unavailable (see NpuQnn logs)");
    }
    if (n < max) {
        NpuBackendInfo &i = out[n++];
        memset(&i, 0, sizeof i);
        strcpy(i.backend, "nnapi");
        strcpy(i.name, "Android NNAPI (accelerator driver)");
        strcpy(i.soc_generation, "generic");
        i.available = 1;
        strcpy(i.detail, "deprecated on Android 15+, use qnn/tflite when possible");
    }
    return n;
}

extern "C" int npu_backend_load_ex(const char *backend, const char *path,
                                   const char *perf, NpuGraphHandle *out) {
    if (!out) return NPU_ERR_BAD_TENSOR;
    if (strcmp(backend, "auto") == 0) {
        if (mnn_lib_present_public()) backend = "mnn";
        else if (qnn_available()) backend = "qnn";
        else backend = "nnapi";
    }
    int kind = -1;
    NpuGraphHandle raw = nullptr;
    if (strncmp(backend, "mnn", 3) == 0) {
        int rc = mnn_load(backend, path, &raw);
        if (rc != 0) return rc;
        kind = BackendGraph::KIND_MNN;
    }
    else if (strcmp(backend, "qnn") == 0) {
        int rc = qnn_load(path, perf, &raw);
        if (rc != 0) return rc;
        kind = BackendGraph::KIND_QNN;
    }
    else if (strcmp(backend, "nnapi") == 0) {
        int rc = nnapi_load(path, &raw);
        if (rc != 0) return rc;
        kind = BackendGraph::KIND_NNAPI;
    }
    if (kind < 0 || !raw) return NPU_ERR_NO_BACKEND;

    BackendGraph* g = (BackendGraph*)calloc(1, sizeof(BackendGraph));
    if (!g) {
        unload_raw(kind, raw);
        return NPU_ERR_OOM;
    }
    g->kind = (BackendGraph::Kind)kind;
    g->raw = raw;
    *out = (NpuGraphHandle)g;
    return 0;
}

extern "C" int npu_backend_load(const char *backend, const char *path, NpuGraphHandle *out) {
    return npu_backend_load_ex(backend, path, nullptr, out);
}

extern "C" void npu_graph_full_meta(NpuGraphHandle gh, NpuGraphMeta *meta) {
    auto* g = (BackendGraph*)gh;
    if (!g) { memset(meta, 0, sizeof *meta); return; }
    extern void mnn_full_meta(NpuGraphHandle, NpuGraphMeta*);
    extern void nnapi_full_meta(NpuGraphHandle, NpuGraphMeta*);
    if (g->kind == BackendGraph::KIND_MNN) mnn_full_meta(g->raw, meta);
    else if (g->kind == BackendGraph::KIND_QNN) qnn_full_meta(g->raw, meta);
    else nnapi_full_meta(g->raw, meta);
}

extern "C" size_t npu_graph_usage_bytes(NpuGraphHandle gh) {
    auto* g = (BackendGraph*)gh;
    if (!g) return 0;
    extern size_t mnn_usage_bytes(NpuGraphHandle);
    extern size_t nnapi_usage_bytes(NpuGraphHandle);
    if (g->kind == BackendGraph::KIND_MNN) return mnn_usage_bytes(g->raw);
    if (g->kind == BackendGraph::KIND_QNN) return qnn_usage_bytes(g->raw);
    return nnapi_usage_bytes(g->raw);
}

extern "C" int npu_graph_execute(NpuGraphHandle gh, NpuTensor *inputs, int n_in,
                                 NpuTensor *outputs, int n_out) {
    auto* g = (BackendGraph*)gh;
    if (!g) return NPU_ERR_BAD_GRAPH;
    extern int mnn_execute_full(NpuGraphHandle, NpuTensor*, int, NpuTensor*, int);
    extern int nnapi_execute_full(NpuGraphHandle, NpuTensor*, int, NpuTensor*, int);
    if (g->kind == BackendGraph::KIND_MNN)
        return mnn_execute_full(g->raw, inputs, n_in, outputs, n_out);
    if (g->kind == BackendGraph::KIND_QNN)
        return qnn_execute_full(g->raw, inputs, n_in, outputs, n_out);
    return nnapi_execute_full(g->raw, inputs, n_in, outputs, n_out);
}

extern "C" int npu_graph_unload(NpuGraphHandle gh) {
    auto* g = (BackendGraph*)gh;
    if (!g) return NPU_ERR_BAD_GRAPH;
    int rc = unload_raw(g->kind, g->raw);
    free(g);
    return rc;
}
