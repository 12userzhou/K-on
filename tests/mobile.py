"""Check the actual mobile packages, including merged permissions and libraries."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
from zipfile import ZipFile


# ELF class, e_machine, minimum PT_LOAD alignment.
ABIS = {"arm64-v8a": (2, 183, 16384), "armeabi-v7a": (1, 40, 4096),
        "x86_64": (2, 62, 16384), "x86": (1, 3, 4096)}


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


def check_android_elf(binary, name, min_align):
    # ELF PT_LOAD file and memory offsets must match within a page, even
    # after the Android Gradle plugin has stripped the bundled libraries.
    require(len(binary) >= 64, f"Truncated ELF header in {name}")
    is_64 = binary[4] == 2
    offset = struct.unpack_from("<Q" if is_64 else "<I", binary, 32 if is_64 else 28)[0]
    size, count = struct.unpack_from("<HH", binary, 54 if is_64 else 42)
    layout = struct.Struct("<II6Q" if is_64 else "<8I")
    require(size == layout.size and offset + size * count <= len(binary), f"Invalid program headers in {name}")
    loads = 0
    for index in range(count):
        fields = layout.unpack_from(binary, offset + size * index)
        if fields[0] == 1:
            start, address = fields[2:4] if is_64 else fields[1:3]
            align = fields[-1]
            loads += 1
            require(align >= min_align and align & (align - 1) == 0 and (start - address) % align == 0,
                    f"Invalid {min_align // 1024} KiB PT_LOAD alignment in {name} segment {index}")
    require(loads, f"No loadable segments in {name}")


def check_android_runtime(archive):
    # A valid signature and aligned libraries still allow Qt to fail at dlopen
    # when the APK carries an older NDK runtime than the prebuilt Qt libraries.
    tool = shutil.which("readelf") or shutil.which("llvm-readelf")
    require(tool, "Install readelf or llvm-readelf to check Android runtime symbols")
    exports, imports = set(), set()
    with tempfile.TemporaryDirectory() as directory:
        library = Path(directory) / "library.so"
        for name in archive.namelist():
            if not name.endswith(".so"):
                continue
            library.write_bytes(archive.read(name))
            table = subprocess.check_output([tool, "--dyn-syms", "--wide", library], encoding="utf-8")
            for line in table.splitlines():
                fields = line.split()
                if len(fields) < 8 or fields[4] not in ("GLOBAL", "WEAK"):
                    continue
                symbol = fields[7].split("@")[0]
                if fields[6] != "UND" and fields[5] in ("DEFAULT", "PROTECTED"):
                    exports.add(symbol)
                elif fields[6] == "UND" and fields[4] == "GLOBAL" and "6__ndk1" in symbol:
                    imports.add(symbol)
    require(imports, "Missing Android C++ runtime references")
    missing = sorted(imports - exports)
    require(not missing, f"Unresolved Android C++ symbols, check the Qt/NDK versions: {missing[:5]}")


def check_android(path, signer, abi):
    subprocess.run([android_tool("zipalign"), "-c", "-P", "16", "4", path], check=True)
    if signer is not None:
        require(re.fullmatch(r"[0-9a-fA-F]{64}", signer), "Expected a SHA-256 certificate fingerprint")
        report = subprocess.check_output([android_tool("apksigner"), "verify", "--print-certs", path],
                                         encoding="utf-8")
        digests = re.findall(r"^Signer #\d+ certificate SHA-256 digest: (\w+)$", report, re.M)
        require(digests == [signer.lower()], "Unexpected Android signing certificate")
    result = subprocess.check_output([android_tool("aapt"), "dump", "badging", path], encoding="utf-8")
    require(f"native-code: '{abi}'" in result.splitlines(), f"Expected a single {abi} APK")
    require("package: name='org.qingyin.player'" in result, "Unexpected Android identity")
    require({"application-label:'轻音'", "application-label-en:'K-on'"} <= set(result.splitlines()),
            "Expected 轻音 as the default launcher label and K-on in English")
    require("sdkVersion:'28'" in result and "targetSdkVersion:'36'" in result and
            "launchable-activity: name='org.qtproject.qt.android.bindings.QtActivity'" in result and
            "application-debuggable" not in result, "Expected a launchable Android release for APIs 28 to 36")
    require("leanback-launchable-activity: name='org.qtproject.qt.android.bindings.QtActivity'" in result,
            "Expected Android TV launcher")
    for feature in ("android.hardware.touchscreen", "android.software.leanback"):
        require(f"uses-feature-not-required: name='{feature}'" in result, f"{feature} must be optional")
    banner = re.search(r"^application: .*banner='([^']+)'", result, re.M)
    require(banner, "Missing TV banner")
    with ZipFile(path) as apk:
        png = apk.read(banner.group(1))
        require(png.startswith(b"\x89PNG\r\n\x1a\n") and struct.unpack_from(">II", png, 16) == (320, 180),
                "Expected 320x180 TV banner")
    permissions = set(re.findall(r"^uses-permission[^:]*: name='([^']+)'", result, re.M))
    # AndroidX adds a signature-only receiver permission private to this app.
    expected = {"android.permission.INTERNET", "android.permission.FOREGROUND_SERVICE",
                "android.permission.FOREGROUND_SERVICE_MEDIA_PLAYBACK"}
    require(permissions - {"org.qingyin.player.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION"} == expected,
            f"Unexpected Android permissions: {permissions}")
    manifest = subprocess.check_output([android_tool("aapt"), "dump", "xmltree", path, "AndroidManifest.xml"],
                                       encoding="utf-8")
    components = re.split(r"^\s*E: ", manifest, flags=re.M)
    clients = {re.search(r'android:name\([^)]*\)="([^"]+)"', c)[1]
               for c in components if c.startswith("package ") and "android:name(" in c}
    require({"com.kugou.android.lite", "com.kugou.android", "cn.wenyu.bodian", "com.netease.cloudmusic",
             "com.tencent.qqmusic", "tv.danmaku.bili", "cmccwm.mobilemusic", "cn.kuwo.player"} <= clients,
            "Official music clients must be visible to the launcher")
    require(any(c.startswith("application ") and
                re.search(r"android:allowBackup\([^)]*\)=\(type 0x12\)0x0\b", c) for c in components),
            "Android application data must not be backed up")
    require(any('"android.app.background_running"' in c and
                re.search(r"android:value\([^)]*\)=\(type 0x12\)0xffffffff\b", c) for c in components),
            "Qt must handle media commands in the background")
    require(any(c.startswith("activity ") and '"org.qtproject.qt.android.bindings.QtActivity"' in c
                and re.search(r"android:launchMode\([^)]*\)=\(type 0x1[01]\)0x2\b", c) for c in components),
            "The player must reuse its Android task")
    for name, kind in (("PlaybackService", "service"), ("PlatformLogin", "activity")):
        matches = [c for c in components if c.startswith(kind + " ") and f'"org.qingyin.player.{name}"' in c]
        require(len(matches) == 1 and re.search(r"android:exported\([^)]*\)=\(type 0x12\)0x0\b", matches[0]),
                f"Expected a non-exported Android {name}")
        if name == "PlaybackService":
            require(re.search(r"android:foregroundServiceType\([^)]*\)=\(type 0x1[01]\)0x2\b", matches[0]),
                    "Android playback service must use only the mediaPlayback type")
    require("versionCode='5' versionName='1.2.1'" in result, "Unexpected Android version")
    return {"libc++_shared.so", "libssl_3.so", "libcrypto_3.so"} | {
        f"lib{lib}_{abi}.so" for lib in ("qingyin", "Qt6Widgets", "Qt6Multimedia", "Qt6Network",
                                        "plugins_platforms_qtforandroid", "plugins_multimedia_ffmpegmediaplugin",
                                        "plugins_tls_qopensslbackend", "plugins_imageformats_qjpeg")}


def check_harmony(archive):
    manifest = json.loads(archive.read("module.json"))
    require(manifest["app"]["bundleName"] == "org.qingyin.player", "Unexpected HarmonyOS bundle")
    require(manifest["app"].get("debug") is False, "Expected a HarmonyOS release")
    resources = archive.read("resources.index")
    require("轻音".encode() in resources and b"K-on" in resources,
            "Missing Chinese or English HarmonyOS app name")
    module = manifest["module"]
    require(module.get("requestPermissions") == [{"name": "ohos.permission.INTERNET"}, {"name": "ohos.permission.KEEP_BACKGROUND_RUNNING"}],
            "Unexpected HarmonyOS permissions")
    ability = next(a for a in module["abilities"] if a["name"] == "QAbility")
    require(ability.get("launchType") == "singleton", "Expected one HarmonyOS player ability")
    require(ability.get("backgroundModes") == ["audioPlayback"], "Missing audio background mode")
    require(ability.get("icon") == manifest["app"].get("icon") == "$media:qingyin", "Wrong launcher icon")
    icon = (Path(__file__).resolve().parents[1] / "harmonyos/qingyin.png").read_bytes()
    for name in ("app_icon", "startIcon", "qingyin", "foreground", "background"):
        require(archive.read(f"resources/base/media/{name}.png") == icon, f"Unexpected {name} artwork")
    require(manifest["app"].get("versionCode") == 10201 and manifest["app"].get("versionName") == "1.2.1",
            "Unexpected HarmonyOS version")
    require(module.get("mainElement") == "QAbility" and "ets/modules.abc" in archive.namelist(),
            "Missing HarmonyOS entry point")
    return {"libqingyin.so", "libqohos.so", "libQt6Widgets.so", "libQt6Multimedia.so",
            "libentry.so", "libohosmediaplugin.so", "libqjpeg.so", "libQt6Network.so", "libqopensslbackend.so"}


def check(path, signer=None, abi="arm64-v8a"):
    require(path.suffix in {".apk", ".hap"}, "Pass an APK or HAP")
    require(signer is None or path.suffix == ".apk", "Certificate verification is only supported for APKs")
    require(abi == "arm64-v8a" or path.suffix == ".apk", "Only ARM64 HAPs are supported")
    elf_class, machine, min_align = ABIS[abi]
    with ZipFile(path) as archive:
        require(archive.testzip() is None, "Damaged archive")
        expected = check_android(path, signer, abi) if path.suffix == ".apk" else check_harmony(archive)
        names = archive.namelist()
        require(len(set(names)) == len(names), "Duplicate archive entries")
        if path.suffix == ".apk":
            dex = [archive.read(n) for n in names if re.fullmatch(r"classes\d*\.dex", n)]
            for name in ("PlatformLogin", "PlaybackService", "RemoteEditor", "LoginStorage"):
                descriptor = f"Lorg/qingyin/player/{name};".encode()
                require(any(descriptor in data for data in dex), f"Missing Android {name} implementation")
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
                require(f"/{abi}/" in name and header[:6] == b"\x7fELF" + bytes([elf_class, 1]) and
                        int.from_bytes(header[18:20], "little") == machine, f"Wrong CPU architecture in {name}")
                if "plugins_platforms_qtforandroid" in name:
                    require(b"Failed to acquire deadlock protector for QAndroidPlatformOpenGLWindow::eglSurface" not in binary,
                            "Qt Android window backend still has the fatal EGL lock path")
                if path.suffix == ".apk":
                    check_android_elf(binary, name, min_align)
        if path.suffix == ".apk":
            check_android_runtime(archive)
    status = "verified signed" if signer is not None else "unsigned"
    print(f"{path.name}: {status} release, {abi} player, Qt multimedia, host paths and permissions passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--abi", choices=ABIS, default="arm64-v8a", help="expected Android CPU architecture")
    parser.add_argument("--signer-sha256", help="require a signed APK with this certificate digest (hex)")
    args = parser.parse_args()
    check(args.package, args.signer_sha256, args.abi)
