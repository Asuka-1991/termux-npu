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
package com.termux.npu;

/**
 * JNI bridge between the Kotlin service layer and the native IPC server.
 * Mirrors Termux:API's ResultReturner pattern but replaces the per-call
 * broadcast with a persistent abstract-namespace LocalServerSocket
 * ("@termux.npu") handled natively for minimal latency.
 */
public final class NpuBridge {
    static {
        System.loadLibrary("npu_server");
    }

    public interface EventSink {
        void onEvent(int level, String message);
    }

    public native boolean startIpcServer(EventSink sink, int allowedPeerUid);
    public native void stopIpcServer();

    /** Probe backend availability without going through IPC (UI display). */
    public native String probeBackendsJson();

    /** Shared secret that the Termux client must present in its handshake. */
    public native void setAuthToken(String token);

    /** Probe the vendor FastRPC/DSP path (no root needed: libcdsprpc falls
     *  back to the vendor.qti.hardware.dsp.IDspService HAL). */
    public native String probeDsp();

    /** Set ADSP_LIBRARY_PATH so the DSP can load our skel from app storage. */
    public native void setAdspPath(String dir);
}
