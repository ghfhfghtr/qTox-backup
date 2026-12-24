"""离屏运行真实更新提示和登录窗口，使用全新临时HOME，不访问实际账号。"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


def wait_file(path, process, timeout=30):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if path.exists() and path.read_text() == 'ready\n': return
        if process.poll() is not None: raise AssertionError(f'process exited: {process.returncode}')
        time.sleep(.1)
    raise AssertionError('visible window acknowledgement timed out')


def stop(process):
    if process.poll() is None:
        process.terminate()
        try: process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


with tempfile.TemporaryDirectory(prefix='qtox-startup-ui-test-') as temporary:
    root = Path(temporary)
    binary = root/'qtox-test'
    shutil.copy2(sys.argv[1], binary)
    environment = os.environ.copy()
    environment.update(HOME=str(root), XDG_CONFIG_HOME=str(root/'config'),
        XDG_DATA_HOME=str(root/'data'), XDG_CACHE_HOME=str(root/'cache'),
        QT_QPA_PLATFORM='offscreen', TMPDIR=str(root))
    with (root/'run.log').open('wb') as log:
        status = root/'status'
        status.write_text('installing\n正在安装\n0\n')
        ui = subprocess.Popen([str(binary), '--update-progress', str(status)],
            env=environment, cwd=root, stdout=log, stderr=log)
        try:
            wait_file(root/'status.ui-ready', ui)
            assert not (root/'qtox.ini').exists(), 'progress mode must not initialize an account'
            status.write_text('complete\n启动已确认\n0\n')
            assert ui.wait(timeout=5) == 0
        finally: stop(ui)
        ready = root/'startup-ready'
        profile = root/'portable'
        profile.mkdir()
        login = subprocess.Popen([str(binary), '-l', '-D', str(profile), '--update-ready-file', str(ready)],
            env=environment, cwd=root, stdout=log, stderr=log)
        try:
            wait_file(ready, login)
            assert login.poll() is None
        except Exception:
            print((root/'run.log').read_text(errors='replace')[-6000:])
            raise
        finally: stop(login)
print('PASS: independent progress window and visible login acknowledgement')
