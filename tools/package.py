"""Build a native Planforge desktop archive or collect verified CI packages."""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PRESETS = {"windows": "msvc-release", "macos": "macos", "linux": "linux"}
VERSION = re.search(r"project\(Planforge VERSION ([\d.]+)", (ROOT / "CMakeLists.txt").read_text(
    encoding="utf-8")).group(1)


def checksum(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return f"{digest.hexdigest()}  {path.name}\n"


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def clean_output(output):
    out = ROOT / "out"
    if output != out or out.is_symlink() or out.resolve() != out:
        raise SystemExit("--clean only supports the project's real out directory")
    for item in out.iterdir():
        if item.is_symlink() or not item.is_dir():
            item.unlink()
        elif item.resolve() != item:
            raise SystemExit(f"Refusing to clean redirected directory: {item}")
        else:
            shutil.rmtree(item)


def package(build, output, ci=False, clean=False):
    system = {"Darwin": "macos"}.get(platform.system(), platform.system().lower())
    machine = platform.machine().lower()
    arch = {"amd64": "x64", "x86_64": "x64", "aarch64": "arm64"}.get(machine, machine)
    if system not in PRESETS or arch not in ("arm64", "x64"):
        raise SystemExit(f"Unsupported host: {system}/{arch}")
    if system == "windows" and not os.getenv("VSCMD_ARG_TGT_ARCH"):
        # Reuse the repository's vswhere discovery in a regular terminal.
        env = subprocess.check_output(
            ["cmd.exe", "/d", "/u", "/c", r".vscode\msvc.cmd", "set"],
            cwd=ROOT, encoding="utf-16le")
        for entry in env.splitlines():
            key, sep, value = entry.partition("=")
            if key and sep:
                os.environ[key] = value
    if system == "windows":
        arch = os.environ["VSCMD_ARG_TGT_ARCH"].lower()
        if arch != "x64":
            raise SystemExit("Use the MSVC x64 developer environment")
    if build is None:
        build = ROOT / "build" / f"package-{system}-{arch}"
        if clean:
            if build.resolve() != build:
                raise SystemExit(f"Refusing to clean redirected build directory: {build}")
            clean_output(output)
        # Let CMake reset its cache and build products without removing vcpkg_installed.
        configure_flags = ["--fresh"] if clean else []
        build_flags = ["--clean-first"] if clean else []
        run("cmake", *configure_flags, "--preset", PRESETS[system], "-B", build, "-DBUILD_TESTING=OFF",
            "-DPLANFORGE_BUILD_GUI=ON")
        run("cmake", "--build", build, *build_flags, "--target", "planforge", "planforge-cli",
            "--parallel", "3")
    cache = (build / "CMakeCache.txt").read_text(encoding="utf-8").splitlines()
    if "CMAKE_BUILD_TYPE:STRING=Release" not in cache or (
            f"CMAKE_PROJECT_VERSION:STATIC={VERSION}" not in cache):
        raise SystemExit(f"Expected Planforge {VERSION} Release build in {build}")

    name = f"planforge-{VERSION}-{system}-{arch}-portable"
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        stage = Path(tmp) / name
        run("cmake", "--install", build, "--prefix", stage)
        if system == "windows":
            # Keep the Qt runtime beside both executables for Windows DLL lookup.
            bindir = stage / "bin"
            for entry in list(bindir.iterdir()):
                entry.rename(stage / entry.name)
            bindir.rmdir()
            (stage / "qt.conf").write_text("[Paths]\nPrefix = .\nPlugins = plugins\n", encoding="ascii")
        (stage / "planforge.portable").touch()
        wrapper = ["xvfb-run", "-a"] if system == "linux" and not os.getenv("DISPLAY") else []
        run(*wrapper, "cmake", f"-DPLANFORGE_INSTALL_PREFIX={stage.as_posix()}",
            "-DPLANFORGE_CHECK_FAILURES=ON", "-P", "cmake/verify_deployment.cmake")
        if not (stage / "data" / "libraries").is_dir():
            raise SystemExit("Portable mode was not activated. Rebuild the application.")
        # Exclude settings created by deployment checks.
        (stage / "data").rename(Path(tmp) / "probe-data")
        (stage / "data" / "libraries").mkdir(parents=True)
        shutil.copytree(ROOT / "examples", stage / "examples")
        shutil.copy2(ROOT / "LICENSE", stage)
        if system == "windows":
            archive = Path(tmp) / (name + ".zip")
            with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
                for file in sorted(stage.rglob("*")):
                    if file.is_file() or file.is_dir():
                        z.write(file, file.relative_to(tmp))
            # Verify what a user actually extracts, with the SDK removed from PATH.
            clean = Path(tmp) / "unpacked"
            with zipfile.ZipFile(archive) as z:
                z.extractall(clean)
            run("cmake", f"-DPLANFORGE_INSTALL_PREFIX={(clean / name).as_posix()}",
                "-P", "cmake/verify_deployment.cmake")
        else:
            archive = Path(tmp) / (name + ".tar.gz")
            with tarfile.open(archive, "w:gz") as tar:
                tar.add(stage, arcname=name)
        if ci:
            sidecar = Path(str(archive) + ".sha256")
            sidecar.write_text(checksum(archive), encoding="ascii")
            sidecar.replace(output / sidecar.name)
        print(archive.replace(output / archive.name))


def collect(source, output, require_all):
    packages = {}
    systems = set()
    for file in sorted(source.rglob("planforge-*")):
        match = re.fullmatch(r"planforge-([\d.]+)-(windows|linux|macos)-(x64|arm64)-portable\.(zip|tar\.gz)",
                             file.name)
        if not match:
            continue
        version, system, _, ext = match.groups()
        if version != VERSION or (system == "windows") != (ext == "zip"):
            raise SystemExit(f"Unexpected version or format: {file}")
        if file.name in packages:
            raise SystemExit(f"Duplicate package: {file.name}")
        sidecar = Path(str(file) + ".sha256")
        if not sidecar.is_file() or sidecar.read_text(encoding="ascii") != checksum(file):
            raise SystemExit(f"Missing or invalid checksum: {file}")
        packages[file.name] = file
        systems.add(system)
    if not packages or (require_all and systems != set(PRESETS)):
        raise SystemExit(f"Missing packages: {sorted(set(PRESETS) - systems)}")
    destination = output / f"planforge-{VERSION}-portable"
    if destination.exists():
        raise SystemExit(f"Choose a fresh --output directory: {destination} exists")
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        release = Path(tmp) / destination.name
        release.mkdir()
        lines = []
        for name, file in sorted(packages.items()):
            copy = Path(shutil.copyfile(file, release / name))
            line = checksum(copy)
            if line != Path(str(file) + ".sha256").read_text(encoding="ascii"):
                raise SystemExit(f"Copy failed checksum: {name}")
            lines.append(line)
        (release / "SHA256SUMS").write_bytes("".join(lines).encode("ascii"))
        print(release.rename(destination))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--clean", action="store_true",
                      help="empty out/ and rebuild from a fresh CMake cache, keeping vcpkg caches")
    mode.add_argument("--build-dir", type=Path, help="reuse a native Release build without rebuilding")
    mode.add_argument("--collect", type=Path, help="scan unpacked artifact directories recursively")
    parser.add_argument("--require-all", action="store_true", help="require all three platforms")
    ci = os.getenv("GITHUB_ACTIONS") == "true"
    default_output = ROOT / "dist" / "packages" if ci else ROOT / "out"
    parser.add_argument("--output", type=Path, default=default_output)
    args = parser.parse_args()
    output = args.output.resolve()
    if args.clean and output != ROOT / "out":
        parser.error("--clean requires the project out/ directory")
    output.mkdir(parents=True, exist_ok=True)
    if args.collect:
        collect(args.collect, output, args.require_all)
    elif args.require_all:
        parser.error("--require-all needs --collect")
    else:
        package(args.build_dir.resolve() if args.build_dir else None, output, ci=ci, clean=args.clean)
