"""Run directory discovery, inference, and export against a mixed media tree."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    args = parser.parse_args()
    cli = args.cli.resolve()
    sample = Path(__file__).resolve().parents[1] / "samples/barcelona.mp4"
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        nested = root / "子資料夾"
        nested.mkdir()
        shutil.copyfile(sample, root / "01 影片.MP4")
        shutil.copyfile(sample, nested / "無副檔名")
        def ffmpeg(*args):
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", *args], check=True)

        ffmpeg("-i", sample, "-vn", nested / "訪談.wav")
        ffmpeg("-i", sample, "-an", "-c:v", "copy", root / "沒有音軌.mp4")
        ffmpeg("-f","lavfi","-i","anullsrc=r=16000:cl=mono","-t","2",root / "02 靜音.wav")
        ffmpeg("-i",sample,"-frames:v","1",root / "封面.jpg")
        for name in ["說明.txt","假影片.mp4","參考.srt","播放清單.m3u8"]:
            (root / name).write_text("不是錄音\n", encoding="utf-8")
        (nested / "損壞.mp4").write_bytes(sample.read_bytes()[:24])
        existing = root / "01 影片.srt"
        existing.write_bytes(b"existing subtitles")
        try:
            (nested / "loop").symlink_to(root, target_is_directory=True)
        except OSError:
            pass  # Creating symlinks can require additional privileges on Windows.

        result = subprocess.run([cli,"--format","srt,vtt,lrc",root],
                                capture_output=True,encoding="utf-8",timeout=180)
        events = [json.loads(line) for line in result.stdout.splitlines()]
        summary = events[-1]
        assert result.returncode == 1 and summary == {
            "event":"batch-done", "completed":3, "failed":2, "skipped":7, "total":5
        }, (events, result.stderr)
        errors = {Path(e["file"]).as_posix():e for e in events if e["event"] == "batch-file-error"}
        assert set(errors) == {"02 靜音.wav","子資料夾/損壞.mp4"}, errors
        assert errors["子資料夾/損壞.mp4"]["args"][0].strip()
        workers = next((e["workers"] for e in events if e["event"]=="batch-pool"),1)
        assert 1 <= sum(e["event"] == "loading" for e in events) <= workers
        assert all(e["mode"] == "quality" and e["backend"].startswith("Vulkan")
                   for e in events if e["event"] == "running")
        vad_events = [e for e in events if e["event"] == "vad"]
        assert len(vad_events) == 3
        assert all(e["threshold"] == 0.30 and e["silence_ms"] == 350 for e in vad_events)
        assert all(e["backend"] in {"CPU FP32", "Vulkan FP16"} for e in vad_events)
        assert existing.read_bytes() == b"existing subtitles"
        expected = {existing, root / "參考.srt"}
        for stem in [root / "01 影片 (2)", nested / "訪談", nested / "無副檔名"]:
            for ext in [".srt",".vtt",".lrc"]:
                expected.add(stem.with_suffix(ext))
        actual = {path for path in root.rglob("*") if path.suffix in {".srt",".vtt",".lrc"}}
        assert actual == expected, actual ^ expected
        empty = root / "空資料夾"
        empty.mkdir()
        (empty / "備註.txt").write_text("notes")
        events = subprocess.check_output([cli,empty],encoding="utf-8").splitlines()
        assert json.loads(events[-1]) == {
            "event":"batch-done", "completed":0, "failed":0, "skipped":1, "total":0
        }
        # Central exports must keep same-named inputs and multi-format groups distinct.
        albums = root / "專輯"
        for name in ("A", "B"):
            (albums / name).mkdir(parents=True)
            shutil.copyfile(sample, albums / name / "訪談.mp4")
        shared = root / "工具" / "sub"
        result = subprocess.check_output([cli, "--output-dir", shared, "--format", "srt,vtt,lrc", albums],
                                         encoding="utf-8", stderr=subprocess.PIPE, timeout=180)
        assert json.loads(result.splitlines()[-1])["completed"] == 2
        assert {path.name for path in shared.iterdir()} == {
            f"{name}.{ext}" for name in ("訪談", "訪談 (2)") for ext in ("srt", "vtt", "lrc")
        }
        assert not list(albums.rglob("*.srt"))
        serial = root / "serial"
        subprocess.run([cli,"--jobs","1","--output-dir",serial,"--format","srt,vtt,lrc",albums],
                       check=True,capture_output=True,timeout=180)
        assert {p.name:p.read_bytes() for p in shared.iterdir()} == {p.name:p.read_bytes() for p in serial.iterdir()}
        forced = subprocess.run([cli, "--mode", "quality", "--vad-cpu", "--output-dir",
                                 root / "cpu-vad", albums], check=True, capture_output=True,
                                encoding="utf-8", timeout=180)
        events = [json.loads(line) for line in forced.stdout.splitlines()]
        assert [e["backend"] for e in events if e["event"] == "vad"] == ["CPU FP32"] * 2
        assert all(e["backend"].startswith("Vulkan") for e in events if e["event"] == "running")
        def batch(*flags):
            rows = subprocess.check_output([cli, "--format", "lrc,srt,vtt", "--output-dir",
                                            shared, *flags, albums], encoding="utf-8", stderr=subprocess.PIPE)
            return [json.loads(line) for line in rows.splitlines()]

        again = batch("--vad-threshold", "0.30", "--vad-silence-ms", "350")
        assert again[-1]["reused"] == 2 and again[-1]["completed"] == 0
        assert not any(row["event"] == "decode" for row in again)
        reused = next(row for row in again if row["event"] == "batch-resume")
        assert set(map(Path, reused["outputs"])) == set(shared.iterdir())
        edited = shared / "訪談.vtt"
        edited.write_text("手動校訂", encoding="utf-8")
        repaired = batch()
        assert repaired[-1]["reused"] == repaired[-1]["completed"] == 1
        assert edited.read_text(encoding="utf-8") == "手動校訂"
        assert (shared / "訪談 (3).vtt").is_file()
        assert batch("--redo")[-1]["completed"] == 2
        custom = ["--vad-threshold", "0.25", "--vad-silence-ms", "600"]
        changed = batch(*custom)
        assert changed[-1]["completed"] == 2
        detections = [e for e in changed if e["event"] == "vad"]
        assert len(detections) == 2 and all(e["threshold"] == 0.25 and e["silence_ms"] == 600 for e in detections)
        assert batch(*custom)[-1]["reused"] == 2
        # Selecting two individual files must not process their unselected sibling.
        first, second = [albums / name / "訪談.mp4" for name in ("A", "B")]
        shutil.copyfile(sample, albums / "A" / "未選.mp4")
        selection = [second, first, second]
        selected = subprocess.check_output([cli, *selection], encoding="utf-8", stderr=subprocess.PIPE)
        assert json.loads(selected.splitlines()[-1])["completed"] == 2
        assert set(albums.rglob("*.vtt")) == {first.with_suffix(".vtt"), second.with_suffix(".vtt")}
        manifest = root / "選取清單.json"
        manifest.write_text(json.dumps([str(first), str(second)], ensure_ascii=False), encoding="utf-8")
        resumed = subprocess.check_output([cli, "--input-list", manifest], encoding="utf-8", stderr=subprocess.PIPE)
        assert json.loads(resumed.splitlines()[-1])["reused"] == 2
        if os.name == "posix" and os.geteuid() != 0:
            blocked = albums / "B"
            previous_mode = blocked.stat().st_mode
            blocked.chmod(0o555)
            try:
                for source in (albums, blocked / "訪談.mp4"):
                    result = subprocess.run([cli, "--redo", source], capture_output=True, encoding="utf-8", timeout=30)
                    events = [json.loads(line) for line in result.stdout.splitlines()]
                    assert result.returncode == 1 and events[-1].get("code") == "output-unwritable", events
                    assert Path(events[-1]["directory"]) == blocked
                    assert not any(e["event"] in {"decode","loading","running"} for e in events)
            finally:
                blocked.chmod(previous_mode)
        print("Batch passed: 3 translated, 1 silent and 1 damaged file reported, 7 ignored, 9 new subtitles.")


if __name__ == "__main__":
    main()
