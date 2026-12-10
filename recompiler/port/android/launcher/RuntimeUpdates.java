package com.cpstest.splatquest;

import android.content.Context;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.StandardOpenOption;
import java.security.GeneralSecurityException;
import java.util.ArrayList;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

final class RuntimeUpdates {
    private static final String TAG = "SplatQuestLauncher";
    static final String LIBRARY = "libsplatquest_runtime.so";
    private final Context context;
    private final File root;
    private final JSONObject packaged;

    static final String PC_REQUIRED = "pc_required";
    static final String UPDATE_READY = "update_ready";
    static final String ROLLED_BACK = "rolled_back";

    static final class Choice {
        final File library;
        final File health;
        final String version;

        Choice(File library, File health, String version) {
            this.library = library;
            this.health = health;
            this.version = version;
        }
    }

    static final class Release {
        final JSONObject record;
        final int versionCode;
        final int minimumLauncher;
        final String abi;
        final String hash;
        final String url;
        final List<String> codegen = new ArrayList<>();

        Release(JSONObject record, String key) throws JSONException, GeneralSecurityException {
            this.record = record;
            JSONObject runtime = record.getJSONObject("runtime");
            versionCode = record.getInt("version_code");
            minimumLauncher = record.getInt("min_launcher_version_code");
            abi = runtime.getString("abi");
            hash = runtime.getString("sha256");
            url = runtime.getString("url");
            String version = record.getString("version");
            if (!record.getString("channel").equals("stable") || !version.matches("[0-9]+\\.[0-9]+\\.[0-9]+")
                    || minimumLauncher <= 0 || versionCode < minimumLauncher
                    || !LauncherFiles.hashId(abi) || !LauncherFiles.hashId(hash)) {
                throw new JSONException("Invalid runtime identity");
            }
            JSONArray accepted = runtime.getJSONArray("codegen_ids");
            if (accepted.length() < 1 || accepted.length() > 32) throw new JSONException("Invalid codegen list");
            for (int i = 0; i < accepted.length(); i++) {
                String id = accepted.getString(i);
                if (!LauncherFiles.hashId(id)) throw new JSONException("Invalid codegen identity");
                codegen.add(id);
            }
            String launcherHash = record.getJSONObject("launcher").getString("sha256");
            String sdkHash = record.getJSONObject("sdk").getString("sha256");
            if (!LauncherFiles.hashId(launcherHash) || !LauncherFiles.hashId(sdkHash)) {
                throw new JSONException("Invalid release artifact hash");
            }
            String payload = String.join("\n", "SplatQuest-release-v1", "stable", version,
                    Integer.toString(versionCode), Integer.toString(minimumLauncher), abi, hash,
                    String.join(",", codegen), launcherHash, sdkHash) + "\n";
            if (!RuntimeSignature.verify(key, payload, runtime.getString("sig"))) {
                throw new GeneralSecurityException("Invalid update signature");
            }
        }

        boolean accepts(InstalledGame game, int launcherVersion) {
            return launcherVersion >= minimumLauncher && abi.equals(game.abi) && codegen.contains(game.codegen);
        }
    }

    RuntimeUpdates(Context context) throws IOException, JSONException {
        this.context = context;
        root = new File(context.getFilesDir(), "runtime");
        try (InputStream input = context.getAssets().open("launcher.json")) {
            packaged = new JSONObject(LauncherFiles.read(input, LauncherFiles.JSON_LIMIT));
        }
    }

    String version() {
        return packaged.optString("version");
    }

    private File location(int versionCode) {
        return new File(root, Integer.toString(versionCode));
    }

    private File state() {
        return new File(root, "active.json");
    }

    private File status() {
        return new File(root, "status");
    }

    String statusCode() {
        try (InputStream input = java.nio.file.Files.newInputStream(status().toPath())) {
            String code = LauncherFiles.read(input, 128).trim();
            if (UPDATE_READY.equals(code)) {
                JSONObject candidate = readState().optJSONObject("candidate");
                if (candidate != null && new File(location(candidate.optInt("version_code")), "healthy").isFile()) {
                    return "";
                }
            }
            return code;
        } catch (IOException | JSONException e) {
            return "";
        }
    }

    private JSONObject readState() throws IOException, JSONException {
        return state().isFile() ? LauncherFiles.readJson(state()) : new JSONObject();
    }

    private Choice packagedRuntime(InstalledGame game) {
        if (!packaged.optString("abi").equals(game.abi) || !packaged.optString("codegen_id").equals(game.codegen)) {
            return null;
        }
        return new Choice(new File(context.getApplicationInfo().nativeLibraryDir, LIBRARY), null, version());
    }

    private Choice verified(Release release, InstalledGame game, int launcher) throws IOException {
        if (!release.accepts(game, launcher)) return null;
        File dir = location(release.versionCode);
        File library = new File(dir, LIBRARY);
        if (!library.isFile() || !release.hash.equals(LauncherFiles.digest(library))) return null;
        return new Choice(library, new File(dir, "healthy"), release.record.optString("version"));
    }

