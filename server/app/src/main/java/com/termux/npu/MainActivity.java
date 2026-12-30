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

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.Settings;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Home page: clear bilingual status, backend availability and the MIUI
 * battery-whitelist reminder. The actual service is started here so the
 * status shown on screen matches what Termux will talk to.
 */
public class MainActivity extends Activity {
    private TextView statusLine;
    private TextView statusHint;
    private TextView backendList;
    private TextView batteryStatus;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable refreshRunnable = this::refreshStatus;
    private NpuBridge bridge;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_main);
        bridge = new NpuBridge();

        statusLine = findViewById(R.id.statusLine);
        statusHint = findViewById(R.id.statusHint);
        backendList = findViewById(R.id.backendList);
        batteryStatus = findViewById(R.id.batteryStatus);

        try {
            startService(new Intent(this, NpuService.class));
        } catch (Throwable ignored) {
            // The service may already be running.
        }

        findViewById(R.id.refreshButton).setOnClickListener(v -> refreshStatus());
        findViewById(R.id.batteryButton).setOnClickListener(v -> openBatterySettings());

        refreshStatus();
        // The service is started asynchronously; refresh once it has had
        // time to call startForeground() and bind its IPC listener.
        handler.postDelayed(refreshRunnable, 700);
        handler.postDelayed(refreshRunnable, 1600);
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshStatus();
        handler.postDelayed(refreshRunnable, 500);
    }

    @Override
    protected void onDestroy() {
        handler.removeCallbacks(refreshRunnable);
        super.onDestroy();
    }

    private void refreshStatus() {
        if (statusLine == null) return;

        boolean serviceRunning = NpuService.isRunning;
        final JSONArray backends;
        try {
            backends = new JSONArray(bridge.probeBackendsJson());
        } catch (Throwable t) {
            statusLine.setText("⚠ 状态检查失败 / Status check failed");
            statusLine.setTextColor(getColor(R.color.warning));
            statusHint.setText("后台服务返回了无法解析的状态。\nThe background service returned an unreadable status.");
            backendList.setText("—");
            updateBatteryStatus();
            return;
        }

        boolean anyAvailable = false;
        SpannableStringBuilder list = new SpannableStringBuilder();
        for (int i = 0; i < backends.length(); i++) {
            JSONObject backend = backends.optJSONObject(i);
            if (backend == null) continue;
            boolean available = backend.optBoolean("available", false);
            anyAvailable |= available;
            String key = backend.optString("backend", "?");
            String label = backendLabel(key);
            String state = available ? "可用 / Available" : "不可用 / Unavailable";

            int start = list.length();
            list.append("● ").append(label).append(" — ").append(state).append("\n");
            list.setSpan(new ForegroundColorSpan(getColor(available ? R.color.accent : R.color.danger)),
                    start, list.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        if (list.length() == 0) list.append("没有检测到后端 / No backends detected");

        backendList.setText(list);

        if (serviceRunning && anyAvailable) {
            statusLine.setText("✅ 运行正常 / Working normally");
            statusLine.setTextColor(getColor(R.color.accent));
            statusHint.setText("后台 NPU 服务已启动，Termux 可以调用。\n"
                    + "Background NPU service is running and Termux can call it.");
        } else if (!serviceRunning) {
            statusLine.setText("⏳ 服务启动中… / Starting service…");
            statusLine.setTextColor(getColor(R.color.warning));
            statusHint.setText("请稍候。若一直停在这里，请将本应用加入电池白名单。\n"
                    + "Please wait. If this does not change, add this app to the battery whitelist.");
        } else {
            statusLine.setText("⚠ 服务已启动，但后端不可用 / Service running, no backend available");
            statusLine.setTextColor(getColor(R.color.danger));
            statusHint.setText("请检查 APK 是否完整安装。\n"
                    + "Please check that the APK is installed completely.");
        }

        updateBatteryStatus();
    }

    private void updateBatteryStatus() {
        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        boolean ignored = pm != null && pm.isIgnoringBatteryOptimizations(getPackageName());
        if (ignored) {
            batteryStatus.setText("● 电池优化已忽略（已加入白名单）/ Battery optimization disabled (whitelisted)");
            batteryStatus.setTextColor(getColor(R.color.accent));
        } else {
            batteryStatus.setText("○ 尚未加入白名单 / Not whitelisted yet");
            batteryStatus.setTextColor(getColor(R.color.warning_text));
        }
    }

    private String backendLabel(String backend) {
        switch (backend) {
            case "mnn": return "MNN (Hexagon)";
            case "qnn": return "QNN (Hexagon HTP)";
            case "nnapi": return "NNAPI";
            case "litert": return "LiteRT";
            default: return backend;
        }
    }

    private void openBatterySettings() {
        Intent battery = new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS);
        try {
            startActivity(battery);
            return;
        } catch (Throwable ignored) {
            // Fall through to the app details page on ROMs without the
            // standard battery-optimization settings activity.
        }
        try {
            startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    Uri.parse("package:" + getPackageName())));
        } catch (Throwable ignored) {
            // Nothing else to open.
        }
    }
}
