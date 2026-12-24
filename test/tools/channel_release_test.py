import copy
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tools'))
import channel_release as channels
from update_artifact_test import windows_pe

def descriptor():
    build = '20261102000001'
    platforms, evidence = {}, {}
    for name in ['windows', 'linux-deb', 'linux-appimage']:
        key = f'releases/builds/{build}/{name}/package'
        info = {'key': key, 'size': 10, 'sha256': 'a'*64, 'md5': 'b'*32}
        evidence[name] = info
        platforms[name] = {'fullUrl': channels.release.PUBLIC_URL + '/' + key,
                          'fullSize': 10, 'fullHash': 'a'*64, 'installMode': 'package'}
    return {'payload': {'schema': 2, 'latest': '2611.02', 'build': build, 'channel': 'beta',
            'published_at': '2026-11-02T00:00:00Z',
            'releases': [{'to': '2611.02', 'build': build, 'platforms': platforms}]}, 'evidence': evidence}

class FakeStorage:
    class Error(Exception): pass
    class exceptions:
        ClientError = None
    def __init__(self):
        self.writes = []
    def get_object(self, **kwargs):
        return {'Body': io.BytesIO(b'{"previous":true}')}

FakeStorage.exceptions.ClientError = FakeStorage.Error

class ChannelReleaseTests(unittest.TestCase):
    def test_x86_package_is_additive_and_cannot_use_portable_key(self):
        data = descriptor()
        build = data['payload']['build']
        key = 'releases/2611.02/windows-x86/Win-qtox-v2611.02-32.exe'
        package = {'fullUrl': channels.release.PUBLIC_URL + '/' + key,
                   'fullSize': 10, 'fullHash': 'a'*64, 'installMode': 'package', 'updaterMin': '2609.26'}
        data['payload']['releases'][0]['platforms']['windows-x86'] = package
        data['evidence']['windows-x86'] = {'key': key, 'size': 10, 'sha256': 'a'*64, 'md5': 'b'*32}
        channels.validate_descriptor(data)
        missing = copy.deepcopy(data)
        del missing['evidence']['windows-x86']
        with self.assertRaises(ValueError): channels.validate_descriptor(missing)
        portable = copy.deepcopy(data)
        portable['payload']['releases'][0]['platforms']['windows-x86-portable'] = package
        with self.assertRaises(ValueError): channels.validate_descriptor(portable)
        misplaced = copy.deepcopy(data)
        misplaced_key = f'releases/builds/{build}/windows-x86/Win-qtox-v2611.02-32.exe'
        misplaced['evidence']['windows-x86']['key'] = misplaced_key
        misplaced['payload']['releases'][0]['platforms']['windows-x86']['fullUrl'] = channels.release.PUBLIC_URL + '/' + misplaced_key
        with self.assertRaises(ValueError): channels.validate_descriptor(misplaced)

    def test_binary_stable_preserves_legacy_manifest(self):
        data = descriptor()
        payload = data['payload']
        payload.update(schema=3, binaryOnly=True)
        program = payload['releases'][0]['platforms']['windows']
        program.update(artifactType='windows-program', installMode='replace', updaterMin='2611.02',
                       baseExeHashes=['c'*64], runtimeFiles={'libtoxcore.dll': 'd'*64,
                       'platforms/qwindows.dll': 'e'*64})
        payload['releases'][0]['platforms'] = {'windows': program, 'windows-portable': copy.deepcopy(program)}
        data['evidence'] = {'windows': data['evidence']['windows']}
        channels.validate_descriptor(data)
        broken = copy.deepcopy(data)
        broken['payload']['releases'][0]['platforms']['windows-portable']['fullHash'] = 'f'*64
        with self.assertRaises(ValueError): channels.validate_descriptor(broken)
        writes = []
        reads = {'manifest.json': {'latest': '2611.02', 'build': '20261101000000'}}
        with tempfile.TemporaryDirectory() as directory, \
             patch.object(channels, 'BUILD', Path(directory)), \
             patch.object(channels, 'read_json', side_effect=lambda _, key: reads.get(key)), \
             patch.object(channels, 'signed', side_effect=lambda value: json.dumps(value).encode()), \
             patch.object(channels, 'put_small', side_effect=lambda _, key, raw: writes.append(key)), \
             patch.object(channels.requests, 'get') as public, \
             patch.object(channels, 'verified', return_value={'build': payload['build']}):
            public.return_value.status_code = 200
            public.return_value.content = json.dumps({**payload, 'channel': 'stable'}).encode()
            channels.publish_stable(FakeStorage(), payload)
        self.assertEqual(writes, ['update-baseline.json', 'release-index.json', 'manifest-v2.json'])
        with patch.object(channels, 'read_json', return_value={'latest': '2610.31'}):
            with self.assertRaises(ValueError): channels.publish_stable(FakeStorage(), payload)

    def test_bare_program_cannot_be_published_as_installer(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory)/'Win-qtox-v2611.02-64.exe'
            target.write_bytes(b'MZ' + b'ordinary-program')
            with self.assertRaises(ValueError): channels.validate_package(target, target.name, 'windows')
            target.write_bytes(windows_pe(True))
            with patch.object(channels, 'package_payload_machine', return_value=0x8664):
                channels.validate_package(target, target.name, 'windows')
            x86 = Path(directory)/'Win-qtox-v2611.02-32.exe'
            x86.write_bytes(windows_pe(True, machine=0x14c, magic=0x10b))
            with patch.object(channels, 'package_payload_machine', return_value=0x14c):
                channels.validate_package(x86, x86.name, 'windows-x86')
            with patch.object(channels, 'package_payload_machine', return_value=0x14c):
                with self.assertRaises(ValueError): channels.validate_package(x86, x86.name, 'windows')
            image = Path(directory)/'Debian-qtox-v2611.02-x86-64.Appimage'
            image.write_bytes(b'\x7fELF' + b'\x00'*100)
            with self.assertRaises(ValueError): channels.validate_package(image, image.name, 'linux-appimage')
            image.write_bytes(b'\x7fELF' + b'\x00'*4 + b'AI\x02')
            channels.validate_package(image, image.name, 'linux-appimage')

    def test_descriptor_rejects_mixed_builds_or_wrong_evidence(self):
        original = descriptor()
        self.assertEqual(channels.validate_descriptor(original)['build'], '20261102000001')
        for change in ['hash', 'size', 'directory', 'channel', 'build']:
            data = copy.deepcopy(original)
            if change == 'hash': data['payload']['releases'][0]['platforms']['windows']['fullHash'] = 'c'*64
            if change == 'size': data['evidence']['windows']['size'] = 11
            if change == 'directory': data['evidence']['windows']['key'] = 'old/package'
            if change == 'channel': data['payload']['channel'] = 'stable'
            if change == 'build': data['payload']['build'] = 'invalid'
            with self.assertRaises(ValueError): channels.validate_descriptor(data)

    def test_beta_publication_never_writes_stable_keys_or_uploads_packages(self):
        data = descriptor()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)/'descriptor.json'
            path.write_text(json.dumps(data), encoding='utf-8')
            response = type('Reply', (), {'content': b'signed'})()
            with patch.object(sys, 'argv', ['channel_release.py', '--admin-config', 'secret', 'publish-beta',
                                           '--descriptor', str(path), '--campaign', 'campaign']), \
                 patch.object(channels, 'storage', return_value=object()), \
                 patch.object(channels, 'verify_head') as head, \
                 patch.object(channels, 'admin', return_value=response) as admin, \
                 patch.object(channels, 'signed', return_value=b'{}'), \
                 patch.object(channels, 'verified', return_value=data['payload']), \
                 patch.object(channels, 'put_small') as put:
                channels.main()
                self.assertEqual(head.call_count, 3)
                self.assertFalse(put.called)
                self.assertEqual(admin.call_count, 2)

    def test_stable_commits_manifest_last_without_reuploading_packages(self):
        data = descriptor()
        s3 = FakeStorage()
        reads = {'manifest.json': {'latest': '2610.31'}, 'update-baseline.json': None, 'release-index.json': None}
        writes = []
        with tempfile.TemporaryDirectory() as directory, \
             patch.object(channels, 'BUILD', Path(directory)), \
             patch.object(channels, 'read_json', side_effect=lambda _, key: reads.get(key)), \
             patch.object(channels, 'signed', side_effect=lambda payload: json.dumps(payload).encode()), \
             patch.object(channels, 'put_small', side_effect=lambda _, key, raw: writes.append((key, json.loads(raw)))), \
             patch.object(channels.requests, 'get') as public, \
             patch.object(channels, 'verified', return_value={'build': data['payload']['build']}):
            # 返回与即将提交的签名数据相同的正式清单。
            promoted = {**data['payload'], 'channel': 'stable'}
            public.return_value.status_code = 200
            public.return_value.content = json.dumps(promoted).encode()
            channels.publish_stable(s3, data['payload'])
        self.assertEqual([key for key, _ in writes], ['update-baseline.json', 'release-index.json', 'manifest-v2.json', 'manifest.json'])
        self.assertEqual(writes[-1][1]['latest'], '2611.02')
        self.assertEqual(writes[-1][1]['channel'], 'stable')
        self.assertEqual(writes[-1][1]['releases'], data['payload']['releases'])

    def test_stable_rejects_older_or_same_build(self):
        data = descriptor()
        for previous in [{'latest': '2611.03'}, {'latest': '2611.02', 'build': data['payload']['build']}]:
            with patch.object(channels, 'read_json', return_value=previous):
                with self.assertRaises(ValueError): channels.publish_stable(object(), data['payload'])

    def test_multiplatform_binary_and_diff_patch_descriptor(self):
        build = '20261204000001'
        version = '2612.04'
        base_hash = 'b'*64
        win_rt = {'libtoxcore.dll': 'd'*64, 'platforms/qwindows.dll': 'e'*64}
        deb_rt = {'lib/libtoxcore.so.2': 'd'*64, 'plugins/platforms/libqxcb.so': 'e'*64}

        win_prog = {
            'fullUrl': channels.release.PUBLIC_URL + f'/releases/builds/{build}/windows-program/qtox.exe',
            'fullHash': 'a'*64, 'fullSize': 100, 'installMode': 'replace',
            'artifactType': 'windows-program', 'updaterMin': '2611.02',
            'baseExeHashes': [base_hash], 'runtimeFiles': win_rt,
            'diffUrl': channels.release.PUBLIC_URL + f'/releases/builds/{build}/windows-program/qtox.patch',
            'diffHash': 'c'*64, 'diffSize': 12, 'diffBaseHash': base_hash,
        }
        x86_prog = {
            'fullUrl': channels.release.PUBLIC_URL + f'/releases/{version}/windows-x86/qtox-program.exe',
            'fullHash': '1'*64, 'fullSize': 90, 'installMode': 'replace',
            'artifactType': 'windows-x86-program', 'updaterMin': '2612.04',
            'baseExeHashes': [base_hash], 'runtimeFiles': win_rt,
        }
        deb_prog = {
            'fullUrl': channels.release.PUBLIC_URL + f'/releases/builds/{build}/linux-deb-program/qtox',
            'fullHash': '2'*64, 'fullSize': 110, 'installMode': 'replace',
            'artifactType': 'linux-deb-program', 'updaterMin': '2612.04',
            'baseExeHashes': [base_hash], 'runtimeFiles': deb_rt,
            'diffUrl': channels.release.PUBLIC_URL + f'/releases/builds/{build}/linux-deb-program/qtox.patch',
            'diffHash': '3'*64, 'diffSize': 15, 'diffBaseHash': base_hash,
        }
        data = {
            'payload': {
                'schema': 3, 'latest': version, 'build': build, 'channel': 'beta', 'binaryOnly': True,
                'published_at': '2026-12-04T00:00:00Z',
                'releases': [{'to': version, 'build': build, 'platforms': {
                    'windows': win_prog, 'windows-portable': copy.deepcopy(win_prog),
                    'windows-x86': x86_prog, 'windows-x86-portable': copy.deepcopy(x86_prog),
                    'linux-deb': deb_prog,
                }}]
            },
            'evidence': {
                'windows': {'key': f'releases/builds/{build}/windows-program/qtox.exe', 'size': 100, 'sha256': 'a'*64, 'md5': 'a'*32},
                'windows-diff': {'key': f'releases/builds/{build}/windows-program/qtox.patch', 'size': 12, 'sha256': 'c'*64, 'md5': 'c'*32},
                'windows-x86': {'key': f'releases/{version}/windows-x86/qtox-program.exe', 'size': 90, 'sha256': '1'*64, 'md5': '1'*32},
                'linux-deb': {'key': f'releases/builds/{build}/linux-deb-program/qtox', 'size': 110, 'sha256': '2'*64, 'md5': '2'*32},
                'linux-deb-diff': {'key': f'releases/builds/{build}/linux-deb-program/qtox.patch', 'size': 15, 'sha256': '3'*64, 'md5': '3'*32},
            }
        }
        channels.validate_descriptor(data)
        broken = copy.deepcopy(data)
        broken['payload']['releases'][0]['platforms']['linux-deb']['diffBaseHash'] = 'f'*64
        with self.assertRaises(ValueError): channels.validate_descriptor(broken)

if __name__ == '__main__': unittest.main()
