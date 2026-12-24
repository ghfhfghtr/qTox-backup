"""更新形态与运行库兼容性测试，不访问实际账号和线上发布入口。"""
import importlib.util
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import update_artifact as artifact


def windows_pe(installer=False, machine=0x8664, magic=0x20b):
    data = bytearray(1024)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 128)
    data[128:132] = b'PE\0\0'
    struct.pack_into('<HH', data, 132, machine, 1)
    struct.pack_into('<HH', data, 148, 240, 2)
    struct.pack_into('<H', data, 152, magic)
    struct.pack_into('<II', data, 128 + 24 + 240 + 16, 512, 512)
    # 内嵌助手包含识别字串，不能因此把主程序误认成安装器。
    text = b'Nullsoft Install System NullsoftInst'
    data[600:600+len(text)] = text
    if installer:
        data += b'\0'*4 + b'\xef\xbe\xad\xdeNullsoftInst' + b'\0'*16
    return bytes(data)


class ArtifactTests(unittest.TestCase):
    def test_embedded_installer_words_do_not_change_program_type(self):
        with tempfile.TemporaryDirectory() as name:
            program = Path(name)/'qtox.exe'
            program.write_bytes(windows_pe())
            artifact.validate_windows_program(program)
            self.assertFalse(artifact.is_nsis_installer(program))
            program.write_bytes(windows_pe(True))
            self.assertTrue(artifact.is_nsis_installer(program))
            with self.assertRaises(ValueError): artifact.validate_windows_program(program)

    def test_installer_architecture_must_match_channel(self):
        with tempfile.TemporaryDirectory() as name:
            installer = Path(name)/'Win-qtox-v2611.22-32.exe'
            installer.write_bytes(windows_pe(True, machine=0x14c, magic=0x10b))
            artifact.validate_windows_installer(installer)
            self.assertEqual(artifact.pe_machine(installer), 0x14c)

    def test_runtime_changes_require_full_installer(self):
        with tempfile.TemporaryDirectory() as name:
            old, new = Path(name)/'old', Path(name)/'new'
            for root in (old, new):
                (root/'platforms').mkdir(parents=True)
                (root/'libtoxcore.dll').write_bytes(b'core')
                (root/'platforms/qwindows.dll').write_bytes(b'qt-plugin')
                (root/'qtox.exe').write_bytes(windows_pe())
            (new/'qtox.exe').write_bytes(windows_pe()+b'new-build')
            self.assertEqual(len(artifact.verify_compatible_runtime(old, new)), 2)
            (new/'libtoxcore.dll').write_bytes(b'changed-core')
            with self.assertRaises(ValueError): artifact.verify_compatible_runtime(old, new)

    def test_x86_and_linux_deb_program_and_runtime_validation(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            x86 = root/'qtox-32.exe'
            x86.write_bytes(windows_pe(False, machine=0x14c, magic=0x10b))
            artifact.validate_windows_program(x86, expected_machine=0x14c)
            with self.assertRaises(ValueError): artifact.validate_windows_program(x86, expected_machine=0x8664)

            elf = bytearray(64)
            elf[:4] = b'\x7fELF'
            elf[4] = 2
            elf[5] = 1
            struct.pack_into('<HH', elf, 16, 3, 62)
            linux_bin = root/'qtox.orig'
            linux_bin.write_bytes(bytes(elf))
            artifact.validate_linux_program(linux_bin)

            elf[8:11] = b'AI\x02'
            appimage = root/'qtox.AppImage'
            appimage.write_bytes(bytes(elf))
            with self.assertRaises(ValueError): artifact.validate_linux_program(appimage)

            deb_old, deb_new = root/'deb-old', root/'deb-new'
            for d in (deb_old, deb_new):
                (d/'lib').mkdir(parents=True)
                (d/'plugins/platforms').mkdir(parents=True)
                (d/'app').mkdir(parents=True)
                (d/'lib/libtoxcore.so.2').write_bytes(b'deb-core')
                (d/'plugins/platforms/libqxcb.so').write_bytes(b'deb-xcb')
                (d/'app/qtox.orig').write_bytes(linux_bin.read_bytes())
            (deb_new/'app/qtox.orig').write_bytes(linux_bin.read_bytes() + b'updated')
            files = artifact.verify_compatible_runtime(deb_old, deb_new, 'linux-deb')
            self.assertIn('lib/libtoxcore.so.2', files)
            self.assertIn('plugins/platforms/libqxcb.so', files)
            (deb_new/'lib/libtoxcore.so.2').write_bytes(b'changed-deb-core')
            with self.assertRaises(ValueError): artifact.verify_compatible_runtime(deb_old, deb_new, 'linux-deb')


if __name__ == '__main__': unittest.main()
