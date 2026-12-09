"""Assemble a portable x86-64 release from built executables and redistributable runtimes."""
import argparse
import mmap
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def copy(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)


def output(*args):
    return subprocess.check_output(args, text=True)


def check_windows_build_paths(package):
    prefixes = set()
    for root in (ROOT, Path.home()):
        if root == root.parent:
            continue
        for separator in ("/", "\\"):
            prefix = root.as_posix().replace("/", separator) + separator
            prefixes.update(prefix.encode(encoding) for encoding in ("utf-8", "utf-16-le"))
    for path in package.rglob("*"):
        if path.suffix.lower() in {".exe", ".dll"}:
            with path.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data:
                if any(data.find(prefix) >= 0 for prefix in prefixes):
                    raise RuntimeError(f"Local build path in {path.relative_to(package)}; rebuild with path remapping")


def bundle_linux(stage, binaries, qt):
    plugins = ["platforms/libqxcb.so", "platforms/libqoffscreen.so", "platforms/libqwayland*.so",
               "tls/libqopensslbackend.so", "wayland-shell-integration/*.so",
               "wayland-decoration-client/*.so", "wayland-graphics-integration-client/*.so",
               "xcbglintegrations/*.so"]
    for pattern in plugins:
        for source in qt.glob(pattern):
            target = stage / "plugins" / source.relative_to(qt)
            copy(source, target)
            binaries.append(target)
    if not (stage / "plugins/platforms/libqxcb.so").exists():
        raise RuntimeError("Qt XCB platform plugin is missing")
    # These libraries are dlopened by Qt's TLS backend.
    ssl = Path("/usr/lib/x86_64-linux-gnu")
    pending = binaries + [ssl / "libssl.so.3", ssl / "libcrypto.so.3"]
    libraries = {p.name: p for p in pending[-2:]}
    system = re.compile(r"^(ld-linux|lib(c|m|mvec|dl|rt|pthread|resolv|util|anl)\.so\.)")
    for src in pending:
        dependencies = output("ldd", str(src))
        if "not found" in dependencies:
            raise RuntimeError(dependencies)
        for name, path in re.findall(r"^\s*(\S+) => (/\S+)", dependencies, re.M):
            if not system.match(name):
                libraries[name] = Path(path)
    packages = set()
    for name, src in libraries.items():
        target = stage / "lib" / name
        copy(src, target)
        binaries.append(target)
        # Resolve Ubuntu's merged-/usr aliases when looking up license files.
        for candidate in (str(src.resolve()), str(src.resolve()).removeprefix("/usr")):
            result = subprocess.run(["dpkg-query", "-S", candidate], text=True, capture_output=True)
            if result.returncode == 0:
                packages.add(result.stdout.split(":")[0])
                break
    packages.update(["opencc", "libopencc-data"])
    for name in packages:
        doc = Path("/usr/share/doc") / name / "copyright"
        if doc.is_file():
            copy(doc, stage / "licenses/ubuntu" / name)
    for src in Path("/usr/share/common-licenses").glob("*"):
        if src.is_file():
            copy(src, stage / "licenses/ubuntu/common-licenses" / src.name)
    for binary in binaries:
        rel = os.path.relpath(stage / "lib", binary.parent)
        rpath = "$ORIGIN" if rel == "." else "$ORIGIN/" + rel
        subprocess.run(["patchelf", "--set-rpath", rpath, binary], check=True)


def bundle_windows(stage, binaries, qt, dll_dir, compiler_bin):
    for relative in ["platforms/qwindows.dll", "platforms/qoffscreen.dll",
                     "styles/qmodernwindowsstyle.dll", "tls/qschannelbackend.dll"]:
        target = stage / "plugins" / relative
        copy(qt / relative, target)
        binaries.append(target)
    dlls = {p.name.lower(): p for p in dll_dir.glob("*.dll")}
    if compiler_bin:
        for name in ("libstdc++-6.dll", "libgcc_s_seh-1.dll", "libgomp-1.dll", "libwinpthread-1.dll"):
            copy_from = compiler_bin / name
            if copy_from.is_file():
                dlls[name] = copy_from
    seen = set()
    # objdump reads the target's PE import table, including when cross-packaging.
    for exe in binaries:
        for dll in re.findall(r"DLL Name: (\S+)", output("objdump", "-p", exe)):
            name = dll.lower()
            if name in seen:
                continue
            seen.add(name)
            if name in dlls:
                src = dlls[name]
                dest = stage / src.name
                copy(src, dest)
                binaries.append(dest)
            elif name.startswith(("qt6", "lib", "msvcp1", "vcruntime", "vulkan", "icu")):
                raise RuntimeError(f"missing runtime {dll} for {exe.name}")
    shutil.copytree(dll_dir.parent / "share/licenses", stage / "licenses/msys2")


