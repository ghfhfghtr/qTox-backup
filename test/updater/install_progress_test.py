"""隔离更新流程测试：所有安装命令和程序均为临时目录内的桩，不修改系统安装。"""
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import unittest

UPDATER = Path(__file__).resolve().parents[2] / 'src/updater/updater.sh'
APP = '''#!/bin/bash
while [ "$#" -gt 0 ]; do
  if [ "$1" = --update-ready-file ]; then ready="$2"; shift 2; else shift; fi
done
[ "${MOCK_START_FAIL:-0}" = 1 ] && exit 9
printf 'ready\\n' > "$ready"
exec sleep 30
'''


class InstallFlowTest(unittest.TestCase):
    def run_flow(self, deb=False, cancel=False, mismatch=False, start_fail=False):
        with tempfile.TemporaryDirectory(prefix='qtox-install-test-') as temporary:
            root = Path(temporary)
            tools = root / 'bin'
            tools.mkdir()

            def executable(name, content):
                path = tools / name
                path.write_text(content, encoding='utf-8')
                path.chmod(0o700)
                return path

            app = executable('new-program', APP)
            target = executable('qtox' if deb else 'qtox.AppImage', '#!/bin/sh\nexit 0\n')
            history = root / 'stages'
            ui = executable('progress-ui', f'''#!{sys.executable}
from pathlib import Path
import os, sys, time
status = Path(sys.argv[2])
Path(str(status)+'.ui-ready').write_text('ready\\n')
last = None
while True:
    try: stage = status.read_text().splitlines()[0]
    except (OSError, IndexError): time.sleep(.01); continue
    if stage != last:
        with open(os.environ['MOCK_HISTORY'], 'a') as output: output.write(stage+'\\n')
        last = stage
    if stage in ('failed', 'complete'): break
    time.sleep(.01)
''')
            executable('notify-send', '#!/bin/sh\nexit 0\n')
            executable('dpkg-deb', '#!/bin/sh\n[ "$3" = Package ] && echo qtox || echo test1\n')
            executable('dpkg-query', '#!/bin/sh\nprintf "install ok installed|%s" "${MOCK_VERSION:-test1}"\n')
            dpkg = executable('dpkg', '#!/bin/sh\nsleep .2\ncp "$MOCK_APP" "$MOCK_TARGET"\nchmod +x "$MOCK_TARGET"\n')
            executable('pkexec', '#!/bin/sh\n[ "${MOCK_CANCEL:-0}" = 1 ] && exit 126\n[ "$1" = dpkg ] || exit 77\nshift\nexec "$MOCK_DPKG" "$@"\n')
            package = root / ('update.deb' if deb else 'update.AppImage')
            package.write_bytes(b'!<arch>\nfixture' if deb else app.read_bytes())
            environment = os.environ.copy()
            environment.update(PATH=str(tools)+os.pathsep+environment['PATH'],
                HOME=str(root), XDG_DATA_HOME=str(root/'data'), TMPDIR=str(root),
                QTOX_UPDATE_LOG_DIR=str(root/'logs'), QTOX_UPDATE_PID='99999999',
                QTOX_UPDATE_UI_PROGRAM=str(ui), QTOX_UPDATE_UI_APPIMAGE='0',
                MOCK_HISTORY=str(history), MOCK_APP=str(app), MOCK_TARGET=str(target),
                MOCK_DPKG=str(dpkg), MOCK_CANCEL=str(int(cancel)),
                MOCK_VERSION='wrong' if mismatch else 'test1', MOCK_START_FAIL=str(int(start_fail)))
            process = subprocess.Popen(['bash', str(UPDATER), str(target), str(package)],
                cwd=root, env=environment, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                start_new_session=True)
            try:
                output, _ = process.communicate(timeout=20)
                stages = history.read_text().splitlines()
                failed = cancel or mismatch or start_fail
                self.assertEqual(process.returncode != 0, failed, output.decode(errors='replace'))
                self.assertIn('failed' if failed else 'complete', stages)
                self.assertNotIn('complete' if failed else 'failed', stages)
                self.assertEqual(package.exists(), failed)
                self.assertNotIn(b'%', output)
                if not failed:
                    self.assertEqual(target.read_bytes(), app.read_bytes())
            finally:
                try: os.killpg(process.pid, signal.SIGTERM)
                except ProcessLookupError: pass

    def test_appimage_success(self): self.run_flow()
    def test_deb_success(self): self.run_flow(deb=True)
    def test_authorization_cancel(self): self.run_flow(deb=True, cancel=True)
    def test_installed_version_mismatch(self): self.run_flow(deb=True, mismatch=True)
    def test_startup_failure(self): self.run_flow(start_fail=True)


if __name__ == '__main__':
    unittest.main()
