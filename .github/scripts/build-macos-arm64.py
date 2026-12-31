#!/usr/bin/env python3
"""Build the macOS files of a release: arm64 programs that run without Homebrew.

Works on an Intel Mac too. The libraries are Homebrew's builds for arm64 and macOS 15,
whatever machine this runs on, so they are unpacked into the build folder and not
installed.

Usage: build-macos-arm64.py [output-folder] [oldest-macos]
  e.g. build-macos-arm64.py dist/bin 15.0
"""
import hashlib, json, shutil, subprocess, sys, tarfile
from pathlib import Path

BOTTLES = "arm64_sequoia"  # Homebrew's name for arm64 and macOS 15
out = Path(sys.argv[1])
oldest = sys.argv[2]
repo = Path(__file__).resolve().parents[2]
build = repo / "build" / "macos-arm64"
kegs = build / "libraries"


def run(*args):
    done = subprocess.run([str(a) for a in args], capture_output=True, text=True)
    if done.returncode:
        sys.exit(f"{done.stdout}{done.stderr}\nERROR: {' '.join(done.args)} failed")
    return done.stdout


def links(file):
    """The libraries a file loads. A library's own name comes first, so leave it out."""
    own = run("otool", "-D", file).splitlines()[1:]
    return [line.split()[0] for line in run("otool", "-L", file).splitlines()[1:] if line.split()[0] not in own]


def is_system(name):
    return name.startswith(("/usr/lib/", "/System/"))


def fetch_libraries():
    """Unpack DevIL and all that it needs.

    brew itself only knows the bottles for the machine it runs on, but Homebrew's
    package list has them all.
    """
    kegs.mkdir(parents=True)
    todo = ["devil"]
    done = set()
    while todo:
        name = todo.pop()
        if name in done:
            continue
        done.add(name)
        formula = json.loads(run("curl", "-fsSL", "--retry", 3, f"https://formulae.brew.sh/api/formula/{name}.json"))
        todo += formula["dependencies"]
        files = formula["bottle"]["stable"]["files"]
        bottle = files.get(BOTTLES) or files.get("all")
        if not bottle:
            sys.exit(f"ERROR: Homebrew has no {BOTTLES} build of {name}")
        archive = build / f"{name}.tar.gz"
        # Anyone may read the packages, but the server wants a token. This is Homebrew's.
        run("curl", "-fsSL", "--retry", 3, "-H", "Authorization: Bearer QQ==", "-o", archive, bottle["url"])
        if hashlib.sha256(archive.read_bytes()).hexdigest() != bottle["sha256"]:
            sys.exit(f"ERROR: the download of {name} is damaged")
        with tarfile.open(archive) as tar:
            tar.extractall(kegs, filter="tar")
        print(f"{name} {formula['versions']['stable']}")


def compile_programs():
    devil = next((kegs / "devil").iterdir())
    run("cmake", "-S", repo, "-B", build, "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_OSX_ARCHITECTURES=arm64",
        f"-DCMAKE_OSX_DEPLOYMENT_TARGET={oldest}", f"-DCMAKE_PREFIX_PATH={devil}")
    run("cmake", "--build", build)


def bundle():
    """Copy the programs and every library they load, and make them find each other.

    The names in a bottle start with a placeholder for Homebrew's folder, so libraries
    are looked up by their file name.
    """
    libraries = {p.name: p.resolve() for p in kegs.rglob("*.dylib")}
    if out.exists():
        shutil.rmtree(out)
    (out / "libs").mkdir(parents=True)
    todo = []
    for program in ("mapcompile", "mapdecompile"):
        todo.append(Path(shutil.copy(build / program, out)))
    done = []
    while todo:
        file = todo.pop()
        done.append(file)
        for name in links(file):
            if is_system(name):
                continue
            source = libraries.get(Path(name).name)
            if not source:
                sys.exit(f"ERROR: {file.name} loads {name}, which is not among the libraries")
            copy = out / "libs" / source.name
            if not copy.exists():
                shutil.copy(source, copy)
                copy.chmod(0o755)
                run("install_name_tool", "-id", f"@executable_path/libs/{copy.name}", copy)
                todo.append(copy)
            run("install_name_tool", "-change", name, f"@executable_path/libs/{copy.name}", file)
    # The changes above broke the signatures, and Apple silicon starts nothing unsigned
    for file in done:
        run("codesign", "--force", "--sign", "-", file)


def oldest_macos(file):
    """What the file says it needs. Those for old systems say "version", not "minos"."""
    found = False
    for line in run("otool", "-l", file).splitlines():
        words = line.split()
        found = found or words[-1:] in (["LC_BUILD_VERSION"], ["LC_VERSION_MIN_MACOSX"])
        if found and words[0] in ("minos", "version"):
            return words[1]
    return "unknown"


def number(version):
    parts = [int(p) for p in version.split(".")] if version != "unknown" else [999]
    return parts + [0] * (3 - len(parts))


def problems(file):
    arch = run("lipo", "-archs", file).strip()
    if arch != "arm64":
        yield f"is for {arch}"
    if number(oldest_macos(file)) > number(oldest):
        yield f"needs macOS {oldest_macos(file)}"
    for name in links(file):
        if not is_system(name) and not (name.startswith("@executable_path/libs/") and (out / "libs" / Path(name).name).exists()):
            yield f"links {name}"
    if subprocess.run(["codesign", "--verify", "--strict", str(file)]).returncode:
        yield "has no valid signature"


def check():
    bad = 0
    for file in [out / "mapcompile", out / "mapdecompile", *sorted((out / "libs").iterdir())]:
        print(f"{file.name}: macOS {oldest_macos(file)}")
        for problem in problems(file):
            print(f"ERROR: {file.name} {problem}")
            bad += 1
    return bad


if build.exists():
    shutil.rmtree(build)
fetch_libraries()
compile_programs()
bundle()
sys.exit(1 if check() else 0)
