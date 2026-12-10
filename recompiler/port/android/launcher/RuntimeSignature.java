package com.cpstest.splatquest;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Base64;
import org.bouncycastle.math.ec.rfc8032.Ed25519;

final class RuntimeSignature {
    private static final byte[] ED25519_SPKI = {0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00};

    static boolean verify(String publicKey, String record, String encodedSignature) {
        try {
            byte[] key = Base64.getDecoder().decode(publicKey);
            byte[] signature = Base64.getDecoder().decode(encodedSignature);
            if (key.length != ED25519_SPKI.length + Ed25519.PUBLIC_KEY_SIZE
                    || !Arrays.equals(ED25519_SPKI, Arrays.copyOf(key, ED25519_SPKI.length))
                    || signature.length != Ed25519.SIGNATURE_SIZE) return false;
            byte[] payload = record.getBytes(StandardCharsets.UTF_8);
            return Ed25519.verify(signature, 0, key, ED25519_SPKI.length, payload, 0, payload.length);
        } catch (IllegalArgumentException e) {
            return false;
        }
    }

    private RuntimeSignature() {}
}
