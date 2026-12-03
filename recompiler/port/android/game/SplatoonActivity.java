package org.rebrewu.splatoon;

import java.io.File;
import org.libsdl.app.SDLActivity;

public final class SplatoonActivity extends SDLActivity {
    @Override
    protected String[] getArguments() {
        // The VR build's manifest marks itself (AndroidManifest.vr.xml).
        try {
            android.os.Bundle meta = getPackageManager()
                    .getApplicationInfo(getPackageName(), android.content.pm.PackageManager.GET_META_DATA).metaData;
            if (meta != null && meta.getBoolean("rbrew.vr", false)) {
                nativeSetenv("RBREW_XR", "1");
            }
        } catch (android.content.pm.PackageManager.NameNotFoundException e) {
            // Flat presentation.
        }
        // A/B switches for measurements (scripts/quest-ab.sh):
        // --es rbrew_env "RBREW_WRITE_TRACK=0;RBREW_DEFERRED_CLEARS=0"
        String env = getIntent().getStringExtra("rbrew_env");
        if (env != null) {
            for (String entry : env.split(";")) {
                int eq = entry.indexOf('=');
                if (eq > 0 && entry.startsWith("RBREW_")) {
                    nativeSetenv(entry.substring(0, eq).trim(), entry.substring(eq + 1).trim());
                }
            }
        }
        if (getIntent().getBooleanExtra("quest_benchmark", false)) {
            nativeSetenv("RBREW_BENCHMARK_CSV", new File(getFilesDir(), "quest-frames.csv").getAbsolutePath());
            nativeSetenv("RBREW_QUEST_BENCHMARK", "1");
            if (getIntent().getBooleanExtra("quest_serial_vulkan", false)) {
                nativeSetenv("RBREW_RENDER_SPLIT", "0");
            }
        }
        return super.getArguments();
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"Splatoon"};
    }
}
