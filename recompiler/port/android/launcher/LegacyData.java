package org.rebrewu.splatoon;

import android.content.Context;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Iterator;
import java.util.stream.Stream;

final class LegacyData {
    static void migrate(Context context) throws IOException {
        File marker = new File(context.getFilesDir(), ".external-data-migrated");
        if (marker.exists()) return;
        File external = context.getExternalFilesDir(null);
        if (external == null) throw new IOException("Game storage unavailable");
        String[] names = {"content", "meta", "mlc01", "vulkan_cache", "settings.ini", "vr.ini",
                "online_identity.ini", "online_session.ini"};
        Path internal = context.getFilesDir().toPath();
        for (String name : names) {
            Path original = internal.resolve(name);
            if (!Files.exists(original, LinkOption.NOFOLLOW_LINKS)) continue;
            try (Stream<Path> entries = Files.walk(original)) {
                Iterator<Path> entriesIterator = entries.iterator();
                while (entriesIterator.hasNext()) {
                    Path source = entriesIterator.next();
                    Path target = external.toPath().resolve(internal.relativize(source));
                    if (Files.isDirectory(source, LinkOption.NOFOLLOW_LINKS)) {
                        Files.createDirectories(target);
                    } else if (Files.isRegularFile(source, LinkOption.NOFOLLOW_LINKS)
                            && !Files.exists(target, LinkOption.NOFOLLOW_LINKS)) {
                        Path temp = Files.createTempFile(target.getParent(), ".migration-", ".tmp");
                        try {
                            Files.copy(source, temp, StandardCopyOption.REPLACE_EXISTING);
                            Files.move(temp, target, StandardCopyOption.ATOMIC_MOVE);
                            Files.delete(source);
                        } finally {
                            Files.deleteIfExists(temp);
                        }
                    }
                }
            }
        }
        LauncherFiles.write(marker, "done\n");
    }

    private LegacyData() {}
}
