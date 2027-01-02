"""jetio-dev: thin wrapper around CMake presets, clang-format and the benchmarks."""

from __future__ import annotations

import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
SOURCE_DIRS = ("include", "src", "tests", "tools")
CPP_SUFFIXES = {".hpp", ".ipp", ".cpp", ".h", ".cc", ".ixx", ".cppm"}

# The Docker build environment: the image is made from these files and named after their content.
IMAGE_FILES = ("tools/docker/Dockerfile", "tools/setup/linux-apt.sh")
# Build trees of the container go to build/docker/<preset>, those of the host to build/<preset>
# (the binaryDir of the presets reads this variable).
DOCKER_BUILD_ENV = "docker/"
# The default seccomp profile of Docker, plus the personality call that TSan needs (see README.md).
SECCOMP_PROFILE = ROOT / "tools" / "docker" / "seccomp.json"

# The Python modules of the tools. Installed at run time, so they are not part of the image.
REQUIREMENTS = ROOT / "tools" / "py" / "requirements.txt"

# The name of the image without the tag. A name with a registry in it (CI uses ghcr.io/...) is pulled
# before it is built.
IMAGE_REPO = os.environ.get("JETIO_IMAGE_REPO", "jetio-dev")
# The environment of the *-wine presets: MSVC under Wine. Its name never has a registry, as the
# image must not be distributed.
WINE_IMAGE_FILES = ("tools/docker/msvc-wine.Dockerfile", "tools/docker/msvc-wine-entry.sh",
                    "tools/docker/msvc-wine-run.sh")
WINE_IMAGE_REPO = "jetio-msvc-wine"
# The compiler cache of the container lives in the checkout, which the container sees anyway.
CCACHE_MAXSIZE = "500M"

use_docker = False
use_wine = False


def default_preset() -> str:
    system = platform.system().lower()
    if system == "linux":
        return "linux-x64-gcc-debug"
    raise SystemExit(f"no default preset for {system!r}; pass --preset")


def image_name() -> str:
    digest = hashlib.sha256()
    for name in WINE_IMAGE_FILES if use_wine else IMAGE_FILES:
        digest.update((ROOT / name).read_bytes())
    return f"{WINE_IMAGE_REPO if use_wine else IMAGE_REPO}:{digest.hexdigest()[:12]}"


def ensure_image() -> str:
    """The image of the build environment, made if it does not exist yet."""
    image = image_name()
    exists = subprocess.run(
        ("docker", "image", "inspect", image), capture_output=True, check=False
    ).returncode == 0
    if not exists and "/" in image:
        pull = ("docker", "pull", "--quiet", image)
        print("+", " ".join(pull), flush=True)
        exists = subprocess.run(pull, capture_output=True, check=False).returncode == 0
    if not exists:
        dockerfile, *options = ("tools/docker/Dockerfile",)
        if use_wine:
            if os.environ.get("JETIO_MSVC_ACCEPT_LICENSE") != "yes":
                raise SystemExit(
                    "making the MSVC image downloads MSVC and the Windows SDK; read the license "
                    "(https://go.microsoft.com/fwlink/?LinkId=2086102) and set "
                    "JETIO_MSVC_ACCEPT_LICENSE=yes to accept it"
                )
            dockerfile = WINE_IMAGE_FILES[0]
            options = ["--build-arg", "MSVC_ACCEPT_LICENSE=yes"]
        build = ("docker", "build", "-t", image, *options, "-f", dockerfile, "tools")
        print("+", " ".join(build), flush=True)
        if subprocess.run(build, cwd=ROOT, check=False).returncode:
            raise SystemExit("building the Docker image failed")
    return image


