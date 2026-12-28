"""Test LoginStorage across processes in an isolated, disposable Android emulator package."""
import argparse
import os
from pathlib import Path
import re
import secrets
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZIP_STORED


def run(*cmd, quiet=False):
    return subprocess.check_output(cmd, encoding="utf-8", timeout=150,
                                   stderr=subprocess.DEVNULL if quiet else None).strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", help="disposable emulator serial, e.g. emulator-5554")
    serial = parser.parse_args().serial
    adb = ["adb", "-s", serial]
    if not re.fullmatch(r"emulator-\d+", serial) or run(*adb, "shell", "getprop", "ro.kernel.qemu") != "1":
        raise SystemExit("Select a disposable Android emulator")
    source = Path(__file__).resolve().parents[1]
    jar = Path(os.environ["ANDROID_HOME"]) / "platforms/android-36/android.jar"
    package = "org.qingyin.checks.case" + secrets.token_hex(8)
    test = "org.qingyin.checks.LoginStorageTest"
    with TemporaryDirectory() as name:
        tmp = Path(name)
        classes = tmp / "classes"
        classes.mkdir()
        manifest = tmp / "AndroidManifest.xml"
        manifest.write_text(f"""<manifest xmlns:android="http://schemas.android.com/apk/res/android"
                    package="{package}">
              <uses-sdk android:minSdkVersion="28" android:targetSdkVersion="36"/>
              <application android:allowBackup="false" android:testOnly="true"/>
              <instrumentation android:name="{test}" android:targetPackage="{package}"/>
            </manifest>""", encoding="utf-8")
        run("javac", "--release", "11", "-encoding", "UTF-8", "-classpath", jar, "-d", classes,
            source / "android/LoginStorage.java", source / "tests/android/LoginStorageTest.java")
        run("d8", "--min-api", "28", "--lib", jar, "--output", tmp, *classes.rglob("*.class"))
        raw = tmp / "raw.apk"
        run("aapt", "package", "-M", manifest, "-I", jar, "-F", raw)
        with ZipFile(raw, "a", ZIP_STORED) as z:
            z.write(tmp / "classes.dex", "classes.dex")
        aligned = tmp / "aligned.apk"
        run("zipalign", "4", raw, aligned)
        # This test never opens the player's signing key or package.
        key, password, apk = tmp / "test.p12", tmp / "password", tmp / "test.apk"
        password.write_text(secrets.token_hex(24) + "\n", encoding="ascii")
        run("keytool", "-genkeypair", "-alias", "test", "-keystore", key, "-storepass:file", password,
            "-keyalg", "RSA", "-keysize", "2048", "-dname", "CN=Temporary Android Test", "-validity", "1",
            quiet=True)
        run("apksigner", "sign", "--ks", key, "--ks-pass", "file:" + str(password), "--out", apk, aligned)
        run(*adb, "install", "-t", apk)
        try:
            for phase in ("write", "restore", "cleared"):
                run(*adb, "shell", "am", "force-stop", package)
                result = run(*adb, "shell", "am", "instrument", "-w", "-e", "phase", phase, package + "/" + test)
                if "check=passed-" + phase not in result or "INSTRUMENTATION_CODE: -1" not in result:
                    reason = re.search(r"check=(failed-[A-Za-z0-9-]+)", result)
                    raise SystemExit(reason[1] if reason else "Instrumentation failed at " + phase)
                print("Android Keystore", phase, "passed")
        finally:
            run(*adb, "uninstall", package)


if __name__ == "__main__":
    main()
