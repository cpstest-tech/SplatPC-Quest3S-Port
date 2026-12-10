package com.cpstest.splatquest.phase0;

import org.libsdl.app.SDLActivity;

public final class VrProbeActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"splatquest_phase0"};
    }

    @Override
    protected String[] getArguments() {
        return new String[] {"vr"};
    }
}