def in_docker(cmd: tuple[str | Path, ...], cwd: Path = ROOT) -> tuple[str | Path, ...]:
    """The command run in the container: the same user and the same path to the checkout."""
    if shutil.which("docker") is None:
        raise SystemExit("docker not found; install it, or build without it (--no-docker)")
    tty = ("-t",) if sys.stdin.isatty() and sys.stdout.isatty() else ()
    # ccache is not set up for cl under Wine
    ccache = () if use_wine else (
        "-e", "CMAKE_CXX_COMPILER_LAUNCHER=ccache",
        "-e", f"CCACHE_DIR={ROOT / 'build' / 'ccache'}",
        "-e", f"CCACHE_BASEDIR={ROOT}",
        "-e", f"CCACHE_MAXSIZE={CCACHE_MAXSIZE}",
    )
    return (
        "docker", "run", "--rm", "-i", *tty,
        "--user", f"{os.getuid()}:{os.getgid()}",
        "--security-opt", f"seccomp={SECCOMP_PROFILE}",
        "-e", "HOME=/tmp",
        "-e", f"JETIO_BUILD_ENV={DOCKER_BUILD_ENV}",
        *ccache,
        "-v", f"{ROOT}:{ROOT}",
        "-w", str(cwd),
        ensure_image(),
        *cmd,
    )


def build_dir(preset: str) -> Path:
    return ROOT / "build" / (DOCKER_BUILD_ENV if use_docker else "") / preset


def run(*cmd: str | Path, cwd: Path = ROOT) -> int:
    if use_docker:
        cmd = in_docker(cmd, cwd)
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, cwd=cwd, check=False).returncode


def venv_python() -> Path:
    """The Python of the virtual environment with the modules of requirements.txt, which is made
    again when the file or the Python that it is made from changes."""
    venv = ROOT / "build" / (DOCKER_BUILD_ENV if use_docker else "") / "venv"
    python = venv / "bin" / "python"
    stamp = venv / "jetio-requirements"
    base = image_name() if use_docker else f"{sys.executable} {sys.version}"
    wanted = f"{base}\n{REQUIREMENTS.read_text()}"
    if stamp.exists() and stamp.read_text() == wanted:
        return python
    for step in (
        ("python3" if use_docker else sys.executable, "-m", "venv", "--clear", venv),
        (python, "-m", "pip", "install", "--quiet", "-r", REQUIREMENTS),
    ):
        if run(*step):
            raise SystemExit(f"installing {REQUIREMENTS} failed")
    stamp.write_text(wanted)
    return python


def cmd_list(_: argparse.Namespace) -> int:
    return run("cmake", "--list-presets")


def cmd_configure(args: argparse.Namespace) -> int:
    return run("cmake", "--preset", args.preset, *args.extra)


def cmd_build(args: argparse.Namespace) -> int:
    target = ["--target", args.target] if getattr(args, "target", None) else []
    return run("cmake", "--build", "--preset", args.preset, *target, *args.extra)


def cmd_test(args: argparse.Namespace) -> int:
    return run("ctest", "--preset", args.preset, *args.extra)


def cmd_check(args: argparse.Namespace) -> int:
    """Configure, build and test one preset; the unit tests must meet the time limit."""
    for step in (cmd_configure, cmd_build):
        status = step(args)
        if status:
            return status
    return run("cmake", "--build", "--preset", args.preset, "--target", "jetio_check")


def cmd_bench(args: argparse.Namespace) -> int:
    """Measure: each case runs for 100 ms. The extra arguments, after `--`, go to the
    executable and come later, so a --benchmark_min_time of them wins. (The ctest preset
    <preset>-bench is the short smoke run, see `test`.)"""
    return run(bench_exe(args.preset), "--benchmark_min_time=0.1s", *args.extra)


def bench_exe(preset: str) -> Path:
    exe = build_dir(preset) / "tests" / "bench" / "jetio_benchmarks"
    if not exe.exists():
        raise SystemExit(f"{exe} does not exist: build a release preset first (build -p {preset})")
    return exe


# The checkout of the revision that the benchmarks are compared with, in the build directory.
BENCH_BASE = ROOT / "build" / "bench-base"


