package com.cpstest.splatquest;

import android.content.Context;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import org.json.JSONException;
import org.json.JSONObject;

final class InstalledGame {
    private static final String TAG = "SplatQuestLauncher";
    final String abi;
    final String codegen;
    final String sha256;
    final JSONObject descriptor;

    InstalledGame(JSONObject descriptor) throws JSONException {
        abi = descriptor.getString("abi");
        codegen = descriptor.getString("codegen_id");
        sha256 = descriptor.getString("sha256");
        if (descriptor.getInt("revision") != 288 || !descriptor.getString("region").equals("EUR")
                || !LauncherFiles.hashId(abi) || !LauncherFiles.hashId(codegen) || !LauncherFiles.hashId(sha256)) {
            throw new JSONException("Invalid Quest game descriptor");
        }
        this.descriptor = descriptor;
    }

    private static File gameDirectory(Context context) {
        return new File(context.getFilesDir(), "game");
    }

    File library(Context context) {
        return new File(gameDirectory(context), sha256 + ".so");
    }

    private static File active(Context context) {
        return new File(gameDirectory(context), "active.json");
    }

    static InstalledGame current(Context context) {
        try {
            File state = active(context);
            if (!state.isFile()) return null;
            InstalledGame game = new InstalledGame(LauncherFiles.readJson(state));
            return game.library(context).isFile() ? game : null;
        } catch (IOException | JSONException e) {
            Log.e(TAG, "Reading installed game", e);
            return null;
        }
    }

    static InstalledGame importFromPC(Context context) throws IOException, JSONException {
        InstalledGame current = current(context);
        File external = context.getExternalFilesDir(null);
        if (external == null) return current;
        File staging = new File(external, ".install");
        File ready = new File(staging, "game.json");
        if (!ready.isFile()) return current;
        InstalledGame next = new InstalledGame(LauncherFiles.readJson(ready));
        if (current != null && current.sha256.equals(next.sha256)) {
            LauncherFiles.write(new File(staging, "installed.sha256"), current.sha256 + "\n");
            return current;
        }
        try (InputStream source = Files.newInputStream(new File(staging, "libGambit.so").toPath())) {
            LauncherFiles.installLibrary(source, next.library(context), next.sha256);
        }
        LauncherFiles.write(active(context), next.descriptor.toString());
        LauncherFiles.write(new File(staging, "installed.sha256"), next.sha256 + "\n");
        if (current != null) {
            try {
                Files.deleteIfExists(current.library(context).toPath());
            } catch (IOException e) {
                Log.w(TAG, "Removing superseded game library", e);
            }
        }
        Log.i(TAG, "GAME_IMPORTED " + next.sha256);
        return next;
    }
}
