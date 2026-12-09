"""Exercise the real CLI and discrete GPU with the bundled Japanese video."""
import argparse
import html
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("--model", type=Path)
    parser.add_argument("--task", choices=["translate", "transcribe"])
    args = parser.parse_args()
    cli = args.cli.resolve()
    model = ["--model", str(args.model.resolve())] if args.model else []
    sample = Path(__file__).resolve().parents[1] / "samples/barcelona.mp4"
    with tempfile.TemporaryDirectory() as folder:
        media = Path(folder) / "日語 sample.mp4"
        shutil.copyfile(sample, media)
        japanese = args.task == "transcribe"
        stem = media.stem + (".ja" if japanese else "")
        task_args = ["--task", args.task] if args.task else []
        original = media.with_name(stem + ".srt")
        original.write_bytes(b"existing subtitles")
        result = subprocess.run([str(cli), *model, *task_args, "--format", "srt,vtt,lrc", str(media)], capture_output=True,
                                encoding="utf-8", check=False)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        events = [json.loads(line) for line in result.stdout.splitlines()]
        running = next(e for e in events if e["event"] == "running")
        assert running["mode"] == "quality" and running["backend"].startswith("Vulkan"), running
        assert any(e["event"] == "vad" for e in events), events
        assert running["task"] == (args.task or "translate"), running
        done = events[-1]
        assert done["event"] == "done" and done["cues"] > 0, done
        output = Path(done["output"])
        assert output == media.with_name(stem + " (2).srt")
        assert original.read_bytes() == b"existing subtitles"
        vtt, lrc = output.with_suffix(".vtt"), output.with_suffix(".lrc")
        assert list(map(Path, done["outputs"])) == [output, vtt, lrc]
        web = vtt.read_text(encoding="utf-8").strip().split("\n\n")
        lyrics = lrc.read_text(encoding="utf-8").splitlines()
        assert web.pop(0) == "WEBVTT"
        assert len(web) == len(lyrics) == done["cues"]
        text = output.read_text(encoding="utf-8")
        assert re.search(r"[\u4e00-\u9fff]", text), text
        if japanese:
            assert re.search(r"[ぁ-んァ-ン]", text) and "[YOGURT_PRUNED]" not in text
            assert not media.with_suffix(".srt").exists()
        last = 0
        blocks = text.strip().split("\n\n")
        assert len(blocks) == done["cues"]
        for index, block in enumerate(blocks, 1):
            number, times, words = block.split("\n", 2)
            assert int(number) == index and words.strip()
            start, end = [milliseconds(t) for t in times.split(" --> ")]
            assert last <= start < end <= running["duration_ms"]
            web_times, web_text = web[index - 1].split("\n", 1)
            assert web_times == times.replace(",", ".") and html.unescape(web_text) == words
            assert lyrics[index - 1] == f"[{start//60000:02}:{start//1000%60:02}.{start//10%100:02}]{words}"
            last = end
        print(f"{running['device']} | {len(blocks)} cues | {done['inference_ms']} ms")


def milliseconds(stamp):
    h, m, s, ms = map(int, re.fullmatch(r"(\d{2,}):(\d\d):(\d\d),(\d{3})", stamp).groups())
    return ((h * 60 + m) * 60 + s) * 1000 + ms


if __name__ == "__main__":
    main()
