package com.cpstest.splatquest;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;

public final class RuntimeSignatureTest {
    public static void main(String[] args) throws Exception {
        String record = new String(Files.readAllBytes(Paths.get(args[0])), StandardCharsets.UTF_8);
        if (!RuntimeSignature.verify(args[1], record, args[2])) throw new AssertionError("Valid Ed25519 signature rejected");
        if (RuntimeSignature.verify(args[1], record + "x", args[2])) throw new AssertionError("Changed record accepted");
        if (RuntimeSignature.verify(args[1], record, "*")) throw new AssertionError("Invalid signature encoding accepted");
        if (RuntimeSignature.verify("MCowBQYDK2VwAyEA", record, args[2])) throw new AssertionError("Truncated key accepted");
    }
}
