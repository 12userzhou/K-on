"""Optional transport smoke test for a disposable Android emulator with no accounts."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
import time
import wave

PACKAGE = "org.qingyin.player"
SAMPLE = "K-on-test"
DEST = f"/sdcard/Download/{SAMPLE}.wav"


def require(value, message):
    if not value:
        raise SystemExit(message)


def adb(*args):
    return subprocess.check_output(["adb", "-s", serial, *args], timeout=45, encoding="utf-8").strip()


def prepare(tv):
    folder = f"/sdcard/Android/data/{PACKAGE}/files/Music"
    if tv:
        require("android.software.leanback" in adb("shell", "pm list features"), "Use an Android TV emulator")
        require(adb("shell", "pm path", PACKAGE).startswith("package:"), "Install the signed player first")
        adb("shell", "mkdir", "-p", folder)
    destination = f"{folder}/{SAMPLE}.wav" if tv else DEST
    extra = [f"{folder}/{SAMPLE}.lrc", f"{folder}/{SAMPLE}-2.wav"] if tv else []
    for name in [destination, *extra]:
        require(adb("shell", f"if [ -e {name} ]; then echo exists; fi") != "exists",
                "Sample name already exists, leaving the device file intact")
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / f"{SAMPLE}.wav"
        with wave.open(str(path), "wb") as audio:
            audio.setparams((1, 2, 8000, 0, "NONE", ""))
            for _ in range(900):
                audio.writeframesraw(bytes(16000))
        adb("push", str(path), destination)
        if tv:
            lyrics = path.with_suffix(".lrc")
            lyrics.write_text("[00:00]静音测试\n[01:00]一分钟\n[02:00]两分钟\n", encoding="utf-8")
            adb("push", str(lyrics), extra[0])
            adb("push", str(path), extra[1])
            print("Use the TV music directory to start K-on-test.wav with the D-pad.")
            return
    print("Open K-on-test.wav from Downloads in K-on, then run this test without --prepare.")


def session():
    dump = adb("shell", "dumpsys media_session")
    # Never print the device's media history. Only drive the generated sample.
    own = dump.partition("package=" + PACKAGE)[2].partition("package=")[0]
    if not own or "active=true" not in own:
        return None
    require(SAMPLE in own, "Expected the silent emulator fixture")
    require(re.search(r"Media button session is .*org\.qingyin\.player/", dump),
            "K-on must own the active media buttons")
    match = re.search(r"state=PlaybackState \{state=(?:[A-Z_]+\()?(\d+)\)?, position=(\d+)", own)
    require(match, "Unrecognized Android media session state")
    return tuple(map(int, match.groups()))


def wait_state(code):
    timeout = time.monotonic() + 30
    while time.monotonic() < timeout:
        state = session()
        if code is None and state is None:
            services = adb("shell", "dumpsys", "activity", "services", PACKAGE)
            if "isForeground=true" not in services:
                return
        elif state and state[0] == code:
            return state[1]
        time.sleep(.4)
    raise SystemExit(f"Timed out waiting for playback state {code}")


def verify():
    initial = session()
    require(initial and initial[0] == 3, "Start playback of the generated sample first")
    pid = adb("shell", "pidof", PACKAGE)
    require(pid, "K-on is not running")
    adb("shell", "input keyevent KEYCODE_HOME")
    time.sleep(3)
    require("isForeground=true" in adb("shell", "dumpsys", "activity", "services", PACKAGE),
            "No foreground playback service")
    adb("shell", "input keyevent KEYCODE_MEDIA_PAUSE")
    first = wait_state(2)
    adb("shell", "input keyevent KEYCODE_MEDIA_PLAY")
    wait_state(3)
    time.sleep(4)
    adb("shell", "input keyevent KEYCODE_MEDIA_PAUSE")
    second = wait_state(2)
    require(second > first + 750, "Media keys or playback stalled in background")
    require(adb("shell", "pidof", PACKAGE) == pid, "Player restarted")
    print(f"Background playback advanced from {first} to {second} ms in the same process")
    adb("shell", "input keyevent KEYCODE_MEDIA_STOP")
    wait_state(None)
    print("Stop removed the session and foreground service")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", help="emulator-NNNN")
    parser.add_argument("--prepare", action="store_true", help="copy a new silent WAV to emulator Downloads")
    parser.add_argument("--prepare-tv", action="store_true", help="copy two silent WAVs and an LRC into TV app storage")
    options = parser.parse_args()
    serial = options.serial
    require(re.fullmatch(r"emulator-\d+", serial) and adb("shell", "getprop ro.kernel.qemu") == "1",
            "Use a disposable emulator, never a personal phone")
    if options.prepare or options.prepare_tv:
        prepare(options.prepare_tv)
    else:
        verify()