    private FileChannel lockSelection() throws IOException {
        if (!root.mkdirs() && !root.isDirectory()) throw new IOException("Cannot create the runtime directory");
        return FileChannel.open(new File(root, "selection.lock").toPath(),
                StandardOpenOption.CREATE, StandardOpenOption.WRITE);
    }

    Choice choose(InstalledGame game) {
        final int launcher = packaged.optInt("version_code");
        final String key = packaged.optString("update_key");
        try (FileChannel channel = lockSelection(); FileLock lock = channel.lock()) {
            JSONObject state = readState();
            JSONObject active = state.optJSONObject("candidate");
            if (active == null || key.isEmpty()) return packagedRuntime(game);
            Release release = new Release(active, key);
            Choice bundled = packagedRuntime(game);
            if (bundled != null && release.versionCode <= launcher) return bundled;
            Choice candidate = verified(release, game, launcher);
            int failed = state.optInt("attempts");
            if (candidate != null && candidate.health.isFile()) return candidate;
            if (candidate != null && failed < 2) {
                state.put("attempts", failed + 1);
                LauncherFiles.write(state(), state.toString());
                return candidate;
            }
            JSONObject previous = state.optJSONObject("previous");
            state.remove("previous");
            state.put("bad_version", Math.max(state.optInt("bad_version"), release.versionCode));
            state.remove("candidate");
            state.remove("attempts");
            if (previous != null) {
                Release old = new Release(previous, key);
                Choice fallback = verified(old, game, launcher);
                if (fallback != null && fallback.health.isFile()) {
                    state.put("candidate", previous);
                    LauncherFiles.write(state(), state.toString());
                    LauncherFiles.write(status(), ROLLED_BACK);
                    return fallback;
                }
            }
            LauncherFiles.write(state(), state.toString());
            LauncherFiles.write(status(), ROLLED_BACK);
        } catch (IOException | JSONException | GeneralSecurityException e) {
            Log.e(TAG, "Selecting downloaded runtime", e);
        }
        return packagedRuntime(game);
    }

    void check(InstalledGame game, String feedOverride) throws IOException, JSONException, GeneralSecurityException {
        String key = packaged.optString("update_key");
        String feed = feedOverride.isEmpty() ? packaged.optString("update_url") : feedOverride;
        if (key.isEmpty() || feed.isEmpty()) return;
        int launcher = packaged.optInt("version_code");
        Release release = fetchRelease(feed, key);
        if (release == null && feedOverride.isEmpty()) {
            String fallback = packaged.optString("update_fallback_url");
            if (!fallback.isEmpty() && !fallback.equals(feed)) release = fetchRelease(fallback, key);
        }
        if (release == null) return;
        JSONObject state = readState();
        JSONObject candidate = state.optJSONObject("candidate");
        int current = candidate == null ? launcher : Math.max(launcher, candidate.optInt("version_code"));
        if (release.versionCode <= Math.max(current, state.optInt("bad_version"))) return;
        if (!release.accepts(game, launcher)) {
            LauncherFiles.write(status(), PC_REQUIRED);
            return;
        }
        HttpURLConnection download = open(release.url);
        try (InputStream input = download.getInputStream()) {
            LauncherFiles.installLibrary(input, new File(location(release.versionCode), LIBRARY), release.hash);
        } finally {
            download.disconnect();
        }
        // The game process can finish a launch attempt while the network transfer runs.
        // Publish the completed download alongside the latest selection data.
        try (FileChannel channel = lockSelection(); FileLock lock = channel.lock()) {
            state = readState();
            candidate = state.optJSONObject("candidate");
            if (candidate != null && candidate.optInt("version_code") >= release.versionCode) return;
            if (candidate != null && new File(location(candidate.optInt("version_code")), "healthy").isFile()) {
                state.put("previous", candidate);
            }
            state.put("candidate", release.record);
            state.put("attempts", 0);
            LauncherFiles.write(state(), state.toString());
            LauncherFiles.write(status(), UPDATE_READY);
        }
    }

    private static Release fetchRelease(String feed, String key) throws IOException, JSONException, GeneralSecurityException {
        HttpURLConnection response = open(feed);
        try {
            if (response.getResponseCode() == HttpURLConnection.HTTP_NOT_FOUND) return null;
            try (InputStream input = response.getInputStream()) {
                return new Release(new JSONObject(LauncherFiles.read(input, LauncherFiles.JSON_LIMIT)), key);
            }
        } finally {
            response.disconnect();
        }
    }

    private static HttpURLConnection open(String value) throws IOException {
        URL url = new URL(value);
        if (!url.getProtocol().equals("https")) throw new IOException("An HTTPS update URL is required");
        HttpURLConnection response = (HttpURLConnection) url.openConnection();
        response.setConnectTimeout(5000);
        response.setReadTimeout(10000);
        return response;
    }
}
