"""Windows 单文件更新与隔离 NSIS 包回归；只在临时目录运行测试程序。"""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'tools'))
import update_artifact


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def run(command, **kwargs):
    result = subprocess.run(command if isinstance(command, str) else [str(part) for part in command], timeout=40,
                            capture_output=True, **kwargs)
    if result.returncode:
        raise RuntimeError(result.stderr.decode('utf-8', errors='replace'))
    return result


with tempfile.TemporaryDirectory(prefix='qtox-update-test-', dir=root/'_build-release') as temporary:
    work = Path(temporary)/'中文 更新目录'
    work.mkdir()
    gcc = Path('C:/msys64/ucrt64/bin/gcc.exe')
    fixtures = {}
    for label in ['old', 'new', 'bad']:
        target = Path(temporary)/(label+'.exe')
        args = [gcc, '-O2', '-static', '-o', target, root/'test/updater/program_fixture.c',
                '-DFIXTURE_LABEL="'+label+'"']
        if label == 'bad': args.append('-DFIXTURE_FAIL')
        run(args)
        fixtures[label] = target
    resource = Path(temporary)/'resource.o'
    run([gcc.with_name('windres.exe'), '-I', root/'src/updater', root/'src/updater/updater.rc', resource])
    native = Path(temporary)/'artifact-native.exe'
    run([gcc, '-O2', '-static', '-o', native, root/'test/updater/artifact_native_test.c',
         root/'src/updater/updateprogress.c', resource, '-lpsapi', '-lshlwapi', '-lcomctl32', '-lgdi32', '-ladvapi32'])
    installer = work/'full-installer.exe'
    script = work/'fixture.nsi'
    script.write_text('Unicode true\nName "qTox isolated update test"\nOutFile "'+str(installer)+'"\n'
                      'RequestExecutionLevel user\nSilentInstall silent\nSection\nSetOutPath "$INSTDIR"\n'
                      'File /oname=qtox.exe "'+str(fixtures['new'])+'"\nSectionEnd\n', encoding='utf-8-sig')
    run(['C:/Program Files (x86)/NSIS/makensis.exe', '/V1', '/INPUTCHARSET', 'UTF8', script])
    assert update_artifact.is_nsis_installer(installer)
    actual = root/'_build-release/qtox.exe'
    update_artifact.validate_windows_program(actual)
    run([native, fixtures['old'], digest(fixtures['old']), installer, actual,
         fixtures['new'], digest(fixtures['new'])])
    # 执行真实 NSIS 引擎，但安装脚本只写入本测试目录，不注册服务、快捷方式或卸载项。
    full = work/'full'
    full.mkdir()
    run(subprocess.list2cmdline([str(installer), '/S']) + ' /D=' + str(full))
    for attempt in range(100):
        if (full/'qtox.exe').exists(): break
        time.sleep(.1)
    assert digest(full/'qtox.exe') == digest(fixtures['new'])
    updater = root/'tools/win-tools/updater.exe'
    for label, expected_return in [('new', 0), ('bad', 1)]:
        application = work/('app-'+label)
        application.mkdir()
        target = application/'qtox.exe'
        shutil.copy2(fixtures['old'], target)
        config = application/'qtox.ini'
        config.write_text('keep-user-data', encoding='utf-8')
        package = work/('update-'+label+'.exe')
        shutil.copy2(fixtures[label], package)
        environment = os.environ.copy()
        environment['QTOX_UPDATE_LOG_DIR'] = str(work/'logs')
        result = subprocess.run([str(updater), str(target), str(package), '--replace',
                                 digest(package), digest(target)], env=environment, timeout=35,
                                capture_output=True)
        assert result.returncode == expected_return, (label, result.returncode)
        time.sleep(2)
        assert config.read_text(encoding='utf-8') == 'keep-user-data'
        assert digest(target) == digest(fixtures['new' if label == 'new' else 'old'])
        assert package.exists() == (label != 'new')
        assert not target.with_suffix('.exe.bak').exists()
print('PASS: native program classification, hashes, Unicode paths, real isolated NSIS install, replacement, rollback and cache cleanup')
