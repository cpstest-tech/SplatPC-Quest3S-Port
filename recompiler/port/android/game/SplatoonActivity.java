package com.cpstest.splatquest;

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
        // A/B switches for measurements (scripts/quest-ab.sh), debuggable builds only:
        // --es rbrew_env "RBREW_WRITE_TRACK=0;RBREW_DEFERRED_CLEARS=0"
        String env = getIntent().getStringExtra("rbrew_env");
        boolean debuggable = (getApplicationInfo().flags & android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        if (env != null && debuggable) {
            for (String entry : env.split(";")) {
                int eq = entry.indexOf('=');
                if (eq <= 0) continue;
                String key = entry.substring(0, eq).trim();
                if (key.startsWith("RBREW_") && !networkSetting(key)) {
                    nativeSetenv(key, entry.substring(eq + 1).trim());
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

    // The activity is exported: another app must not point the online client (account, tokens) elsewhere.
    private static boolean networkSetting(String key) {
        for (String prefix : new String[] {"RBREW_ONLINE_", "RBREW_DNS_", "RBREW_SOCIAL_", "RBREW_NET_",
                     "RBREW_PEERS", "RBREW_INTEGRITY_", "RBREW_PSEUDO", "RBREW_PLAYER_NAME", "RBREW_FRIENDS_",
                     "RBREW_BOSS_", "RBREW_AC_"}) {
            if (key.startsWith(prefix)) return true;
        }
        return false;
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"Splatoon"};
    }
}
