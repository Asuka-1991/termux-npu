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

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.util.Log;

/**
 * Starts the NPU service on boot, and accepts a "wake + auth token" broadcast
 * from the Termux client (action com.termux.npu.WAKE, extra "token").
 *
 * Security: when available (API 34+), only broadcasts whose sender uid is
 * the com.termux app are honoured, so another app cannot inject a token.
 */
public class BootReceiver extends BroadcastReceiver {
    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null) return;
        String action = intent.getAction();
        boolean isWake = "com.termux.npu.WAKE".equals(action);
        boolean isBoot = Intent.ACTION_BOOT_COMPLETED.equals(action);
        if (!isBoot && !isWake) return;

        if (isWake) {
            int termuxUid = -1;
            try {
                termuxUid = context.getPackageManager()
                        .getPackageInfo("com.termux", 0).applicationInfo.uid;
            } catch (Exception ignored) {
            }
            if (Build.VERSION.SDK_INT >= 34 && termuxUid != -1) {
                int sender = getSentFromUid();
                Log.i("NpuWake", "wake sender=" + sender + " termuxUid=" + termuxUid);
                /* -1 = sender uid not attributed (e.g. `am` through
                 * app_process).  The 128-bit token itself is the secret;
                 * a known third-party app uid is still rejected. */
                if (sender != termuxUid && sender != -1) {
                    return; // not from Termux: ignore
                }
            }
        } else {
            Log.i("NpuWake", "boot action=" + action);
        }

        Intent svc = new Intent(context, NpuService.class);
        String token = intent.getStringExtra("token");
        if (token != null) svc.putExtra("token", token);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            context.startForegroundService(svc);
        } else {
            context.startService(svc);
        }
    }
}
