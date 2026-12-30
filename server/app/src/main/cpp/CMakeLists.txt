cmake_minimum_required(VERSION 3.22)
project(termux_npu C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

add_library(npu_server SHARED
    npu_frame.c
    npu_ipc_server.cpp
    npu_backend_qnn.cpp
    npu_backend_nnapi.cpp
    npu_backend_mnn.cpp
    npu_llm.cpp)

# MNN integration: the app bundles MNN 3.6.2 (headers under cpp/mnn/include,
# libs in jniLibs/arm64-v8a so the APK packs them).  If the libs are missing
# the backend falls back to the dlopen skeleton and the project still builds.
set(MNN_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/mnn/include" CACHE PATH "MNN headers")
set(MNN_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../jniLibs/arm64-v8a" CACHE PATH "MNN .so dir")
if(EXISTS "${MNN_INCLUDE_DIR}/MNN/expr/Module.hpp" AND EXISTS "${MNN_LIB_DIR}/libMNN.so")
    target_compile_definitions(npu_server PRIVATE HAVE_MNN)
    target_include_directories(npu_server PRIVATE ${MNN_INCLUDE_DIR})
    target_link_libraries(npu_server
        ${MNN_LIB_DIR}/libMNN.so
        ${MNN_LIB_DIR}/libMNN_Express.so)
    if(EXISTS "${MNN_LIB_DIR}/libllm.so")
        target_link_libraries(npu_server ${MNN_LIB_DIR}/libllm.so)
    endif()
endif()

find_library(log-lib log)
target_link_libraries(npu_server ${log-lib})
target_include_directories(npu_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/qnn/include
    ${CMAKE_CURRENT_SOURCE_DIR}/qnn/include/QNN)

# Android 15+ 16 KB page-size devices require every LOAD segment of a
# native library to be 16 KB aligned.  NDK r26 defaults to 4 KB.
target_link_options(npu_server PRIVATE "-Wl,-z,max-page-size=16384")

# NNAPI: header-only constants + runtime dlopen, so no direct lib link.
# (Direct linking would fail on Android 16+ builds where the lib is gone.)

# shared/npu_ipc.h lives at the repo root: cpp -> main -> src -> app -> server -> root
get_filename_component(NPU_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
target_include_directories(npu_server PRIVATE ${NPU_REPO_ROOT}/shared)
