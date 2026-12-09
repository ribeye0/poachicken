"""Time single-file Q8_0 and F16 translations on each Vulkan GPU and the CPU."""
import argparse
import hashlib
import json
from pathlib import Path
from statistics import median
import subprocess
import tempfile
from time import perf_counter_ns


def benchmark(cli, clip, model_dir, label, backend, device_args, work):
    results = {"q8": [], "f16": []}
    output = work / "clip.srt"
    for run in range(4):  # Run zero warms each model on this device.
        for precision in (("q8", "f16") if run % 2 == 0 else ("f16", "q8")):
            args = [cli, *device_args, "--threads", "8", "--task", "translate", "--mode", "speed",
                    "--precision", precision, "--format", "srt", "--output", output]
            if model_dir:
                filename = "ja-zh-q8_0.bin" if precision == "q8" else "ja-zh-f16.bin"
                args.extend(["--model", model_dir / filename])
            start = perf_counter_ns()
            proc = subprocess.run([*args, "--", clip], capture_output=True, encoding="utf-8")
            elapsed = (perf_counter_ns() - start) / 1e9
            if proc.returncode:
                raise RuntimeError(f"{label} {precision}: {proc.stdout}\n{proc.stderr}")
            events = [json.loads(line) for line in proc.stdout.splitlines()]
            running = next(event for event in events if event["event"] == "running")
            done = events[-1]
            if (running["backend"] != backend or running["threads"] != 8 or
                    running["mode"] != "speed" or running["task"] != "translate" or
                    done["event"] != "done" or done["cues"] < 1):
                raise RuntimeError(f"Unexpected inference configuration or result: {running}, {done}")
            timings = dict(load_s=done["load_ms"] / 1000, inference_s=done["inference_ms"] / 1000,
                           total_s=elapsed)
            print(json.dumps(dict(device=label, backend=backend, precision=precision, run=run,
                                  warmup=run == 0, srt_sha256=hashlib.sha256(output.read_bytes()).hexdigest(),
                                  **timings), ensure_ascii=False), flush=True)
            output.unlink()
            if run:
                results[precision].append(timings)
    for precision, rows in results.items():
        medians = {key: round(median(row[key] for row in rows), 3) for key in rows[0]}
        print(json.dumps(dict(device=label, precision=precision, median=medians), ensure_ascii=False), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("clip", type=Path)
    parser.add_argument("--model-dir", type=Path, help="Optional directory with ja-zh-q8_0.bin and ja-zh-f16.bin")
    args = parser.parse_args()
    cli = args.cli.resolve()
    probe = subprocess.check_output([cli, "--devices"], encoding="utf-8")
    devices = json.loads(probe)["devices"]
    with tempfile.TemporaryDirectory() as temp:
        for gpu in devices:
            index = str(gpu["index"])
            benchmark(cli, args.clip.resolve(), args.model_dir, gpu["name"], "Vulkan" + index,
                      ["--device", index], Path(temp))
        benchmark(cli, args.clip.resolve(), args.model_dir, "CPU", "CPU", ["--cpu"], Path(temp))


if __name__ == "__main__":
    main()
