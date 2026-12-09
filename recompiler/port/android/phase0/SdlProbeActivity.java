package org.rebrewu.questphase0;

import android.content.Context;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import org.libsdl.app.SDLActivity;

public final class SdlProbeActivity extends SDLActivity {
    static final String EXTRA_DIRECT = "direct";
    private static final String PAYLOAD = "libsplatpc_phase0_payload.so";

    static void installPayload(Context context) throws IOException {
        File staged = File.createTempFile("phase0-", ".so", context.getFilesDir());
        try {
            try (FileOutputStream output = new FileOutputStream(staged);
                    InputStream input = context.getAssets().open(PAYLOAD)) {
                if (!staged.setReadOnly()) {
                    throw new IOException("Cannot set payload read-only");
                }
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    output.write(buffer, 0, count);
                }
            }
            Files.move(staged.toPath(), payloadFile(context).toPath(), StandardCopyOption.ATOMIC_MOVE,
                    StandardCopyOption.REPLACE_EXISTING);
        } finally {
            Files.deleteIfExists(staged.toPath());
        }
    }

    private static File payloadFile(Context context) {
        return new File(context.getFilesDir(), PAYLOAD);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"splatpc_phase0"};
    }

    @Override
    protected String getMainSharedObject() {
        return getIntent().getBooleanExtra(EXTRA_DIRECT, false)
                ? payloadFile(this).getAbsolutePath() : super.getMainSharedObject();
    }

    @Override
    protected String[] getArguments() {
        return getIntent().getBooleanExtra(EXTRA_DIRECT, false)
                ? new String[] {"direct"} : new String[] {"loader", payloadFile(this).getAbsolutePath()};
    }
}
