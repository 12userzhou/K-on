"""Opt-in WebEngine smoke test. Only fresh profiles and unauthenticated pages."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

# A process can disappear after /proc opens its file but before read().
def children(pid):
    found = set()
    for f in Path(f'/proc/{pid}/task').glob('*/children'):
        try:
            found.update(map(int, f.read_text().split()))
        except (FileNotFoundError, ProcessLookupError):
            pass
    return found

def running(pid):
    try:
        return Path(f'/proc/{pid}/stat').read_text().rsplit(') ', 1)[1][0] != 'Z'
    except (FileNotFoundError, ProcessLookupError):
        return False

def check(helper, provider, method):
    with tempfile.TemporaryDirectory(prefix='qingyin-webcheck-') as d:
        env = dict(os.environ, XDG_CONFIG_HOME=d, XDG_CACHE_HOME=d, XDG_DATA_HOME=d,
                   XDG_RUNTIME_DIR=d, QT_QPA_PLATFORM='offscreen')
        for var in ('WAYLAND_DISPLAY','DISPLAY','QT_QPA_PLATFORMTHEME','DBUS_SESSION_BUS_ADDRESS'):
            env.pop(var,None)
        with subprocess.Popen([helper, provider, method], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=env) as p:
            try:
                end = time.monotonic() + 7
                while not children(p.pid) and time.monotonic() < end:
                    assert p.poll() is None, 'helper exited before starting WebEngine'
                    time.sleep(.05)
                time.sleep(.75)
                assert p.poll() is None
                descendants = children(p.pid)
                assert descendants, 'no WebEngine process'
                for child in list(descendants):
                    descendants.update(children(child))
                p.stdin.close()
                assert p.wait(timeout=5) == 0, 'unclean helper exit'
                output = p.stdout.read()
                if provider.endswith('-site'):
                    assert not output, 'independent website returned data'
                else:
                    assert json.loads(output) == {'ok':False,'code':'cancelled'}
                end = time.monotonic() + 3
                while any(map(running,descendants)) and time.monotonic() < end:
                    time.sleep(.05)
                assert not any(map(running,descendants)), 'lingering WebEngine child'
                print(provider, method, 'closed cleanly', len(descendants), 'child processes released')
            finally:
                if p.poll() is None:
                    p.kill()
                    p.wait(timeout=3)

if __name__ == '__main__':
    binary = Path(sys.argv[1]).resolve()
    for provider, method in [('bili','web-qq'), ('kw-site','web'), ('kg-site','web'), ('wy','web-sms'), ('mg-site','web')]:
        check(binary,provider,method)
    for provider, method in [('invalid','web'), ('mg-site','web-qq'), ('bili','unknown')]:
        run = subprocess.run([binary,provider,method], capture_output=True, timeout=5)
        assert run.returncode == 2 and not run.stdout
    print('unsupported providers and methods rejected')
