"""Launch an installed K-on desktop entry with a silent, local WAV."""
import os
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

import dbus
import gi
from gi.repository import Gio, GLib

try:
    gi.require_version("GioUnix", "2.0")
    from gi.repository.GioUnix import DesktopAppInfo
except (ImportError, ValueError):
    from gi.repository.Gio import DesktopAppInfo


def wait_for(condition):
    deadline = time.monotonic() + 9
    while not condition():
        if time.monotonic() >= deadline:
            raise AssertionError("Desktop operation timed out")
        time.sleep(.035)


def check(prefix, directory):
    if os.environ.get("QINGYIN_AUDIO_RUNTIME"):
        os.environ["XDG_RUNTIME_DIR"] = os.environ["QINGYIN_AUDIO_RUNTIME"]
    name = "org.mpris.MediaPlayer2.qingyin"
    bus = dbus.SessionBus()
    assert not bus.name_has_owner(name)
    entry = DesktopAppInfo.new("qingyin.desktop")
    # Ubuntu 24.04 exposes get_filename as an unbound GioUnix function.
    # The underlying GObject property works with both Gio and GioUnix.
    assert entry and Path(entry.props.filename).resolve() == prefix / "share/applications/qingyin.desktop"
    labels = GLib.KeyFile()
    labels.load_from_file(entry.props.filename, GLib.KeyFileFlags.KEEP_TRANSLATIONS)
    assert labels.get_string("Desktop Entry", "Name") == "轻音"
    for locale, expected in (("zh_CN", "轻音"), ("en_US", "K-on")):
        assert labels.get_locale_string("Desktop Entry", "Name", locale) == expected
    assert entry.get_name() == labels.get_locale_string("Desktop Entry", "Name", None)
    assert entry.get_executable() == "K-on"
    assert (prefix / "bin/K-on").samefile(prefix / "bin/qingyin")
    assert entry.get_icon().to_string() == "qingyin"
    assert (prefix / "share/icons/hicolor/scalable/apps/qingyin.svg").is_file()
    wav = directory / "测试 空格.wav"
    with wave.open(str(wav), "wb") as audio:
        audio.setparams((1, 2, 8000, 0, "NONE", ""))
        audio.writeframes(bytes(16000 * 15))

    if not entry.launch([Gio.File.new_for_path(str(wav))], None):
        raise AssertionError("Could not launch K-on")
    wait_for(lambda: bus.name_has_owner(name))
    obj = bus.get_object(name, "/org/mpris/MediaPlayer2")
    root = dbus.Interface(obj, "org.mpris.MediaPlayer2")
    try:
        props = dbus.Interface(obj, dbus.PROPERTIES_IFACE)

        def get(key):
            return props.Get("org.mpris.MediaPlayer2.Player", key)

        wait_for(lambda: get("PlaybackStatus") == "Playing" and get("CanSeek"))
        metadata = get("Metadata")
        assert metadata["xesam:title"] == wav.stem and "xesam:url" not in metadata
        assert props.Get("org.mpris.MediaPlayer2", "DesktopEntry") == "qingyin"
        print("Desktop entry, icon, Unicode filename and metadata passed")
    finally:
        root.Quit()
        wait_for(lambda: not bus.name_has_owner(name))
    print("Desktop instance quit successfully")


def launch(prefix):
    if not os.access(prefix / "bin/qingyin", os.X_OK):
        raise SystemExit("Expected an installed player in PREFIX/bin/qingyin")
    with tempfile.TemporaryDirectory(prefix="qingyin-desktop-") as tmp:
        env = dict(os.environ, GIO_USE_VFS="local", QT_QPA_PLATFORM="offscreen",
                   XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp,
                   XDG_DATA_HOME=tmp, XDG_STATE_HOME=tmp,
                   XDG_DATA_DIRS=str(prefix / "share") + ":/usr/share",
                   QINGYIN_AUDIO_RUNTIME=os.getenv("XDG_RUNTIME_DIR", ""),
                   PATH=str(prefix / "bin") + ":/usr/bin:/bin")
        for key in ("DBUS_SESSION_BUS_ADDRESS", "DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORMTHEME"):
            env.pop(key, None)
        return subprocess.call(["dbus-run-session", "--", sys.executable,
                                str(Path(__file__).resolve()), str(prefix), tmp], env=env)


if __name__ == "__main__":
    if len(sys.argv) == 2:
        sys.exit(launch(Path(sys.argv[1]).resolve()))
    if len(sys.argv) == 3:
        check(Path(sys.argv[1]), Path(sys.argv[2]))
    else:
        sys.exit("Usage: desktop.py PREFIX")
