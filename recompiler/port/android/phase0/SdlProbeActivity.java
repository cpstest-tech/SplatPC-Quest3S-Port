package com.cpstest.splatquest.phase0;

import android.content.Context;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import org.libsdl.app.SDLActivity;

public final class SdlProbeActivity extends SDLActivity {
    static final String EXTRA_MODE = "mode";
    private static final String PAYLOAD = "libsplatquest_phase0_payload.so";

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
        return new String[] {"splatquest_phase0"};
    }

    @Override
    protected String getMainSharedObject() {
        return "loader".equals(mode()) ? super.getMainSharedObject() : payloadFile(this).getAbsolutePath();
    }

    @Override
    protected String[] getArguments() {
        return "loader".equals(mode()) ? new String[] {"loader", payloadFile(this).getAbsolutePath()}
                : new String[] {mode()};
    }

    @Override
    public void loadLibraries() {
        super.loadLibraries();
        if ("java".equals(mode())) {
            System.load(payloadFile(this).getAbsolutePath());
        }
    }

    private String mode() {
        String path = getIntent().getStringExtra(EXTRA_MODE);
        return path == null ? "loader" : path;
    }
}
