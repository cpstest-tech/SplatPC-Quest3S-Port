package org.rebrewu.splatoon;

import org.libsdl.app.SDLActivity;

public final class SplatoonActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"Splatoon"};
    }
}
