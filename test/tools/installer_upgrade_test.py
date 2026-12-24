"""验证手动安装及静默更新目录策略；只写独立临时目录。"""
from pathlib import Path
import os
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[2]

class InstallerUpgradeTest(unittest.TestCase):
    def test_upgrade_never_starts_old_uninstaller_or_deletes_payload(self):
        source = (ROOT/'platform/windows/installer.nsi').read_text(encoding='utf-8-sig')
        install = source.split('Section "Install"', 1)[1].split('SectionEnd', 1)[0]
        install = '\n'.join(line.split(';')[0] for line in install.splitlines())
        self.assertIn('Call QtoxPrepareUpgrade', source.split('Section -openlogfile',1)[1].split('SectionEnd',1)[0])
        self.assertNotIn('ExecWait', install)
        self.assertNotIn('Delete "$INSTDIR\\bin\\', install)
        self.assertNotIn('$\\r`n', source)
        policy = (ROOT/'platform/windows/installupgrade.nsh').read_text(encoding='utf-8-sig')
        commands = '\n'.join(line.split(';')[0] for line in policy.splitlines())
        self.assertNotIn('Exec', commands)
        self.assertNotIn('RMDir', commands)
        self.assertNotIn('Delete ', commands)

    @unittest.skipUnless(os.name == 'nt', '仅Windows运行真实NSIS引擎')
    def test_first_interactive_install_and_silent_reinstall(self):
        with tempfile.TemporaryDirectory(prefix='qtox-upgrade-', dir=tempfile.gettempdir()) as directory:
            work = Path(directory)
            target = work/'中文 安装目录'
            (target/'bin').mkdir(parents=True)
            config = target/'bin/qtox.ini'
            config.write_bytes(b'keep-profile-settings')
            names = ['updater.exe', 'updater.ver', 'swscale-9.dll', 'swresample-6.dll']
            for name in names: (target/'bin'/name).write_bytes(b'old')
            payload = work/'payload'
            payload.write_bytes(b'new-complete-payload')
            script = work/'install.nsi'
            installer = work/'install.exe'
            # 使用同一生产策略；临时专用注册表名称不存在，不碰真实qTox注册记录。
            text = ('Unicode true\nName "qTox isolated upgrade test"\n'
                'RequestExecutionLevel user\nAutoCloseWindow true\nPage instfiles\n'
                'OutFile "'+str(installer)+'"\n'
                '!define REG_ROOT HKCU\n'
                '!define QTOX_UPDATE_INSTALL_DIR "'+str(target)+'"\n'
                '!define UNINSTALL_PATH "Software\\qTox-Isolated-Upgrade-Regression"\n'
                '!define REG_APP_PATH "Software\\qTox-Isolated-App-Regression"\n'
                '!include "'+str(ROOT/'platform/windows/installupgrade.nsh')+'"\n'
                'Section\nCall QtoxPrepareUpgrade\nSetOverwrite on\nSetOutPath "$INSTDIR\\bin"\n')
            for name in names:
                text += 'File /oname='+name+' "'+str(payload)+'"\n'
            text += 'SectionEnd\n'
            script.write_text(text, encoding='utf-8-sig')
            subprocess.run(['C:/Program Files (x86)/NSIS/makensis.exe','/V1',script],check=True,timeout=30)
            ignored = work/'不应使用的旧路径'
            for silent in [False, True]:
                command = subprocess.list2cmdline([str(installer)]+(['/S'] if silent else []))+' /D='+str(ignored if silent else target)
                subprocess.run(command,check=True,timeout=30)
                for attempt in range(100):
                    if all((target/'bin'/name).read_bytes()==payload.read_bytes() for name in names): break
                    time.sleep(.1)
                for name in names: self.assertEqual((target/'bin'/name).read_bytes(),payload.read_bytes())
                self.assertFalse(ignored.exists())
                self.assertEqual(config.read_bytes(), b'keep-profile-settings')
                for name in names: (target/'bin'/name).write_bytes(b'old')
            import ctypes
            kernel = ctypes.WinDLL('kernel32', use_last_error=True)
            kernel.CreateFileW.argtypes = [ctypes.c_wchar_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p,ctypes.c_uint32,ctypes.c_uint32,ctypes.c_void_p]
            kernel.CreateFileW.restype = ctypes.c_void_p
            kernel.CloseHandle.argtypes = [ctypes.c_void_p]
            handle = kernel.CreateFileW(str(target/'bin/updater.exe'),0x80000000,1,None,3,0,None)
            self.assertNotEqual(handle,ctypes.c_void_p(-1).value)
            try:
                command = subprocess.list2cmdline([str(installer),'/S'])+' /D='+str(target)
                result = subprocess.run(command,timeout=30)
                self.assertNotEqual(result.returncode,0)
                for name in names:self.assertEqual((target/'bin'/name).read_bytes(),b'old')
                self.assertEqual(config.read_bytes(),b'keep-profile-settings')
            finally:kernel.CloseHandle(handle)

if __name__=='__main__': unittest.main()
