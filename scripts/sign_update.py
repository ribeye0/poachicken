"""Sign both portable packages and insert the verification data into Markdown release notes."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ARCHIVES = ("poachicken-windows-x64.zip", "poachicken-linux-x64.tar.gz")
MARKER = "<!-- poachicken-update-v1"


def sign(archive, version, key):
    with archive.open("rb") as stream:
        size = archive.stat().st_size
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    with tempfile.TemporaryDirectory() as tmp:
        payload = Path(tmp) / "payload"
        payload.write_bytes(f"poachicken-update-v1\n{version}\n{archive.name}\n{size}\n{digest}\n".encode())
        signature = subprocess.check_output(["openssl", "pkeyutl", "-sign", "-rawin",
                                             "-inkey", key, "-in", payload])
    return dict(version=version, name=archive.name, size=size, sha256=digest,
                signature=base64.b64encode(signature).decode())


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path, help="Directory containing both complete archives")
    p.add_argument("--notes", required=True, type=Path, help="Markdown release notes to create or update")
    p.add_argument("--key", required=True, type=Path, help="Private Ed25519 release key")
    args = p.parse_args()
    public = subprocess.check_output(["openssl", "pkey", "-in", args.key, "-pubout"])
    if public.strip() != (ROOT / "updater/release-public.pem").read_bytes().strip():
        p.error("Key does not match the updater's embedded public key")
    version = (ROOT / "VERSION").read_text().strip()
    records = [sign(args.directory / name, version, args.key) for name in ARCHIVES]
    block = f"{MARKER}\n{json.dumps(records, indent=2)}\n-->"
    notes = args.notes.read_text(encoding="utf-8") if args.notes.exists() else ""
    if MARKER in notes:
        before, _, after = notes.partition(MARKER)
        _, end, tail = after.partition("-->")
        if not end or MARKER in after:
            p.error("Expected one complete update block in the existing notes")
        notes = before + block + tail
    else:
        if notes:
            notes = notes.rstrip("\n") + "\n\n"
        notes += block + "\n"
    args.notes.write_text(notes, encoding="utf-8")


if __name__ == "__main__":
    main()
