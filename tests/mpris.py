"""Exercise the real player on an isolated session bus with generated, silent tracks."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import time
import wave

import dbus
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

ROOT = 'org.mpris.MediaPlayer2'
NAME = ROOT + '.qingyin'
PLAYER = ROOT + '.Player'
PATH = '/org/mpris/MediaPlayer2'


def wait_for(condition, message='state transition', timeout=7):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        while GLib.MainContext.default().iteration(False):
            pass
        if condition():
            return
        time.sleep(.025)
    raise AssertionError('Timed out waiting for ' + message)


def expect_error(run):
    try:
        run()
    except dbus.exceptions.DBusException as e:
        assert e.get_dbus_name().endswith(('InvalidArgs', 'Failed')), e.get_dbus_name()
    else:
        raise AssertionError('D-Bus call should have returned an error')


def measure(pid, label):
    if not Path('/proc/self/smaps_rollup').exists():
        return
    stats = {}
    for line in Path(f'/proc/{pid}/smaps_rollup').read_text().splitlines():
        key, _, v = line.partition(':')
        if key in ('Pss', 'Rss'):
            stats[key] = round(int(v.split()[0]) / 1024, 1)
    children = Path(f'/proc/{pid}/task/{pid}/children').read_text().strip().split()
    print(label, stats, 'MiB, children', len(children), flush=True)
    assert not children


def run_tests(binary, directory):
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    assert not bus.name_has_owner(NAME)
    files = [directory / name for name in ('first.wav', '第二首.wav', 'third song.wav')]
    for path in files:
        with wave.open(str(path), 'wb') as audio:
            audio.setparams((1, 2, 8000, 0, 'NONE', ''))
            audio.writeframes(bytes(16000 * 32))
    children = []
    diagnostics = []

    def start(*args):
        # A user's global Qt debugging settings must not expose a file path
        # (or a signed URL in the same media diagnostics) in the player logs.
        logs = tempfile.TemporaryFile()
        diagnostics.append(logs)
        environment = dict(os.environ, QT_FFMPEG_DEBUG="1", QT_LOGGING_RULES="qt.multimedia.*=true")
        process = subprocess.Popen([binary, *args], stdin=subprocess.DEVNULL,
                                   stdout=logs, stderr=logs, env=environment)
        children.append(process)
        name = NAME if len(children) == 1 else f'{NAME}.instance{process.pid}'
        wait_for(lambda: bus.name_has_owner(name), 'service registration')
        assert bus.get_unix_user(name) == os.getuid()
        return process, bus.get_object(name, PATH)

    try:
        empty, obj = start()
        props = dbus.Interface(obj, dbus.PROPERTIES_IFACE)
        root = dbus.Interface(obj, ROOT)
        player = dbus.Interface(obj, PLAYER)
        assert props.Get(ROOT, 'Identity') == 'K-on'
        assert props.Get(ROOT, 'DesktopEntry') == 'qingyin'
        assert list(props.Get(ROOT, 'SupportedUriSchemes')) == ['file']
        assert props.Get(ROOT, 'CanRaise') and props.Get(ROOT, 'CanQuit')
        assert props.Get(PLAYER, 'PlaybackStatus') == 'Stopped'
        assert not props.Get(PLAYER, 'CanPlay')
        assert not props.Get(PLAYER, 'CanSeek')
        assert not props.Get(PLAYER, 'Metadata')
        root.Raise()
        # Opening the launcher again should return to the running player.
        again = subprocess.run([binary], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, timeout=5, check=True)
        assert again.returncode == 0 and empty.poll() is None
        assert not any(name.startswith(NAME + '.instance') for name in bus.list_names())
        expect_error(player.PlayPause)
        for uri in ('https://example.org/file.wav', 'file://remote/file.wav',
                    files[0].as_uri()+'?query', 'file:///missing-audio.mp3'):
            expect_error(lambda: player.OpenUri(uri))
        measure(empty.pid, 'idle')

        process, obj2 = start(*files[:2])
        props2 = dbus.Interface(obj2, dbus.PROPERTIES_IFACE)
        player2 = dbus.Interface(obj2, PLAYER)
        root2 = dbus.Interface(obj2, ROOT)
        changed, seeks = [], []
        props2.connect_to_signal('PropertiesChanged',
            lambda interface, updates, invalidated: changed.extend(updates.keys()) if interface == PLAYER else None)
        player2.connect_to_signal('Seeked', lambda pos: seeks.append(int(pos)))
        get = lambda key: props2.Get(PLAYER, key)
        put = lambda key, value: props2.Set(PLAYER, key, value)
        meta = lambda: get('Metadata')
        ready = lambda: get('CanSeek') and get('PlaybackStatus') == 'Playing'
        wait_for(ready, 'local playback')
        wait_for(lambda: get('Position') > 50000, 'advancing position')
        assert meta()['xesam:title'] == 'first'
        assert meta()['mpris:length'] == 32000000
        assert 'xesam:url' not in meta()
        first_id = meta()['mpris:trackid']
        assert get('CanGoPrevious') and get('CanGoNext') and get('CanPause')
        measure(process.pid, 'playing')
        player2.Pause()
        wait_for(lambda: get('PlaybackStatus') == 'Paused')
        player2.SetPosition(first_id, dbus.Int64(3200000))
        wait_for(lambda: 3200000 in seeks and get('Position') == 3200000, 'absolute seek')
        player2.Seek(dbus.Int64(-700000))
        wait_for(lambda: 2500000 in seeks and get('Position') == 2500000, 'relative seek')
        player2.SetPosition(first_id, dbus.Int64(-4))
        player2.SetPosition(first_id, dbus.Int64(40000000))
        assert get('Position') == 2500000
        player2.Seek(dbus.Int64(-10000000))
        assert get('Position') == 0
        player2.Next()
        wait_for(lambda: get('PlaybackStatus') == 'Paused' and get('CanSeek'), 'paused next')
        assert meta()['xesam:title'] == '第二首' and meta()['mpris:trackid'] != first_id
        player2.SetPosition(first_id, dbus.Int64(6000000))
        assert get('Position') == 0
        player2.Previous()
        wait_for(lambda: get('PlaybackStatus') == 'Paused' and get('CanSeek'), 'paused previous')
        assert meta()['xesam:title'] == 'first'
        player2.Seek(dbus.Int64(40000000))
        wait_for(lambda: get('CanSeek') and meta()['xesam:title'] == '第二首', 'seek past end')
        player2.PlayPause()
        wait_for(ready)
        player2.Previous()
        wait_for(ready)
        assert meta()['xesam:title'] == 'first'
        for mode in ('Playlist', 'Track', 'None'):
            put('LoopStatus', mode)
            assert get('LoopStatus') == mode
        put('Shuffle', dbus.Boolean(True))
        assert get('Shuffle')
        put('Shuffle', dbus.Boolean(False))
        put('Volume', dbus.Double(0.37))
        assert abs(get('Volume')-.37) < .001
        put('Volume', dbus.Double(-4))
        assert get('Volume') == 0
        player2.Stop()
        wait_for(lambda: get('PlaybackStatus') == 'Stopped' and not get('CanSeek'))
        player2.Next()
        assert get('PlaybackStatus') == 'Stopped' and meta()['xesam:title'] == '第二首'
        player2.Play()
        wait_for(ready)
        wait_for(lambda: {'Metadata', 'PlaybackStatus', 'Volume', 'Shuffle', 'LoopStatus'} <= set(changed),
                 'PropertiesChanged')
        assert 'Position' not in changed
        # Exercise real EndOfMedia callbacks, including the case where Qt
        # goes through Stopped before the queued transition is processed.
        put('LoopStatus', 'None')
        player2.Stop()
        assert get('Position') == 0
        if meta()['xesam:title'] != 'first':
            player2.Previous()
        player2.Play()
        wait_for(ready, 'ready to play first track again')
        first = meta()['mpris:trackid']
        player2.SetPosition(first, dbus.Int64(31700000))
        wait_for(lambda: ready() and meta()['xesam:title'] == '第二首',
                 'automatic advance at end of stream')
        second = meta()['mpris:trackid']
        assert second != first
        put('LoopStatus', 'Track')
        seeks.clear()
        player2.SetPosition(second, dbus.Int64(31700000))
        wait_for(lambda: ready() and 31700000 in seeks and 0 in seeks and get('Position') < 5000000,
                 'single-track repeat and position reset')
        assert meta()['mpris:trackid'] == second
        put('LoopStatus', 'Playlist')
        player2.SetPosition(second, dbus.Int64(31700000))
        wait_for(lambda: ready() and meta()['xesam:title'] == 'first', 'playlist wraps to first')
        put('LoopStatus', 'None')
        player2.Next()
        wait_for(lambda: ready() and meta()['xesam:title'] == '第二首', 'ready on last track')
        player2.SetPosition(meta()['mpris:trackid'], dbus.Int64(31700000))
        wait_for(lambda: get('PlaybackStatus') == 'Stopped' and not get('CanSeek') and get('Position') == 0,
                 'stop after last track')
        assert 'Position' not in changed
        print('automatic advance, single repeat, playlist wrap and final stop passed', flush=True)
        root2.Quit()
        assert process.wait(timeout=5) == 0
        assert bus.name_has_owner(NAME)
        player.OpenUri(files[2].as_uri())
        wait_for(lambda: props.Get(PLAYER, 'CanSeek'))
        assert props.Get(PLAYER, 'Metadata')['xesam:title'] == 'third song'
        if shutil.which('playerctl'):
            def ctl(*args):
                return subprocess.check_output(['playerctl', '--player=qingyin', *args],
                    text=True, timeout=5).strip()
            assert ctl('status') == 'Playing'
            ctl('pause')
            assert ctl('status') == 'Paused'
            ctl('position', '2.5')
            assert abs(float(ctl('position'))-2.5) < .05
            assert ctl('metadata', 'xesam:title') == 'third song'
            ctl('play')
            assert ctl('status') == 'Playing'
            print('playerctl passed')
        root.Quit()
        assert empty.wait(timeout=5) == 0
        wait_for(lambda: not bus.name_has_owner(NAME), 'service removal')
    finally:
        for process in children:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
        for logs in diagnostics:
            with logs:
                logs.seek(0)
                output = logs.read()
                assert all(os.fsencode(path.name) not in output for path in files), "Playback path in diagnostics"
                assert b"FFmpeg log:" not in output, "Player inherited FFmpeg debug logging"


if __name__ == '__main__':
    if len(sys.argv) == 2:
        with tempfile.TemporaryDirectory(prefix='qingyin-test-') as d:
            env = dict(os.environ, XDG_CONFIG_HOME=d, XDG_DATA_HOME=d, QT_QPA_PLATFORM='offscreen',
                       XDG_RUNTIME_DIR=d, QINGYIN_AUDIO_RUNTIME=os.getenv('XDG_RUNTIME_DIR', ''))
            for var in ('WAYLAND_DISPLAY', 'DISPLAY', 'QT_QPA_PLATFORMTHEME'):
                env.pop(var, None)
            sys.exit(subprocess.call(['dbus-run-session', '--', sys.executable, __file__,
                                     str(Path(sys.argv[1]).resolve()), d], env=env))
    if os.getenv('QINGYIN_AUDIO_RUNTIME'):
        os.environ['XDG_RUNTIME_DIR'] = os.environ['QINGYIN_AUDIO_RUNTIME']
    run_tests(sys.argv[1], Path(sys.argv[2]))
