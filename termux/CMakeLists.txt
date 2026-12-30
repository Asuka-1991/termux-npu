cmake_minimum_required(VERSION 3.16)
project(termux_npu_client C)
set(CMAKE_C_STANDARD 11)

# expects the repo layout:  shared/npu_ipc.h  lib/  cli/
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/shared
                    ${CMAKE_CURRENT_SOURCE_DIR}/lib)

# device-side layout: ~/npu/{shared,lib,cli,frame}; repo-side uses ../server/...
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/frame/npu_frame.c)
    set(NPU_FRAME_SRC frame/npu_frame.c)
else()
    set(NPU_FRAME_SRC ../server/app/src/main/cpp/npu_frame.c)
endif()

add_library(npuipc SHARED lib/npu_client.c lib/rpc.c ${NPU_FRAME_SRC} shared/npu_ipc.h)
add_executable(termux-npu cli/termux-npu.c)
target_link_libraries(termux-npu npuipc)
target_link_options(npuipc PRIVATE "-Wl,-z,max-page-size=16384")
target_link_options(termux-npu PRIVATE "-Wl,-z,max-page-size=16384")

install(TARGETS npuipc termux-npu
        LIBRARY DESTINATION lib
        RUNTIME DESTINATION bin)
install(FILES lib/npu_client.h shared/npu_ipc.h DESTINATION include/npu)
