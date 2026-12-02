package org.rebrewu.splatoon;

import java.io.File;
import org.libsdl.app.SDLActivity;

public final class SplatoonActivity extends SDLActivity {
    @Override
    protected String[] getArguments() {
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
