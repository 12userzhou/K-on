"""Check the actual mobile packages, including merged permissions and libraries."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
from zipfile import ZipFile


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def android_tool(name):
    sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME")
    if sdk:
        candidates = sorted((Path(sdk) / "build-tools").glob(f"*/{name}"))
        if candidates:
            return str(candidates[-1])
    tool = shutil.which(name)
    require(tool, f"Install Android build-tools with {name} and set ANDROID_SDK_ROOT")
    return tool


def check_android_elf(binary, name):
    # ELF64 PT_LOAD file and memory offsets must match within a page, even
    # after the Android Gradle plugin has stripped the bundled libraries.
    require(len(binary) >= 64, f"Truncated ELF header in {name}")
    offset = struct.unpack_from("<Q", binary, 32)[0]
    size, count = struct.unpack_from("<HH", binary, 54)
    require(size == 56 and offset + size * count <= len(binary), f"Invalid program headers in {name}")
    loads = 0
    for index in range(count):
        kind, _, start, address, _, _, _, align = struct.unpack_from("<II6Q", binary, offset + size * index)
        if kind == 1:
            loads += 1
            require(align >= 16384 and align & (align - 1) == 0 and (start - address) % align == 0,
                    f"Invalid 16 KiB PT_LOAD alignment in {name} segment {index}")
    require(loads, f"No loadable segments in {name}")


def check_android(path, signer):
    subprocess.run([android_tool("zipalign"), "-c", "-P", "16", "4", path], check=True)
    if signer is not None:
        require(re.fullmatch(r"[0-9a-fA-F]{64}", signer), "Expected a SHA-256 certificate fingerprint")
        report = subprocess.check_output([android_tool("apksigner"), "verify", "--print-certs", path],
                                         encoding="utf-8")
        digests = re.findall(r"^Signer #\d+ certificate SHA-256 digest: (\w+)$", report, re.M)
        require(digests == [signer.lower()], "Unexpected Android signing certificate")
    result = subprocess.check_output([android_tool("aapt"), "dump", "badging", path], encoding="utf-8")
    require("package: name='org.qingyin.player'" in result and "application-label:'轻音'" in result,
            "Unexpected Android identity")
    require("sdkVersion:'28'" in result and "targetSdkVersion:'36'" in result and
            "launchable-activity: name='org.qtproject.qt.android.bindings.QtActivity'" in result and
            "application-debuggable" not in result, "Expected a launchable Android release for APIs 28 to 36")
    permissions = set(re.findall(r"^uses-permission[^:]*: name='([^']+)'", result, re.M))
    # AndroidX adds a signature-only receiver permission private to this app.
    require(permissions <= {"org.qingyin.player.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION"},
            f"Unexpected Android permissions: {permissions}")
    return {"libqingyin_arm64-v8a.so", "libQt6Widgets_arm64-v8a.so", "libQt6Multimedia_arm64-v8a.so",
            "libplugins_platforms_qtforandroid_arm64-v8a.so", "libplugins_multimedia_ffmpegmediaplugin_arm64-v8a.so"}


def check_harmony(archive):
    manifest = json.loads(archive.read("module.json"))
    require(manifest["app"]["bundleName"] == "org.qingyin.player", "Unexpected HarmonyOS bundle")
    require(manifest["app"].get("debug") is False, "Expected a HarmonyOS release")
    module = manifest["module"]
    require(not module.get("requestPermissions"), "Local player requested HarmonyOS permissions")
    require(module.get("mainElement") == "QAbility" and "ets/modules.abc" in archive.namelist(),
            "Missing HarmonyOS entry point")
    return {"libqingyin.so", "libqohos.so", "libQt6Widgets.so", "libQt6Multimedia.so",
            "libentry.so", "libohosmediaplugin.so"}


def check(path, signer=None):
    require(path.suffix in {".apk", ".hap"}, "Pass an APK or HAP")
    require(signer is None or path.suffix == ".apk", "Certificate verification is only supported for APKs")
    with ZipFile(path) as archive:
        require(archive.testzip() is None, "Damaged archive")
        expected = check_android(path, signer) if path.suffix == ".apk" else check_harmony(archive)
        names = archive.namelist()
        require(len(set(names)) == len(names), "Duplicate archive entries")
        # An APK v2+ or a signed HAP has an extra signing block before the ZIP directory.
        last = max(archive.infolist(), key=lambda entry: entry.header_offset)
        with path.open("rb") as raw:
            raw.seek(last.header_offset + 26)
            header_length = 30 + int.from_bytes(raw.read(2), "little") + int.from_bytes(raw.read(2), "little")
        end = last.header_offset + header_length + last.compress_size
        if signer is None:
            require(archive.start_dir - end in ({12, 16, 20, 24} if last.flag_bits & 8 else {0}),
                    "Unexpected signature or data before the ZIP directory")
        roots = {os.fsencode(str(directory) + "/") for directory in (Path.home(), Path.cwd())
                 if directory != directory.parent}
        libraries = {Path(n).name for n in names if n.endswith(".so")}
        require(expected <= libraries, f"Missing libraries: {expected - libraries}")
        for name in names:
            require(not name.lower().endswith((".p12", ".jks", ".pem", ".keystore", ".cjs", ".p7b", ".key",
                                               ".pfx", ".rsa", ".dsa", ".ec", ".sf")) and
                    "node_modules/" not in name and "WebEngine" not in name, "Unexpected desktop or private file")
            if name.endswith(".so"):
                binary = archive.read(name)
                require(all(root not in binary for root in roots), f"Host path in {name}")
                header = binary[:20]
                require("/arm64-v8a/" in name and header[:6] == b"\x7fELF\x02\x01" and
                        int.from_bytes(header[18:20], "little") == 183, f"Wrong CPU architecture in {name}")
                if path.suffix == ".apk":
                    check_android_elf(binary, name)
    status = "verified signed" if signer is not None else "unsigned"
    print(f"{path.name}: {status} release, ARM64 player, Qt multimedia, host paths and permissions passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--signer-sha256", help="require a signed APK with this certificate digest (hex)")
    args = parser.parse_args()
    check(args.package, args.signer_sha256)
