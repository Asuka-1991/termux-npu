cmake_minimum_required(VERSION 3.16)
project(termux_npu_client C)
set(CMAKE_C_STANDARD 11)

# Self-contained client layout: termux/{shared,lib,cli,frame}.
# For the full repo, the shared protocol header lives at ../shared.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/shared/npu_ipc.h)
    set(NPU_SHARED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shared)
else()
    set(NPU_SHARED_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../shared)
endif()
include_directories(${NPU_SHARED_DIR}
                    ${CMAKE_CURRENT_SOURCE_DIR}/lib)

set(NPU_FRAME_SRC frame/npu_frame.c)

add_library(npuipc SHARED lib/npu_client.c lib/rpc.c ${NPU_FRAME_SRC} ${NPU_SHARED_DIR}/npu_ipc.h)
add_executable(termux-npu cli/termux-npu.c)
target_link_libraries(termux-npu npuipc)
target_link_options(npuipc PRIVATE "-Wl,-z,max-page-size=16384")
target_link_options(termux-npu PRIVATE "-Wl,-z,max-page-size=16384")

install(TARGETS npuipc termux-npu
        LIBRARY DESTINATION lib
        RUNTIME DESTINATION bin)
install(FILES lib/npu_client.h ${NPU_SHARED_DIR}/npu_ipc.h DESTINATION include/npu)
