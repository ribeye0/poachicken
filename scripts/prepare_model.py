"""Reproduce the F16 GGML weights from the original fine-tune."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from urllib.request import urlopen


ROOT = Path(__file__).resolve().parents[1]
MODEL = "chickenrice0721/whisper-large-v2-translate-zh-v0.2-st"
REVISION = "cc6f01704d188c6ed2d1ab84b83734f964c9a45a"
CONVERTER_REV = "45acbbae461c975622bdb6093176b6ddabd1b9ff"
F16_SHA = "00fe516cd24ee3dc85ab7b2e723910209e8d5deef37ff0c43d55b0ac05802ea8"
MEL_SHA = "7450ae70723a5ef9d341e3cee628c7cb0177f36ce42c44b7ed2bf3325f0f6d4c"


def digest(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--whisper-source", type=Path, default=ROOT / "build/_deps/whisper_cpp-src")
    cli.add_argument("--output", type=Path, default=ROOT / "models/ja-zh-f16.bin")
    args = cli.parse_args()
    target = args.output.resolve()
    if target.exists():
        if digest(target) == F16_SHA:
            print(target)
            return
        cli.error("Output already exists with a different digest.")
    revision = subprocess.check_output(
        ["git", "-C", str(args.whisper_source), "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != CONVERTER_REV:
        cli.error(f"Use whisper.cpp at {CONVERTER_REV}.")
    from huggingface_hub import snapshot_download
    snapshot = snapshot_download(MODEL, revision=REVISION)
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as temporary:
        work = Path(temporary)
        filters = work / "whisper/assets/mel_filters.npz"
        filters.parent.mkdir(parents=True)
        with urlopen("https://raw.githubusercontent.com/openai/whisper/v20250625/whisper/assets/mel_filters.npz", timeout=60) as response:
            filters.write_bytes(response.read())
        if digest(filters) != MEL_SHA:
            raise ValueError("Unexpected mel filter checksum.")
        subprocess.run([sys.executable, str(args.whisper_source / "models/convert-h5-to-ggml.py"),
                        snapshot, str(work), str(work)], check=True)
        model = work / "ggml-model.bin"
        if digest(model) != F16_SHA:
            raise ValueError("F16 checksum differs from the tested model.")
        # Move only fully written, verified weights into the discovery path.
        os.replace(model, target)
    print(target)


if __name__ == "__main__":
    main()
