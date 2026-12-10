package com.cpstest.splatquest;

import android.content.Context;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;

final class LauncherSettings {
    static File external(Context context, String name) throws IOException {
        File path = context.getExternalFilesDir(null);
        if (path == null) throw new IOException("Game storage unavailable");
        return new File(path, name);
    }

    static String get(File ini, String key, String fallback) throws IOException {
        String result = fallback;
        if (ini.exists()) {
            for (String line : lines(ini)) {
                int equals = line.indexOf('=');
                if (equals > 0 && line.substring(0, equals).trim().equals(key)) {
                    result = line.substring(equals + 1).trim();
                }
            }
        }
        return result;
    }

    static void put(File ini, String key, String value) throws IOException {
        StringBuilder next = new StringBuilder();
        if (ini.exists()) {
            for (String line : lines(ini)) {
                int equals = line.indexOf('=');
                if (!line.isEmpty() && (equals < 0 || !line.substring(0, equals).trim().equals(key))) {
                    next.append(line).append('\n');
                }
            }
        }
        next.append(key).append('=').append(value).append('\n');
        LauncherFiles.write(ini, next.toString());
    }

    private static String[] lines(File ini) throws IOException {
        try (InputStream input = Files.newInputStream(ini.toPath())) {
            return LauncherFiles.read(input, LauncherFiles.JSON_LIMIT).split("\\r?\\n");
        }
    }

    private LauncherSettings() {}
}
