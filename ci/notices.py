"""Collect upstream license texts for packages that carry their own Qt runtime."""
import argparse
import hashlib
from pathlib import Path, PurePosixPath
import re
import subprocess
import tarfile
from zipfile import ZipFile, ZIP_DEFLATED

# Match the desktop/Android Qt binaries selected in build.yml.
RELEASE = "6.10.3"
MODULES = {
    "qtbase": "383dc907816338f0cba72088a524c07458dfc69ce684ca9132fcc4fe91c24b0b",
    "qtmultimedia": "dd228fe54051e8834ca53e558794742c8814f217849f9dfa8f9a9df80441903a",
    "qtsvg": "b3223fe005f6a4c7f21f34e4ee6ce0094737cff9503ba15bbb171ac18794f76d",
    "qtshadertools": "c75837e2ea493ec0b9747b227c455d4a12cafe90068abf607992da9a403616c6",
}


def notice(path):
    if not path.parts or ".." in path.parts or path.is_absolute() or "\\" in str(path):
        return False
    if path.parts[0] == "LICENSES":
        return path.suffix == ".txt"
    return path.parts[0] == "src" and bool(re.fullmatch(
        r"qt_attribution\.json|(?:licen[cs]e|copying|copyright|notice)(?:[._-].*)?", path.name, re.I))


def from_archive(output, module, cache):
    filename = f"{module}-everywhere-src-{RELEASE}.tar.xz"
    cache.mkdir(parents=True, exist_ok=True)
    archive = cache / filename
    if not archive.is_file():
        url = f"https://download.qt.io/official_releases/qt/6.10/{RELEASE}/submodules/{filename}"
        part = archive.with_suffix(".part")
        subprocess.run(["curl", "--fail", "--location", "--silent", "--show-error", "--retry", "3",
                        "--proto", "=https", url, "-o", str(part)], check=True)
        part.replace(archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != MODULES[module]:
        raise SystemExit(f"Unexpected checksum for {archive}")
    with tarfile.open(archive, "r|xz") as tar:
        for member in tar:
            relative = PurePosixPath(*PurePosixPath(member.name).parts[1:])
            if member.isfile() and notice(relative):
                output.writestr(f"{module}/{relative}", tar.extractfile(member).read())


def collect(options):
    options.destination.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(options.destination, "w", compression=ZIP_DEFLATED) as output:
        for file in ("LICENSE", "THIRD_PARTY.md"):
            output.write(file, "qingyin/" + file)
        for module in MODULES:
            if options.harmony:
                src = options.harmony / module
                for path in src.rglob("*"):
                    relative = path.relative_to(src)
                    if notice(relative) and path.is_file() and not path.is_symlink():
                        output.write(path, f"{module}/{relative.as_posix()}")
            else:
                from_archive(output, module, options.cache)
            for path in (options.qt / "sbom").glob(f"{module}-*.spdx"):
                if not path.name.endswith(".source.spdx"):
                    output.write(path, "sbom/" + path.name)
        if options.harmony:
            for name in ("napi/LICENSE.md", "freetype/LICENSE.TXT", "freetype/docs/FTL.TXT",
                         "expat/COPYING", "fontconfig/COPYING", "openssl/LICENSE.txt"):
                output.write(options.harmony / name, name)
        for license_name in ("GPL-3.0-only", "LGPL-3.0-only"):
            output.getinfo(f"qtbase/LICENSES/{license_name}.txt")
        if not options.harmony:
            output.getinfo("qtmultimedia/src/3rdparty/ffmpeg/LICENSE.LGPL-2.1-or-later.txt")
        print(f"{options.destination.name} contains {len(output.infolist())} notices and manifests")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("qt", type=Path, help="Target Qt prefix")
    parser.add_argument("destination", type=Path)
    parser.add_argument("--cache", type=Path, default=Path("build/qt-notices"))
    parser.add_argument("--harmony", type=Path, help="Use the exact sources built by qt-harmony.sh")
    collect(parser.parse_args())
