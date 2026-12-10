package com.cpstest.splatquest;

import android.util.AtomicFile;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.DigestInputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import org.json.JSONException;
import org.json.JSONObject;

final class LauncherFiles {
    static final int JSON_LIMIT = 64 * 1024;
    static final long LIBRARY_LIMIT = 512L * 1024 * 1024;

    static boolean hashId(String text) {
        return text != null && text.matches("[a-f0-9]{64}");
    }

    static String read(InputStream input, int limit) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[8192];
        int count;
        while ((count = input.read(buffer)) != -1) {
            if (count > limit - bytes.size()) throw new IOException("Text file exceeds the size limit");
            bytes.write(buffer, 0, count);
        }
        return new String(bytes.toByteArray(), StandardCharsets.UTF_8);
    }

    static JSONObject readJson(File file) throws IOException, JSONException {
        try (InputStream input = Files.newInputStream(file.toPath())) {
            return new JSONObject(read(input, JSON_LIMIT));
        }
    }

    static void write(File file, String text) throws IOException {
        File parent = file.getParentFile();
        if (!parent.mkdirs() && !parent.isDirectory()) throw new IOException("Cannot create " + parent);
        AtomicFile atomic = new AtomicFile(file);
        FileOutputStream output = atomic.startWrite();
        try {
            output.write(text.getBytes(StandardCharsets.UTF_8));
            atomic.finishWrite(output);
        } catch (IOException e) {
            atomic.failWrite(output);
            throw e;
        }
    }

    private static MessageDigest sha256() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }

    private static String hex(byte[] bytes) {
        char[] result = new char[bytes.length * 2];
        String digits = "0123456789abcdef";
        for (int i = 0; i < bytes.length; i++) {
            result[2 * i] = digits.charAt((bytes[i] & 0xff) >>> 4);
            result[2 * i + 1] = digits.charAt(bytes[i] & 0x0f);
        }
        return new String(result);
    }

    static String digest(File file) throws IOException {
        MessageDigest sha = sha256();
        try (DigestInputStream stream = new DigestInputStream(Files.newInputStream(file.toPath()), sha)) {
            byte[] buffer = new byte[128 * 1024];
            long total = 0;
            int count;
            while ((count = stream.read(buffer)) != -1) {
                total += count;
                if (total > LIBRARY_LIMIT) throw new IOException("Library exceeds the size limit");
            }
        }
        return hex(sha.digest());
    }

    static void installLibrary(InputStream source, File target, String expected) throws IOException {
        File parent = target.getParentFile();
        if (!parent.mkdirs() && !parent.isDirectory()) throw new IOException("Cannot create " + parent);
        File staged = File.createTempFile("library-", ".tmp", parent);
        try {
            MessageDigest sha = sha256();
            try (FileOutputStream output = new FileOutputStream(staged)) {
                if (!staged.setReadOnly()) throw new IOException("Cannot make the library read-only");
                byte[] buffer = new byte[128 * 1024];
                int count;
                long total = 0;
                while ((count = source.read(buffer)) != -1) {
                    total += count;
                    if (total > LIBRARY_LIMIT) throw new IOException("Library exceeds the size limit");
                    output.write(buffer, 0, count);
                    sha.update(buffer, 0, count);
                }
                output.getFD().sync();
            }
            if (!expected.equals(hex(sha.digest()))) throw new IOException("Library hash mismatch");
            Files.move(staged.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE,
                    StandardCopyOption.REPLACE_EXISTING);
        } finally {
            Files.deleteIfExists(staged.toPath());
        }
    }

    private LauncherFiles() {}
}
