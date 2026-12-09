"""Create the signed release descriptor for one complete portable archive."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("archive", type=Path)
    p.add_argument("--key", type=Path, required=True, help="Private Ed25519 release key")
    args = p.parse_args()
    names = {"poachicken-windows-x64.zip", "poachicken-linux-x64.tar.gz"}
    if args.archive.name not in names:
        p.error("Sign a full Windows or Linux portable archive")
    public = subprocess.check_output(["openssl", "pkey", "-in", args.key, "-pubout"])
    if public.strip() != (ROOT / "updater/release-public.pem").read_bytes().strip():
        p.error("Key does not match the updater's embedded public key")
    version = (ROOT / "VERSION").read_text().strip()
    size = args.archive.stat().st_size
    with args.archive.open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    with tempfile.TemporaryDirectory() as tmp:
        payload = Path(tmp) / "payload"
        payload.write_bytes(f"poachicken-update-v1\n{version}\n{args.archive.name}\n{size}\n{digest}\n".encode())
        signature = subprocess.check_output(["openssl", "pkeyutl", "-sign", "-rawin",
                                             "-inkey", args.key, "-in", payload])
    record = dict(version=version, name=args.archive.name, size=size, sha256=digest,
                  signature=base64.b64encode(signature).decode())
    target = args.archive.with_name(args.archive.name.split(".")[0] + ".update.json")
    target.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
