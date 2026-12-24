import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import windows_runtime as runtime


def pe(machine=0x14C):
    data = bytearray(512)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 0x3C, 128)
    data[128:132] = b'PE\0\0'
    struct.pack_into('<H', data, 132, machine)
    return bytes(data)


class RuntimeTests(unittest.TestCase):
    def test_missing_dependency_is_copied_and_architecture_checked(self):
        with tempfile.TemporaryDirectory() as name:
            root, source = Path(name) / 'runtime', Path(name) / 'source'
            root.mkdir()
            source.mkdir()
            (root / 'qtox.exe').write_bytes(pe())
            (source / 'libneeded.dll').write_bytes(pe())

            def runner(command, **_):
                target = Path(command[-1]).name
                imports = {'qtox.exe': 'DLL Name: libneeded.dll\n', 'libneeded.dll': ''}
                return subprocess.CompletedProcess(command, 0, imports[target], '')

            copied = runtime.resolve_runtime(root, [source], 'objdump', runner)
            self.assertEqual([path.name for path in copied], ['libneeded.dll'])
            self.assertTrue((root / 'libneeded.dll').is_file())

            (root / 'libneeded.dll').unlink()
            (source / 'libneeded.dll').write_bytes(pe(0x8664))
            with self.assertRaises(ValueError):
                runtime.resolve_runtime(root, [source], 'objdump', runner)

    def test_unknown_dependency_is_rejected(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name) / 'runtime'
            root.mkdir()
            (root / 'qtox.exe').write_bytes(pe())

            def runner(command, **_):
                return subprocess.CompletedProcess(command, 0, 'DLL Name: missing.dll\n', '')

            with self.assertRaises(ValueError):
                runtime.resolve_runtime(root, [], 'objdump', runner)


if __name__ == '__main__':
    unittest.main()
