# LOCAL ONLY · NOT A CI GATE
"""Local ThreadSanitizer build-and-run helper (developer workstation tool only)."""

import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

PRESETS = {
    "switch": "MusicPlayList Pending Switch,MusicPlayer Pending Switch",
    "teardown": "MusicPlayer Teardown Serial",
}


def repo_root() -> Path:
    return Path(__file__).resolve().parent.parent


def probe_tsan_cxx(cxx: str) -> None:
    with tempfile.TemporaryDirectory(prefix="tsan_probe_") as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        cmd = [cxx, "-fsanitize=thread", "-g", "-O1", str(src), "-o", str(exe)]
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0:
            sys.stderr.write(r.stdout)
            raise SystemExit(
                "ERROR: compiler '%s' cannot compile and link with -fsanitize=thread; aborting." % cxx
            )


def verify_compile_commands(build_dir: Path) -> int:
    cc_path = build_dir / "compile_commands.json"
    if not cc_path.is_file():
        raise SystemExit("ERROR: compile_commands.json not found at %s" % cc_path)
    data = json.loads(cc_path.read_text(encoding="utf-8"))
    checked = 0
    for entry in data:
        blob = " ".join(str(entry.get(k, "")) for k in ("output", "file", "command"))
        if "CMakeFiles/UnitTests.dir" not in blob:
            continue
        cmd = entry.get("command")
        tokens = shlex.split(cmd) if cmd else list(entry.get("arguments", []))
        o_flags = [t for t in tokens if t.startswith("-O")]
        last_o = o_flags[-1] if o_flags else "(none)"
        if last_o != "-O1" or "-fsanitize=thread" not in tokens:
            raise SystemExit(
                "ERROR: UnitTests compile entry %s has last -O flag %r (expected -O1) or lacks "
                "-fsanitize=thread; refusing to run non-O1 TSan build." % (entry.get("file"), last_o)
            )
        checked += 1
    if checked == 0:
        raise SystemExit("ERROR: no UnitTests entries found in compile_commands.json")
    return checked


def find_unit_tests_binary(build_dir: Path) -> Path:
    direct = build_dir / "sdk" / "test" / "UnitTests"
    if direct.is_file() and os.access(str(direct), os.X_OK):
        return direct
    matches = [
        p for p in build_dir.rglob("UnitTests")
        if p.is_file() and os.access(str(p), os.X_OK) and "CMakeFiles" not in str(p)
    ]
    if len(matches) == 1:
        return matches[0]
    raise SystemExit("ERROR: built UnitTests executable not found under %s" % build_dir)


def run_once(cmd, cwd: Path, env, label: str):
    print("[%s] running: %s (cwd=%s)" % (label, " ".join(cmd), cwd), flush=True)
    proc = subprocess.Popen(
        cmd, cwd=str(cwd), env=env,
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
    )
    tsan_warn_lines = 0
    assert proc.stdout is not None
    for line in proc.stdout:
        sys.stdout.write(line)
        if "WARNING: ThreadSanitizer" in line:
            tsan_warn_lines += 1
    sys.stdout.flush()
    rc = proc.wait()
    print("[%s] finished: rc=%d, tsan_warning_headers=%d" % (label, rc, tsan_warn_lines), flush=True)
    return rc, tsan_warn_lines


