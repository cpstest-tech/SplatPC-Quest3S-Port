package com.cpstest.splatquest;

import android.util.Log;
import java.io.IOException;
import org.json.JSONException;
import org.libsdl.app.SDLActivity;

public final class SplatoonActivity extends SDLActivity {
    private InstalledGame game;
    private RuntimeUpdates.Choice runtime;

    @Override
    public void loadLibraries() {
        game = InstalledGame.current(this);
        if (game == null) throw new UnsatisfiedLinkError("Install the game with SplatQuest Builder");
        try {
            if (LauncherSettings.external(this, ".install/installing").exists()) {
                throw new UnsatisfiedLinkError(getString(R.string.install_interrupted));
            }
            runtime = new RuntimeUpdates(this).choose(game);
            if (runtime == null) throw new UnsatisfiedLinkError("Rebuild the game with SplatQuest Builder");
            System.load(runtime.library.getAbsolutePath());
        } catch (IOException | JSONException e) {
            Log.e("SplatQuestLauncher", "Loading the selected runtime", e);
            throw new UnsatisfiedLinkError(e.getMessage());
        }
    }

    @Override
    protected String getMainSharedObject() {
        return runtime.library.getAbsolutePath();
    }

    @Override
    protected String[] getArguments() {
        nativeSetenv("RBREW_XR", "1");
        nativeSetenv("RBREW_QUEST_RUNNING_VERSION", runtime.version);
        if (runtime.health != null) nativeSetenv("RBREW_QUEST_HEALTH_FILE", runtime.health.getAbsolutePath());
        return new String[] {game.sha256};
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (isFinishing()) System.exit(0);
    }
}
