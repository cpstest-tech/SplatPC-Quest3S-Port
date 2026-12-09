#!/usr/bin/env python3
"""Write the signed Quest runtime feed from the prepared Android distribution."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
from urllib.parse import urlparse


def version_code(version):
    major, minor, patch = (int(value) for value in version.split("."))
    if not (0 <= major <= 99999 and 0 <= minor < 100 and 0 <= patch < 100):
        raise ValueError("invalid version")
    return major * 10000 + minor * 100 + patch


def artifact(directory, filename, base_url):
    with (directory / filename).open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    return {"url": base_url.rstrip("/") + "/" + filename, "sha256": digest}


def create_feed(directory, version, base_url, minimum, private_key):
    code = version_code(version)
    if not 0 < minimum <= code or urlparse(base_url).scheme != "https":
        raise ValueError("invalid minimum launcher version or non-HTTPS asset URL")
    compat = json.loads((directory / "quest-compat.json").read_text())
    launcher = artifact(directory, "SplatPC-Quest-Launcher.apk", base_url)
    sdk = artifact(directory, f"splatpc-runtime-android-{version}.zip", base_url)
    runtime = artifact(directory, f"splatpc-runtime-android-{version}.so", base_url)
    runtime.update(abi=compat["abi"], codegen_ids=[compat["codegen_id"]])
    record = "\n".join(("SplatPC-Quest-release-v1", "stable", version, str(code), str(minimum),
                        runtime["abi"], runtime["sha256"], ",".join(runtime["codegen_ids"]),
                        launcher["sha256"], sdk["sha256"], ""))
    with tempfile.TemporaryDirectory() as temporary:
        data = Path(temporary) / "record.txt"
        data.write_bytes(record.encode("utf-8"))
        signed = subprocess.check_output([
            "openssl", "pkeyutl", "-sign", "-rawin", "-inkey", str(private_key), "-in", str(data),
        ])
    runtime["sig"] = base64.b64encode(signed).decode("ascii")
    return {
        "channel": "stable",
        "version": version,
        "version_code": code,
        "min_launcher_version_code": minimum,
        "runtime": runtime,
        "launcher": launcher,
        "sdk": sdk,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--base-url", required=True)
    parser.add_argument("--min-launcher-code", type=int, default=1)
    parser.add_argument("--sign-key", type=Path, required=True)
    args = parser.parse_args()
    feed = create_feed(args.directory, args.version, args.base_url, args.min_launcher_code, args.sign_key)
    (args.directory / "update.json").write_text(json.dumps(feed, indent=2) + "\n")


if __name__ == "__main__":
    main()
