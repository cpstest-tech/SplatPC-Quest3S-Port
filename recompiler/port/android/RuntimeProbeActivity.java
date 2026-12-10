package com.cpstest.splatquest.probe;

import org.libsdl.app.SDLActivity;

public final class RuntimeProbeActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"gambit_android_probe"};
    }
}
