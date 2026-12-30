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

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.os.IBinder;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

/**
 * Foreground service hosting the IPC server. A foreground service is
 * mandatory here: Termux:API's history shows background processes get
 * frozen on Android 14+ and socket clients then hang forever.
 */
public class NpuService extends Service {
    private static final String CHANNEL_ID = "termux_npu";
    private static final int NOTIF_ID = 1;
    /** True while this process's foreground service has started its IPC server. */
    public static volatile boolean isRunning = false;

    private NpuBridge bridge;

    @Override
    public void onCreate() {
        super.onCreate();
        startForeground(NOTIF_ID, buildNotification("NPU service starting"));
        bridge = new NpuBridge();
        int termuxUid = -1;
        try {
            termuxUid = getPackageManager()
                    .getPackageInfo("com.termux", 0).applicationInfo.uid;
        } catch (Exception ignored) {
            // Termux not installed: only same-uid (own app) connections work
        }
        String skelDir = getFilesDir().getAbsolutePath();
        copyAsset("libMNN_htpops_skelV79.so", skelDir);
        copyAsset("libMNN_htpops_skel.so", skelDir);
        copyAsset("libQnnHtpV79Skel.so", skelDir);
        bridge.setAdspPath(skelDir);
        bridge.startIpcServer((level, msg) ->
                updateNotification("NPU: " + msg), termuxUid);
        isRunning = true;
        Log.i("NpuDsp", "probe: " + bridge.probeDsp());
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        // A WAKE broadcast can call startForegroundService() while this
        // service is already running: Android still requires a
        // startForeground() call for that new start request, otherwise it
        // throws ForegroundServiceDidNotStartInTimeException and kills the
        // process (which drops all loaded LLM sessions).
        startForeground(NOTIF_ID, buildNotification("NPU running"));
        if (intent != null) {
            String token = intent.getStringExtra("token");
            if (token != null && bridge != null) {
                Log.i("NpuWake", "service received token, len=" + token.length());
                bridge.setAuthToken(token);
                updateNotification("NPU ready (token set)");
            }
        }
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        if (bridge != null) bridge.stopIpcServer();
        isRunning = false;
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    private Notification buildNotification(String text) {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            NotificationChannel ch = new NotificationChannel(CHANNEL_ID, "Termux NPU",
                    NotificationManager.IMPORTANCE_LOW);
            nm.createNotificationChannel(ch);
        }
        Notification.Builder b = Build.VERSION.SDK_INT >= Build.VERSION_CODES.O
                ? new Notification.Builder(this, CHANNEL_ID)
                : new Notification.Builder(this);
        return b.setContentTitle("Termux NPU")
                .setContentText(text)
                .setSmallIcon(R.drawable.ic_stat_npu)
                .setOngoing(true)
                .build();
    }

    /** Copy a DSP skeleton from APK assets to the app files dir. */
    private void copyAsset(String name, String dir) {
        File out = new File(dir, name);
        if (out.exists() && out.length() > 0) return;
        try (InputStream in = getAssets().open(name);
             FileOutputStream os = new FileOutputStream(out)) {
            byte[] buf = new byte[64 * 1024];
            int n;
            while ((n = in.read(buf)) > 0) os.write(buf, 0, n);
            Log.i("NpuDsp", "copied asset " + name + " -> " + out.length() + " bytes");
        } catch (Exception e) {
            Log.i("NpuDsp", "asset copy failed: " + name + " " + e);
        }
    }

    private void updateNotification(String text) {
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        nm.notify(NOTIF_ID, buildNotification(text));
    }
}