def make_package(a):
    win = a.target == "windows"
    suffix = ".exe" if win else ""
    label = "poachicken-" + a.target + "-x64"
    archive_name = label + (".zip" if win else ".tar.gz")
    a.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=a.out) as tmp:
        package = Path(tmp) / label
        stage = package / "app"
        stage.mkdir(parents=True)
        (package / "models").mkdir(parents=True)
        version = (ROOT / "VERSION").read_text().strip()
        if not re.fullmatch(r"(?:0|[1-9][0-9]{0,8})(?:\.(?:0|[1-9][0-9]{0,8})){2}", version):
            raise ValueError("VERSION must be MAJOR.MINOR.PATCH")
        (stage / "VERSION").write_text(version + "\n", encoding="ascii")
        go_env = dict(os.environ, GOOS=a.target, GOARCH="amd64", CGO_ENABLED="0")
        if not re.fullmatch(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", a.release_repo):
            raise ValueError("Expected a GitHub owner/repository")
        flags = "-s -w -X main.repository=" + a.release_repo
        if win:
            flags += " -H windowsgui"
        subprocess.run([a.go, "build", "-trimpath", "-buildvcs=false", "-ldflags", flags,
                        "-o", str((stage / ("poachicken-update" + suffix)).resolve()), "."],
                       cwd=ROOT / "updater", env=go_env, check=True)
        binaries = []
        for name, folder in [("poachicken", a.bin), ("poachicken-cli", a.bin), ("poachicken-cli-cpu", a.bin),
                             ("ffmpeg", a.ffmpeg / "bin"), ("ffprobe", a.ffmpeg / "bin"),
                             ("opencc", a.opencc.parent)]:
            target = stage / (name + suffix)
            copy(folder / target.name, target)
            binaries.append(target)
        if win:
            copy(a.bin / "poachicken-launcher.exe", package / "poachicken.exe")
            bundle_windows(stage, binaries, a.qt_plugins, a.dll_dir, a.compiler_bin)
        else:
            bundle_linux(stage, binaries, a.qt_plugins)
            copy(ROOT / "packaging/linux-launcher.sh", package / "poachicken")
            (package / "poachicken").chmod(0o755)
        (stage / "qt.conf").write_text("[Paths]\nPrefix=.\nPlugins=plugins\n", encoding="utf-8")
        config = a.dicts / "s2tw.json"
        for filename in ["s2tw.json", *set(re.findall(r'"file"\s*:\s*"([^"]+)"', config.read_text(encoding="utf-8")))]:
            copy(a.dicts / filename, stage / "share/opencc" / filename)
        copy(a.font, stage / "share/fonts/NotoSansCJK-Regular.ttc")
        copy(a.font_license, stage / "licenses/Noto-OFL.txt")
        copy(a.ffmpeg / "LICENSE.txt", stage / "licenses/FFmpeg.txt")
        if a.extra_licenses:
            shutil.copytree(a.extra_licenses, stage / "licenses/redistributed")
        copy(ROOT / "LICENSE", stage / "licenses/Poachicken-MIT.txt")
        copy(ROOT / "docs/third-party-sources.md", stage / "licenses/third-party-sources.md")
        copy(a.whisper_license, stage / "licenses/whisper.cpp.txt")
        copy(a.kaldi_license, stage / "licenses/kaldi-native-fbank.txt")
        for license_file in (ROOT / "assets").rglob("*.txt"):
            copy(license_file, stage / "licenses" / license_file.name)
        out = Path(tmp) / archive_name
        if win:
            check_windows_build_paths(package)
            with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
                for file in sorted(package.rglob("*")):
                    if file.is_file() or file == package / "models":
                        z.write(file, file.relative_to(package.parent))
        else:
            with tarfile.open(out, "w:gz", compresslevel=1) as tar:
                tar.add(package, arcname=label)
        os.replace(out, a.out / archive_name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=["windows", "linux"])
    for option in ("bin", "qt-plugins", "ffmpeg", "opencc", "dicts", "font",
                   "font-license", "whisper-license", "kaldi-license", "out"):
        parser.add_argument("--" + option, required=True, type=Path)
    parser.add_argument("--dll-dir", type=Path)
    parser.add_argument("--compiler-bin", type=Path)
    parser.add_argument("--extra-licenses", type=Path)
    parser.add_argument("--go", default=os.environ.get("POACHICKEN_GO", "go"), help="Go 1.22+ compiler used at packaging time")
    parser.add_argument("--release-repo", default="ribeye0/poachicken", help="GitHub repository hosting signed releases")
    args = parser.parse_args()
    if args.target == "windows" and not args.dll_dir:
        parser.error("--dll-dir is required for Windows")
    make_package(args)