def cmd_bench_compare(args: argparse.Namespace) -> int:
    """Compare the benchmarks of the working tree (built before, as for `bench`) with those of a
    revision, which is built in its own checkout under build/bench-base. Each runs 10 times, so
    that compare.py of Google Benchmark can give the medians, the differences and the p-value of
    the Mann-Whitney U test per benchmark. The extra arguments, after `--`, go to the benchmarks:
    `-- --benchmark_filter=path_`."""
    current = bench_exe(args.preset)
    compare = build_dir(args.preset) / "_deps" / "benchmark-src" / "tools" / "compare.py"
    if not BENCH_BASE.exists():
        steps = [("git", "worktree", "add", "--detach", BENCH_BASE, args.ref)]
    else:
        steps = [("git", "-C", BENCH_BASE, "checkout", "--detach", args.ref)]
    steps += [
        ("cmake", "--preset", args.preset),
        ("cmake", "--build", "--preset", args.preset, "--target", "jetio_benchmarks"),
    ]
    for step in steps:
        status = run(*step, cwd=ROOT if step[0] == "git" else BENCH_BASE)
        if status:
            return status
    base = BENCH_BASE / "build" / (DOCKER_BUILD_ENV if use_docker else "") / args.preset
    base_exe = base / "tests" / "bench" / "jetio_benchmarks"
    return run(
        venv_python(), compare, "benchmarks", base_exe, current,
        "--benchmark_repetitions=10", "--benchmark_min_time=0.1s", *args.extra,
    )


def cmd_format(args: argparse.Namespace) -> int:
    clang_format = "clang-format" if use_docker else shutil.which("clang-format")
    if clang_format is None:
        print("clang-format not found", file=sys.stderr)
        return 1
    files = sorted(
        p for d in SOURCE_DIRS for p in (ROOT / d).rglob("*") if p.suffix in CPP_SUFFIXES
    )
    mode = ["--dry-run", "--Werror"] if args.check else ["-i"]
    return run(clang_format, *mode, *files) if files else 0


def cmd_image(args: argparse.Namespace) -> int:
    print(image_name() if args.name else ensure_image())
    return 0


def cmd_ccache(_: argparse.Namespace) -> int:
    return run("ccache", "--show-stats")


def cmd_clean(args: argparse.Namespace) -> int:
    path = build_dir(args.preset)
    if path.exists():
        shutil.rmtree(path)
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="jetio-dev", description=__doc__)
    parser.add_argument(
        "--no-docker",
        action="store_true",
        help="use the tools of this machine (see tools/setup) instead of the Docker image; "
        "also JETIO_DOCKER=0",
    )
    sub = parser.add_subparsers(dest="command", required=True)

    def add(name: str, func, help_: str, preset: bool = True) -> argparse.ArgumentParser:
        p = sub.add_parser(name, help=help_)
        p.set_defaults(func=func)
        if preset:
            p.add_argument("-p", "--preset", default=None, help="CMake preset (default: host)")
            p.add_argument("extra", nargs="*", help="extra arguments passed to the tool")
        return p

    add("list", cmd_list, "list CMake presets", preset=False)
    add("configure", cmd_configure, "cmake --preset")
    build = add("build", cmd_build, "cmake --build --preset")
    build.add_argument("-t", "--target", help="build only this target")
    add("test", cmd_test, "ctest --preset")
    add("check", cmd_check, "configure + build + unit tests with the time limit")
    add("bench", cmd_bench, "measure with the micro-benchmarks, 100 ms each (release presets)")
    compare = add(
        "bench-compare", cmd_bench_compare,
        "compare the benchmarks of the working tree with those of a revision, with p-values",
    )
    compare.add_argument("-r", "--ref", default="HEAD", help="the revision (default: HEAD)")
    add("clean", cmd_clean, "remove the build directory of a preset")
    image = add("image", cmd_image, "make the Docker image if needed and print its name", preset=False)
    image.add_argument("--name", action="store_true", help="only print the name")
    add("ccache", cmd_ccache, "statistics of the compiler cache", preset=False)
    fmt = add("format", cmd_format, "run clang-format", preset=False)
    fmt.add_argument("--check", action="store_true", help="only report differences")
    return parser


def main(argv: list[str] | None = None) -> int:
    global use_docker, use_wine
    args = build_parser().parse_args(argv)
    use_docker = (
        platform.system().lower() == "linux"
        and not args.no_docker
        and os.environ.get("JETIO_DOCKER") != "0"
    )
    if hasattr(args, "preset") and args.preset is None:
        args.preset = default_preset()
    use_wine = getattr(args, "preset", "") is not None and getattr(args, "preset", "").endswith("-wine")
    if use_wine and not use_docker:
        raise SystemExit("the -wine presets need the Docker image")
    return args.func(args)