def main() -> int:
    parser = argparse.ArgumentParser(
        description="LOCAL ONLY · NOT A CI GATE - local ThreadSanitizer build and targeted run helper.",
        epilog=(
            "Filter rules: --preset and --ts are mutually exclusive (passing both is an error); "
            "--tse may be combined with either --preset or --ts and is forwarded as -tse=... . "
            "Examples: --preset switch --repeat 5 ; --preset teardown ; --ts 'Some Suite' --tse 'Slow Case'."
        ),
    )
    parser.add_argument("--build-dir", default=None,
                        help="TSan build directory (default: <repo>/build-tsan; must not be build/).")
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 2,
                        help="parallel compile jobs (default: CPU count).")
    parser.add_argument("--preset", choices=sorted(PRESETS.keys()), default=None,
                        help="preset filter: switch -> MusicPlayList/MusicPlayer Pending Switch; "
                             "teardown -> MusicPlayer Teardown Serial.")
    parser.add_argument("--ts", default=None, help="custom -ts= test suite filter (mutually exclusive with --preset).")
    parser.add_argument("--tse", default=None, help="custom -tse= test suite exclusion filter (combinable).")
    parser.add_argument("--repeat", type=int, default=1, help="run UnitTests N times (default: 1).")

    # When --help is requested argparse prints description (first line contains LOCAL ONLY marker).
    args = parser.parse_args()

    if args.preset and args.ts:
        parser.error("--preset and --ts are mutually exclusive; pass only one")
    if args.repeat < 1:
        parser.error("--repeat must be a positive integer >= 1")
    if args.jobs < 1:
        parser.error("--jobs must be a positive integer >= 1")
    if not args.preset and not args.ts:
        parser.error("specify --preset switch|teardown or a custom --ts filter")

    root = repo_root()
    default_build = root / "build-tsan"
    build_dir = Path(args.build_dir).resolve() if args.build_dir else default_build.resolve()
    if build_dir == (root / "build").resolve():
        raise SystemExit("ERROR: --build-dir must not point to the regular build/ directory")

    cxx = os.environ.get("CXX") or shutil.which("c++") or shutil.which("g++")
    if not cxx:
        raise SystemExit("ERROR: no C++ compiler found (set CXX or install c++/g++)")
    if not shutil.which("cmake"):
        raise SystemExit("ERROR: cmake not found in PATH")

    print("LOCAL ONLY · NOT A CI GATE: probing compiler -fsanitize=thread with %s" % cxx, flush=True)
    probe_tsan_cxx(cxx)

    cfg_cmd = [
        "cmake", "-S", str(root), "-B", str(build_dir),
        "-DCMAKE_BUILD_TYPE=Debug",
        "-DCMAKE_CXX_FLAGS=-fsanitize=thread",
        "-DCMAKE_CXX_FLAGS_DEBUG=-g -O1",
        "-DCMAKE_C_FLAGS=-fsanitize=thread",
        "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread",
        "-DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=thread",
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
    ]
    print("Configuring TSan build:", " ".join(cfg_cmd), flush=True)
    r = subprocess.run(cfg_cmd, cwd=str(root))
    if r.returncode != 0:
        return r.returncode

    n_checked = verify_compile_commands(build_dir)
    print("Verified %d UnitTests compile_commands entries: last -O is -O1 and -fsanitize=thread present." % n_checked, flush=True)

    build_cmd = ["cmake", "--build", str(build_dir), "--target", "UnitTests", "--", "-j%d" % args.jobs]
    print("Building target UnitTests only:", " ".join(build_cmd), flush=True)
    rb = subprocess.run(build_cmd, cwd=str(root))
    if rb.returncode != 0:
        return rb.returncode

    binary = find_unit_tests_binary(build_dir)
    env = dict(os.environ)
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    env.setdefault("SB_MEDIA_DIR", str(root / "music"))
    env.setdefault("TSAN_OPTIONS", "halt_on_error=1")

    suite_args = []
    if args.preset:
        suite_args.append("-ts=" + PRESETS[args.preset])
    elif args.ts:
        suite_args.append("-ts=" + args.ts)
    if args.tse:
        suite_args.append("-tse=" + args.tse)

    work_cwd = root / "sdk" / "test"
    bad_runs = 0
    total_warn = 0
    first_nonzero_rc = 0
    for i in range(1, args.repeat + 1):
        label = "repeat %d/%d" % (i, args.repeat)
        rc, n_warn = run_once([str(binary)] + suite_args, work_cwd, env, label)
        total_warn += n_warn
        if rc != 0 or n_warn > 0:
            bad_runs += 1
            if first_nonzero_rc == 0:
                first_nonzero_rc = rc if rc != 0 else 1

    print("SUMMARY: repeat=%d failed_runs=%d total_tsan_warnings=%d" % (args.repeat, bad_runs, total_warn), flush=True)
    return first_nonzero_rc


if __name__ == "__main__":
    sys.exit(main())
