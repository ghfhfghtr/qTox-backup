import sys
from pathlib import Path
import unittest
import tempfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
from workspace_guard import validate_context, validate_cache


class WorkspaceGuardTest(unittest.TestCase):
    def test_correct_workspaces(self):
        self.assertEqual(validate_context('D:\\tox\\qTox-master\\qTox-master', 'stable', 'fix')[0], 'stable')
        self.assertEqual(validate_context('D:/tox/qTox-development', 'development', 'feature')[0], 'development')
        validate_context('D:/tox/qTox-master/qTox-master', 'stable', 'publish', 'stable')
        validate_context('D:/tox/qTox-development', 'development', 'publish', 'beta')
        validate_context('/mnt/d/tox/qTox-master/qTox-master', 'stable', 'build')

    def test_cache_requires_matching_source_and_private_core(self):
        with tempfile.TemporaryDirectory() as temporary, patch('workspace_guard.sys.platform', 'win32'), \
                patch('workspace_guard.WINDOWS_BUILD_ROOT', Path(temporary).resolve() / 'storage'):
            root = Path(temporary).resolve()
            cache = root / 'storage/stable/client/CMakeCache.txt'
            cache.parent.mkdir(parents=True)
            prefix = root / 'storage/stable/toxcore-install'
            cache.write_text(f'CMAKE_HOME_DIRECTORY:INTERNAL={root}\nQTOX_TOXCORE_PREFIX:PATH={prefix}\n', encoding='utf-8')
            validate_cache(root, 'stable', cache)
            with self.assertRaises(ValueError):
                validate_cache(root, 'development', cache)

            cache.write_text(f'CMAKE_HOME_DIRECTORY:INTERNAL={root}\nQTOX_TOXCORE_PREFIX:PATH=C:/toxcore\n', encoding='utf-8')
            with self.assertRaises(ValueError):
                validate_cache(root, 'stable', cache)
            cache.write_text(f'CMAKE_HOME_DIRECTORY:INTERNAL=E:/other-project\nQTOX_TOXCORE_PREFIX:PATH={prefix}\n', encoding='utf-8')
            with self.assertRaises(ValueError):
                validate_cache(root, 'stable', cache)

    def test_mismatches_stop(self):
        for root, branch, purpose, channel in [
            ('D:/tox/qTox-master/qTox-master', 'development', 'build', None),
            ('D:/tox/qTox-master/qTox-master', '', 'inspect', None),
            ('D:/tox/qTox-master/qTox-master', 'stable', 'feature', None),
            ('D:/tox/qTox-development', 'development', 'fix', None),
            ('D:/tox/qTox-development', 'development', 'publish', 'stable'),
            ('D:/tox/qTox-master/qTox-master', 'stable', 'publish', 'beta'),
            ('D:/tox/qTox-master/qTox-master', 'stable', 'publish', None),
            ('D:/tox/qTox-master/qTox-master', 'timeslice-build', 'build', None),
            ('E:/yuanma/qTox-stable', 'stable', 'build', None),
        ]:
            with self.subTest(root=root, branch=branch, purpose=purpose, channel=channel):
                with self.assertRaises(ValueError):
                    validate_context(root, branch, purpose, channel)

    def test_x86_requires_matching_core_and_compiler(self):
        with tempfile.TemporaryDirectory() as temporary, patch('workspace_guard.sys.platform', 'win32'), \
                patch('workspace_guard.WINDOWS_BUILD_ROOT', Path(temporary).resolve() / 'storage'):
            root = Path(temporary).resolve()
            cache = root / 'storage/development/x86/client/CMakeCache.txt'
            cache.parent.mkdir(parents=True)
            prefix = root / 'storage/development/x86/toxcore-install'
            base = f'CMAKE_HOME_DIRECTORY:INTERNAL={root}\nQTOX_TOXCORE_PREFIX:PATH={prefix}\n'
            cache.write_text(base + 'CMAKE_CXX_COMPILER:FILEPATH=C:/msys64/mingw32/bin/g++.exe\n')
            validate_cache(root, 'development', cache)
            with self.assertRaises(ValueError):
                validate_cache(root, 'stable', cache)
            cache.write_text(base + 'CMAKE_CXX_COMPILER:FILEPATH=C:/msys64/ucrt64/bin/g++.exe\n')
            with self.assertRaises(ValueError):
                validate_cache(root, 'development', cache)


if __name__ == '__main__':
    unittest.main()
