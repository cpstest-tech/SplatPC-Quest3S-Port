package com.cpstest.splatquest.phase0;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;

public final class HubActivity extends Activity {
    static final String TAG = "SplatQuestPhase0";
    private static final byte[] STORAGE_MARKER = "splatquest-phase0\n".getBytes(StandardCharsets.US_ASCII);
    private TextView status;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        ScrollView scroll = new ScrollView(this);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        int padding = Math.round(24 * getResources().getDisplayMetrics().density);
        panel.setPadding(padding, padding, padding, padding);
        scroll.addView(panel);

        TextView title = new TextView(this);
        title.setText(R.string.app_name);
        title.setTextSize(26);
        title.setAccessibilityHeading(true);
        panel.addView(title);
        addButton(panel, R.string.start_vr, view -> launchVr());
        addButton(panel, R.string.test_loader, view -> launchSdl("loader"));
        addButton(panel, R.string.test_direct, view -> launchSdl("direct"));
        addButton(panel, R.string.test_java, view -> launchSdl("java"));
        addButton(panel, R.string.check_storage, view -> checkStorage());
        status = new TextView(this);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        panel.addView(status);
        setContentView(scroll);
        getExternalFilesDir(null); // Provision the directory before the tester pushes the marker.
        Log.i(TAG, "HUB_READY");
    }

    private void addButton(LinearLayout panel, int label, View.OnClickListener listener) {
        Button button = new Button(this);
        button.setText(label);
        button.setOnClickListener(listener);
        panel.addView(button);
    }

    private void launchVr() {
        Intent vr = new Intent(Intent.ACTION_MAIN)
                .setClass(this, VrProbeActivity.class)
                .addCategory("com.oculus.intent.category.VR");
        startProbe(vr);
    }

    private void launchSdl(String mode) {
        try {
            SdlProbeActivity.installPayload(this);
            startProbe(new Intent(this, SdlProbeActivity.class).putExtra(SdlProbeActivity.EXTRA_MODE, mode));
        } catch (IOException e) {
            Log.e(TAG, "PAYLOAD_INSTALL_FAILED", e);
            status.setText(R.string.launch_error);
        }
    }

    private void startProbe(Intent intent) {
        status.setText("");
        try {
            startActivity(intent);
        } catch (RuntimeException e) {
            Log.e(TAG, "ACTIVITY_START_FAILED", e);
            status.setText(R.string.launch_error);
        }
    }

    private void checkStorage() {
        File external = getExternalFilesDir(null);
        if (external != null) {
            File marker = new File(external, "phase0-marker.txt");
            try {
                if (marker.length() == STORAGE_MARKER.length
                        && Arrays.equals(Files.readAllBytes(marker.toPath()), STORAGE_MARKER)) {
                    Log.i(TAG, "EXTERNAL_PUSH_PASS " + marker);
                    status.setText(R.string.storage_pass);
                    return;
                }
            } catch (IOException e) {
                Log.e(TAG, "EXTERNAL_PUSH_READ_FAILED", e);
            }
        }
        Log.e(TAG, "EXTERNAL_PUSH_FAILED");
        status.setText(R.string.storage_fail);
    }
}
