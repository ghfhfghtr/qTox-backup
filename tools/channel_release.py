#!/usr/bin/env python3
"""双更新通道发布：不可变三包、内测轮次、同包转正式、零整包回读。"""
import argparse
import base64
import copy
import hashlib
import json
import os
import re
import shutil
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
import requests
import release
import update_artifact

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / '_build-release' / 'channels'
BUCKET = 'tox'

def config():
    return json.loads((ROOT / 'tools/release_config.json').read_text(encoding='utf-8-sig'))

def signing_environment():
    return dict(os.environ, PYTHONUTF8='1', PYTHONIOENCODING='utf-8')

def verify_public_key(cfg):
    from cryptography.hazmat.primitives import serialization
    raw = Path(cfg['signing_pub']).read_bytes()
    try: key = serialization.load_pem_public_key(raw)
    except ValueError: key = serialization.load_der_public_key(raw)
    der = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    source = (ROOT/'src/net/update_public_key.h').read_text(encoding='utf-8-sig')
    literals = source.split('kQtoxUpdatePublicKeyDerBase64', 1)[1].split(';', 1)[0]
    embedded = base64.b64decode(''.join(re.findall(r'"([A-Za-z0-9+/=]+)"', literals)))
    if der != embedded: raise RuntimeError('发布公钥与客户端内置公钥不一致，禁止发布')

def signed(payload):
    cfg = config()
    verify_public_key(cfg)
    BUILD.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        source, target = Path(tmp)/'payload.json', Path(tmp)/'manifest.json'
        source.write_text(json.dumps(payload, ensure_ascii=False), encoding='utf-8')
        cmd = [sys.executable, str(ROOT/'tools/make_manifest.py'), 'build', '--key', cfg['signing_key'],
               '--pub', cfg['signing_pub'], '--payload', str(source), '--out', str(target)]
        if cfg.get('signing_passphrase_file'): cmd += ['--passphrase-file', cfg['signing_passphrase_file']]
        result = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', env=signing_environment())
        if result.returncode: raise RuntimeError('签名或本地验签失败，禁止发布')
        return target.read_bytes()

def verified(envelope):
    BUILD.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        path = Path(tmp)/'manifest.json'
        path.write_bytes(envelope)
        result = subprocess.run([sys.executable, str(ROOT/'tools/make_manifest.py'), 'verify',
            '--pub', config()['signing_pub'], '--manifest', str(path)], capture_output=True, env=signing_environment())
        if result.returncode: raise RuntimeError('远端清单验签失败')
    return json.loads(base64.b64decode(json.loads(envelope)['payload']))

def storage():
    release.load_config()
    return release.get_s3()

def read_json(s3, key):
    try:
        raw = s3.get_object(Bucket=BUCKET, Key=key)['Body'].read(1048576)
    except s3.exceptions.ClientError as error:
        if error.response['Error']['Code'] in ['NoSuchKey', '404']: return None
        raise
    data = json.loads(raw)
    return verified(raw) if 'signature' in data else data

def put_small(s3, key, raw):
    s3.put_object(Bucket=BUCKET, Key=key, Body=raw, ContentType='application/json', CacheControl='no-store, max-age=0')
    if s3.get_object(Bucket=BUCKET, Key=key)['Body'].read(1048576) != raw:
        raise RuntimeError('线上清单回读不一致：' + key)

def package_info(path):
    sha, md5 = hashlib.sha256(), hashlib.md5()
    with open(path, 'rb') as stream:
        for chunk in iter(lambda: stream.read(1024*1024), b''):
            sha.update(chunk); md5.update(chunk)
    return {'sha256': sha.hexdigest(), 'md5': md5.hexdigest(), 'size': Path(path).stat().st_size}

def validate_package(path, expected_name, platform):
    path = Path(path)
    if path.name != expected_name: raise ValueError('安装包名称必须为：' + expected_name)
    with path.open('rb') as stream: header = stream.read(2*1024*1024)
    if platform == 'windows':
        update_artifact.validate_windows_installer(path)
        if package_payload_machine(path) != 0x8664:
            raise ValueError('64 位 Windows 包内的 qtox.exe 不是 AMD64')
        valid = True
    elif platform == 'windows-x86':
        update_artifact.validate_windows_installer(path)
        if package_payload_machine(path) != 0x014c:
            raise ValueError('32 位 Windows 包内的 qtox.exe 不是 I386')
        valid = True
    elif platform == 'linux-deb': valid = header.startswith(b'!<arch>\n')
    else: valid = header.startswith(b'\x7fELF') and header[8:10] == b'AI' and header[10:11] in [b'\x01', b'\x02']
    if not valid: raise ValueError('不是该平台的完整安装包，禁止用裸程序冒充：' + path.name)


def package_payload_machine(path):
    """读取 NSIS 中真正的 bin/qtox.exe 架构，不根据 32 位 NSIS 外壳猜测。"""
    sevenZip = Path(os.environ.get('QTOX_7ZIP', r'C:\Program Files\7-Zip\7z.exe'))
    if not sevenZip.is_file():
        raise RuntimeError('缺少 7-Zip，无法核验 Windows 安装包中的 qtox.exe 架构')
    BUILD.mkdir(parents=True, exist_ok=True)
    directory = Path(tempfile.mkdtemp(prefix='inspect-package-', dir=BUILD))
    try:
        result = subprocess.run([str(sevenZip), 'e', '-y', '-o' + str(directory), str(path), 'bin/qtox.exe'],
                                capture_output=True, text=True, encoding='utf-8', errors='replace')
        payload = directory/'qtox.exe'
        if result.returncode or not payload.is_file():
            raise ValueError('无法从 NSIS 包读取 bin/qtox.exe，拒绝发布')
        return update_artifact.pe_machine(payload)
    finally:
        shutil.rmtree(directory, ignore_errors=True)

def verify_head(s3, key, info):
    head = s3.head_object(Bucket=BUCKET, Key=key)
    if head['ContentLength'] != info['size'] or head['ETag'].strip('"').lower() != info['md5']:
        raise RuntimeError('远端大小或单段 ETag 不匹配，禁止发布：' + key)
    # SHA-256 来自本地已与远端单段 ETag 核对一致的产物，不冒称服务端实算。
    public = requests.head(release.PUBLIC_URL + '/' + key, timeout=30, allow_redirects=False)
    if public.status_code != 200 or int(public.headers.get('Content-Length', '-1')) != info['size']:
        raise RuntimeError('公网链接不可用或大小不匹配：' + key)

def _validate_runtime_files_map(runtime_map, platform):
    for name, digest in runtime_map.items():
        if (not name or name.startswith('/') or '\\' in name or ':' in name
                or any(part in ['', '.', '..'] for part in name.split('/'))
                or not re.fullmatch('[a-f0-9]{64}', digest)):
            raise ValueError('运行库清单包含非法路径或校验值')
    if platform == 'linux-deb':
        if not any(name.startswith('lib/libtoxcore.so') for name in runtime_map):
            raise ValueError('Debian 运行库凭证缺少 libtoxcore 核心库')
        if 'plugins/platforms/libqxcb.so' not in runtime_map:
            raise ValueError('Debian 运行库凭证缺少 Qt XCB 平台插件')
    else:
        lowered = {name.lower() for name in runtime_map}
        if not {'libtoxcore.dll', 'platforms/qwindows.dll'}.issubset(lowered):
            raise ValueError('运行库凭证缺少核心库或 Qt 平台插件')


def _validate_program_entry(program, platform, build, version):
    expected_types = {
        'windows': 'windows-program',
        'windows-x86': 'windows-x86-program',
        'linux-deb': 'linux-deb-program',
    }
    if (program.get('artifactType') != expected_types[platform]
            or program.get('installMode') != 'replace'
            or not program.get('runtimeFiles')
            or not program.get('baseExeHashes')):
        raise ValueError('单文件更新缺少兼容性凭证：' + platform)
    if any(not re.fullmatch('[a-f0-9]{64}', h) for h in program['baseExeHashes']):
        raise ValueError('单文件基础程序校验值不合法')
    _validate_runtime_files_map(program['runtimeFiles'], platform)
    if 'diffUrl' in program:
        if (not program['diffUrl'].startswith(release.PUBLIC_URL + '/')
                or not re.fullmatch('[a-f0-9]{64}', program.get('diffHash', ''))
                or not re.fullmatch('[a-f0-9]{64}', program.get('diffBaseHash', ''))
                or program['diffBaseHash'] not in program['baseExeHashes']):
            raise ValueError('增量补丁与基准程序凭证不一致：' + platform)


def validate_descriptor(descriptor):
    payload, evidence = descriptor['payload'], descriptor['evidence']
    build, version = payload['build'], payload['latest']
    if not (build.isdigit() and 10 <= len(build) <= 14): raise ValueError('构建编号格式错误')
    datetime.strptime('20' + version, '%Y%m.%d')
    entry = payload['releases'][0]
    if payload['channel'] != 'beta' or entry['build'] != build or entry['to'] != version:
        raise ValueError('构建描述的版本、编号或通道不一致')
    if payload.get('binaryOnly'):
        if payload.get('schema') != 3:
            raise ValueError('单文件更新缺少 schema=3 声明')
        base_evidence = [k for k in evidence if not k.endswith('-diff')]
        allowed_bin = {'windows', 'windows-x86', 'linux-deb'}
        if not base_evidence or not set(base_evidence).issubset(allowed_bin):
            raise ValueError('单文件构建只能包含已明确核对的目标平台')
        expected_platforms = set()
        for plat in base_evidence:
            expected_platforms.add(plat)
            if plat == 'windows':
                expected_platforms.add('windows-portable')
            elif plat == 'windows-x86':
                expected_platforms.add('windows-x86-portable')
        if set(entry['platforms']) != expected_platforms:
            raise ValueError('单文件构建平台映射与证据不一致')
        diff_keys = {k for k in evidence if k.endswith('-diff')}
        expected_diffs = set()
        for platform in base_evidence:
            info, program = evidence[platform], entry['platforms'][platform]
            expectedPrefix = (f'releases/{version}/windows-x86/' if platform == 'windows-x86'
                              else f'releases/builds/{build}/')
            if not info['key'].startswith(expectedPrefix):
                raise ValueError('软件包路径不符合该平台发布规则')
            if (program['fullUrl'] != release.PUBLIC_URL + '/' + info['key'] or program['fullHash'] != info['sha256']
                    or program['fullSize'] != info['size'] or program['installMode'] != 'replace'):
                raise ValueError('软件包与核验证据不一致：' + platform)
            if not re.fullmatch('[a-f0-9]{64}', info['sha256']) or not re.fullmatch('[a-f0-9]{32}', info['md5']):
                raise ValueError('缺少有效的产物哈希')
            _validate_program_entry(program, platform, build, version)
            if platform == 'windows' and entry['platforms']['windows-portable'] != program:
                raise ValueError('Windows 两种安装布局必须使用同一份兼容性记录')
            if platform == 'windows-x86' and entry['platforms']['windows-x86-portable'] != program:
                raise ValueError('Windows x86 两种安装布局必须使用同一份兼容性记录')
            if 'diffUrl' in program:
                diff_key = platform + '-diff'
                if diff_key not in evidence:
                    raise ValueError('增量补丁缺少发布核验证据：' + platform)
                dinfo = evidence[diff_key]
                if (program['diffUrl'] != release.PUBLIC_URL + '/' + dinfo['key']
                        or program['diffHash'] != dinfo['sha256']
                        or program.get('diffSize') != dinfo['size']
                        or not dinfo['key'].startswith(expectedPrefix)):
                    raise ValueError('增量补丁与核验证据不一致：' + platform)
                expected_diffs.add(diff_key)
        if diff_keys != expected_diffs:
            raise ValueError('存在多余或未关联的增量补丁凭证')
        return payload
    required = ['windows', 'linux-deb', 'linux-appimage']
    optional = ['windows-x86'] if 'windows-x86' in entry['platforms'] else []
    expectedEvidence = set(required + optional)
    if set(evidence) != expectedEvidence:
        raise ValueError('发布凭证与平台包不一致')
    for platform in required + optional:
        info, package = evidence[platform], entry['platforms'][platform]
        expectedPrefix = (f'releases/{version}/windows-x86/' if platform == 'windows-x86'
                          else f'releases/builds/{build}/')
        if not info['key'].startswith(expectedPrefix):
            raise ValueError('软件包路径不符合该平台发布规则')
        if (package['fullUrl'] != release.PUBLIC_URL + '/' + info['key'] or package['fullHash'] != info['sha256']
            or package['fullSize'] != info['size']
            or package['installMode'] != 'package'):
            raise ValueError('软件包与核验证据不一致：' + platform)
        if not re.fullmatch('[a-f0-9]{64}', info['sha256']) or not re.fullmatch('[a-f0-9]{32}', info['md5']):
            raise ValueError('缺少有效的产物哈希')
    if 'windows-x86' in entry['platforms']:
        x86 = entry['platforms']['windows-x86']
        if x86.get('installMode') != 'package':
            raise ValueError('32 位 Windows 只能发布完整 NSIS 安装包')
        if 'windows-x86-portable' in entry['platforms']:
            raise ValueError('未实现 x86 绿色版在线更新，禁止伪造兼容键')
    return payload

def allocate_build():
    BUILD.mkdir(parents=True, exist_ok=True)
    lock = BUILD/'build-sequence.lock'
    descriptor = None
    for attempt in range(100):
        try: descriptor = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY); break
        except FileExistsError: time.sleep(.05)
    if descriptor is None: raise RuntimeError('构建编号分配被占用，请检查正在运行的打包任务')
    try:
        sequence = BUILD/'build-sequence.txt'
        previous = int(sequence.read_text()) if sequence.exists() else 0
        build = str(max(previous + 1, int(datetime.now(timezone.utc).strftime('%Y%m%d%H%M%S'))))
        sequence.write_text(build, encoding='ascii')
        return build
    finally:
        os.close(descriptor); lock.unlink()

def admin(args, path, method='GET', body=None):
    credentials = json.loads(Path(args.admin_config).read_text(encoding='utf-8-sig'))
    base = credentials['service_url'].rstrip('/')
    if not base.startswith('https://'): raise ValueError('管理接口必须使用 HTTPS')
    response = requests.request(method, base + path, headers={'Authorization': 'Bearer ' + credentials['admin_token']},
                                json=body, timeout=30, allow_redirects=False)
    if response.status_code >= 300: raise RuntimeError('内测管理接口失败，HTTP ' + str(response.status_code))
    return response

def publish_stable(s3, payload):
    previous = read_json(s3, 'manifest-v2.json') or read_json(s3, 'manifest.json')
    if payload.get('binaryOnly'):
        foundation = read_json(s3, 'manifest.json')
        if not foundation or tuple(map(int, foundation['latest'].split('.'))) < (2611, 2):
            raise ValueError('必须先正式发布支持新协议的完整基础版，旧客户端才能安全升级')
    if previous:
        old = tuple(map(int, previous['latest'].split('.')))
        new = tuple(map(int, payload['latest'].split('.')))
        if old > new or (old == new and int(previous.get('build', '0')) >= int(payload['build'])):
            raise ValueError('正式通道不能回退版本或重复发布旧构建')
    payload = {**payload, 'channel': 'stable'}
    platforms = payload['releases'][0]['platforms']
    baseline = read_json(s3, 'update-baseline.json') or {'schema': 2, 'versions': {}}
    baseline['latest_version'], baseline['latest_build'] = payload['latest'], payload['build']
    record = {'build': payload['build'], 'platforms': platforms, 'published_at': payload['published_at']}
    record['binary_only'] = bool(payload.get('binaryOnly'))
    if not payload.get('binaryOnly'):
        baseline['latest_full_version'], baseline['latest_full_build'] = payload['latest'], payload['build']
    baseline.setdefault('versions', {})[payload['latest']] = record
    baseline.setdefault('builds', {})[payload['build']] = record
    index = read_json(s3, 'release-index.json') or {'schema': 2, 'releases': []}
    previous_releases = []
    seen_prev = {(payload['latest'], payload['build'])}
    for prev in reversed(index.get('releases', [])):
        if prev.get('binary_only') or prev.get('binaryOnly'):
            continue
        ver = prev.get('version') or prev.get('to')
        bld = prev.get('build', '')
        if not ver or (ver, bld) in seen_prev:
            continue
        plats = {}
        for pname, pinfo in (prev.get('platforms') or {}).items():
            if not isinstance(pinfo, dict) or str(pinfo.get('artifactType', '')).endswith('-program'):
                continue
            mode = pinfo.get('installMode')
            url = pinfo.get('fullUrl', '')
            digest = pinfo.get('fullHash', '')
            if mode in ('package', 'replace') and url.startswith('https://') and digest:
                item = {'fullUrl': url, 'fullHash': digest, 'installMode': mode}
                if 'fullSize' in pinfo:
                    item['fullSize'] = pinfo['fullSize']
                if pinfo.get('updaterMin'):
                    item['updaterMin'] = pinfo['updaterMin']
                plats[pname] = item
        if not plats:
            continue
        seen_prev.add((ver, bld))
        previous_releases.append({
            'version': ver,
            'build': bld,
            'published_at': prev.get('published_at', ''),
            'platforms': plats,
        })
        if len(previous_releases) >= 5:
            break
    manifest_payload = dict(payload)
    if previous_releases:
        manifest_payload['previousReleases'] = previous_releases
    manifest = signed(manifest_payload)
    index.setdefault('releases', []).append({'version': payload['latest'], **record})
    # 先归档小型入口；根 manifest 最后提交。失败时保留所有软件包及原入口备份。
    archive = BUILD/('before-stable-' + payload['build'])
    archive.mkdir(parents=True, exist_ok=True)
    for key in ['manifest-v2.json', 'manifest.json', 'update-baseline.json', 'release-index.json']:
        try: (archive/key).write_bytes(s3.get_object(Bucket=BUCKET, Key=key)['Body'].read(1048576))
        except s3.exceptions.ClientError as error:
            if error.response['Error']['Code'] not in ['404', 'NoSuchKey']: raise
    put_small(s3, 'update-baseline.json', signed(baseline))
    put_small(s3, 'release-index.json', signed(index))
    put_small(s3, 'manifest-v2.json', manifest)
    if not payload.get('binaryOnly'): put_small(s3, 'manifest.json', manifest)
    for suffix in ['', '?build=' + payload['build']]:
        key = 'manifest-v2.json' if payload.get('binaryOnly') else 'manifest.json'
        remote = requests.get(release.PUBLIC_URL + '/' + key + suffix, timeout=30)
        if remote.status_code != 200 or remote.content != manifest or verified(remote.content)['build'] != payload['build']:
            raise RuntimeError('公网正式入口尚未更新，禁止报告部署完成；稍后使用verify-stable复核，不要重复上传')

def verify_stable(descriptor):
    payload = validate_descriptor(descriptor)
    s3 = storage()
    for info in descriptor['evidence'].values(): verify_head(s3, info['key'], info)
    snapshots = {}
    for key in ['manifest-v2.json', 'manifest.json', 'update-baseline.json', 'release-index.json']:
        response = requests.get(release.PUBLIC_URL + '/' + key, timeout=30)
        response.raise_for_status()
        snapshots[key] = verified(response.content)
    actual = snapshots['manifest-v2.json']
    if not payload.get('binaryOnly') and snapshots['manifest.json'] != actual:
        raise RuntimeError('完整包的新旧入口不一致')
    if payload.get('binaryOnly'):
        legacy = snapshots['manifest.json']
        packages = legacy.get('releases', [{}])[0].get('platforms', {})
        if (legacy.get('binaryOnly') or legacy.get('channel', 'stable') != 'stable'
                or any(packages.get(name, {}).get('installMode') != 'package'
                       for name in ['windows', 'linux-deb', 'linux-appimage'])):
            raise RuntimeError('旧客户端入口未保留完整基础安装包，禁止报告发布完成')
    if actual['latest'] != payload['latest'] or actual.get('build') != payload['build'] or actual.get('channel') != 'stable':
        raise RuntimeError('正式清单尚未指向本构建')
    expected = payload['releases'][0]['platforms']
    if actual['releases'][0]['platforms'] != expected: raise RuntimeError('正式清单包记录不一致')
    baseline = snapshots['update-baseline.json']
    index = snapshots['release-index.json']
    if baseline.get('latest_build') != payload['build'] or baseline.get('builds', {}).get(payload['build'], {}).get('platforms') != expected:
        raise RuntimeError('正式基线尚未同步')
    if not any(r.get('build') == payload['build'] and r.get('platforms') == expected for r in index.get('releases', [])):
        raise RuntimeError('正式索引尚未同步')
    print('正式清单、索引、基线、公网三包HEAD及签名核验通过；未下载三包。')

def upload_artifact(s3, source, key, info, existing_only=False):
    try:
        s3.head_object(Bucket=BUCKET, Key=key)
    except s3.exceptions.ClientError as error:
        if error.response['Error']['Code'] not in ['404', 'NoSuchKey']: raise
        if existing_only: raise ValueError('线上缺少指定软件包，核验模式不会自动上传：' + key)
        with open(source, 'rb') as stream:
            s3.put_object(Bucket=BUCKET, Key=key, Body=stream,
                ContentMD5=base64.b64encode(bytes.fromhex(info['md5'])).decode(),
                Metadata={'sha256': info['sha256']}, CacheControl='public, max-age=31536000, immutable')
    verify_head(s3, key, info)


def _prepare_single_platform_binary(platform, source, runtime, identity_path, base_runtimes,
                                    patch_path, args, s3):
    identity = json.loads(Path(identity_path).read_text(encoding='utf-8-sig'))
    if identity['version'] != args.version or identity['build'] != args.build:
        raise ValueError(f'{platform} 构建身份与发布编号不一致')
    source = Path(source)
    runtime_root = Path(runtime)
    if platform == 'linux-deb':
        update_artifact.validate_linux_program(source)
        runtime_bin = runtime_root/'app/qtox.orig'
        key = f'releases/builds/{args.build}/linux-deb-program/qtox'
        patch_key = f'releases/builds/{args.build}/linux-deb-program/qtox.patch'
        artifact_type = 'linux-deb-program'
        updater_min = '2612.04'
        plat_keys = ['linux-deb']
    elif platform == 'windows-x86':
        update_artifact.validate_windows_program(source, 0x14c)
        runtime_bin = runtime_root/'qtox.exe'
        key = f'releases/{args.version}/windows-x86/qtox-program.exe'
        patch_key = f'releases/{args.version}/windows-x86/qtox-program.patch'
        artifact_type = 'windows-x86-program'
        updater_min = '2612.04'
        plat_keys = ['windows-x86', 'windows-x86-portable']
    else:
        update_artifact.validate_windows_program(source, 0x8664)
        runtime_bin = runtime_root/'qtox.exe'
        key = f'releases/builds/{args.build}/windows-program/qtox.exe'
        patch_key = f'releases/builds/{args.build}/windows-program/qtox.patch'
        artifact_type = 'windows-program'
        updater_min = '2611.02'
        plat_keys = ['windows', 'windows-portable']
    if identity.get('exeHash') != update_artifact.sha256(source):
        raise ValueError(f'{platform} 请先捕获本次运行目录身份，构建编号必须绑定实际程序哈希')
    if update_artifact.sha256(runtime_bin) != update_artifact.sha256(source):
        raise ValueError(f'{platform} 新运行目录中的程序与待上传程序不一致')
    bases, files = [], None
    for directory in base_runtimes:
        files = update_artifact.verify_compatible_runtime(directory, runtime, platform)
        base_bin = Path(directory)/('app/qtox.orig' if platform == 'linux-deb' else 'qtox.exe')
        if platform == 'linux-deb':
            update_artifact.validate_linux_program(base_bin)
        else:
            update_artifact.validate_windows_program(base_bin, 0x14c if platform == 'windows-x86' else 0x8664)
        bases.append(update_artifact.sha256(base_bin))
    if files != identity.get('runtimeFiles'):
        raise ValueError(f'{platform} 运行目录在身份记录后发生变化，请重新检查')
    info = package_info(source)
    upload_artifact(s3, source, key, info, args.existing_only)
    program = {'fullUrl': release.PUBLIC_URL + '/' + key, 'fullHash': info['sha256'],
               'fullSize': info['size'], 'installMode': 'replace', 'artifactType': artifact_type,
               'updaterMin': updater_min, 'baseExeHashes': sorted(set(bases)), 'runtimeFiles': files}
    ev = {platform: {'key': key, **info}}
    if patch_path:
        if len(bases) != 1:
            raise ValueError(f'{platform} 指定增量补丁时只能对应唯一的基准程序版本')
        patch_file = Path(patch_path)
        pinfo = package_info(patch_file)
        upload_artifact(s3, patch_file, patch_key, pinfo, args.existing_only)
        program.update(diffUrl=release.PUBLIC_URL + '/' + patch_key, diffHash=pinfo['sha256'],
                       diffSize=pinfo['size'], diffBaseHash=bases[0])
        ev[platform + '-diff'] = {'key': patch_key, **pinfo}
    return plat_keys, program, ev


def prepare_binary(args):
    specs = []
    if args.exe or args.runtime or args.identity or args.base_runtime:
        if not (args.exe and args.runtime and args.identity and args.base_runtime):
            raise ValueError('Windows 64 位单文件参数不完整（需要 --exe/--runtime/--identity/--base-runtime）')
        specs.append(('windows', args.exe, args.runtime, args.identity, args.base_runtime, args.patch))
    if getattr(args, 'x86_exe', None) or getattr(args, 'x86_runtime', None) or getattr(args, 'x86_identity', None) or getattr(args, 'x86_base_runtime', None):
        if not (args.x86_exe and args.x86_runtime and args.x86_identity and args.x86_base_runtime):
            raise ValueError('Windows 32 位单文件参数不完整')
        specs.append(('windows-x86', args.x86_exe, args.x86_runtime, args.x86_identity, args.x86_base_runtime, args.x86_patch))
    if getattr(args, 'deb_bin', None) or getattr(args, 'deb_runtime', None) or getattr(args, 'deb_identity', None) or getattr(args, 'deb_base_runtime', None):
        if not (args.deb_bin and args.deb_runtime and args.deb_identity and args.deb_base_runtime):
            raise ValueError('Debian 单文件参数不完整')
        specs.append(('linux-deb', args.deb_bin, args.deb_runtime, args.deb_identity, args.deb_base_runtime, args.deb_patch))
    if not specs:
        raise ValueError('请至少提供一组单文件发布产物（Windows 64 / Windows 32 / Debian）')
    s3 = storage()
    platforms, evidence = {}, {}
    for spec in specs:
        plat_keys, program, ev = _prepare_single_platform_binary(*spec, args, s3)
        for pkey in plat_keys:
            platforms[pkey] = program if pkey == plat_keys[0] else copy.deepcopy(program)
        evidence.update(ev)
    payload = {'schema': 3, 'latest': args.version, 'build': args.build, 'channel': 'beta',
               'binaryOnly': True, 'published_at': datetime.now(timezone.utc).isoformat(),
               'releases': [{'to': args.version, 'build': args.build, 'platforms': platforms}]}
    descriptor = {'payload': payload, 'evidence': evidence}
    validate_descriptor(descriptor)
    output = Path(args.out)
    if output.exists():
        previous = json.loads(output.read_text(encoding='utf-8-sig'))
        validate_descriptor(previous)
        if (previous['evidence'] != descriptor['evidence']
                or previous['payload']['releases'] != payload['releases']):
            raise ValueError('已有构建内容不同，请分配新构建编号')
        descriptor = previous
    output.write_text(json.dumps(descriptor, ensure_ascii=False, indent=2), encoding='utf-8')
    print('单文件已核验，尚未发布到任何通道：', output)


def prepare(args):
    if len(args.identity) < 2: raise ValueError('必须提供 Windows 与 Debian 两份实际构建身份文件')
    for path in args.identity:
        identity = json.loads(Path(path).read_text(encoding='utf-8-sig'))
        if identity['version'] != args.version or identity['build'] != args.build:
            raise ValueError('构建身份与发布版本/编号不一致，禁止上传')
    s3 = storage()
    specs = [('windows', args.windows, f'Win-qtox-v{args.version}-64.exe'),
             ('linux-deb', args.deb, f'Debian-qtox-v{args.version}-x86-64.deb'),
             ('linux-appimage', args.appimage, f'Debian-qtox-v{args.version}-x86-64.Appimage')]
    if args.windows_x86:
        specs.append(('windows-x86', args.windows_x86, f'Win-qtox-v{args.version}-32.exe'))
    for platform, source, name in specs: validate_package(source, name, platform)
    platforms, evidence = {}, {}
    for platform, source, name in specs:
        info = package_info(source)
        key = (f'releases/{args.version}/windows-x86/{name}' if platform == 'windows-x86'
               else f'releases/builds/{args.build}/{platform}/{name}')
        upload_artifact(s3, source, key, info, args.existing_only)
        platforms[platform] = {'fullUrl': release.PUBLIC_URL + '/' + key, 'fullHash': info['sha256'],
                              'fullSize': info['size'], 'installMode': 'package', 'updaterMin': '2609.26'}
        evidence[platform] = {'key': key, **info}
    for legacy, modern in [('windows-portable', 'windows'), ('linux', 'linux-appimage')]:
        platforms[legacy] = {**platforms[modern], 'updaterMin': '2610.31'}
    payload = {'schema': 2, 'latest': args.version, 'build': args.build, 'channel': 'beta',
               'minSupported': '2608.31', 'published_at': datetime.now(timezone.utc).isoformat(),
               'releases': [{'to': args.version, 'build': args.build, 'platforms': platforms}]}
    descriptor = {'payload': payload, 'evidence': evidence}
    validate_descriptor(descriptor)
    output = Path(args.out)
    if output.exists():
        previous = json.loads(output.read_text(encoding='utf-8-sig'))
        old = validate_descriptor(previous)
        if (previous['evidence'] != evidence or old['latest'] != args.version or old['build'] != args.build
            or old['releases'][0]['platforms'] != platforms):
            raise ValueError('构建描述已存在且内容不同，不得覆盖；请重新分配构建编号')
        descriptor = previous
    output.write_text(json.dumps(descriptor, ensure_ascii=False, indent=2), encoding='utf-8')
    print('完整包已上传并以 HEAD 验证，未发布到任何通道：', output)
    for name in evidence:
        print(name, platforms[name]['fullUrl'], 'SHA256=' + platforms[name]['fullHash'])

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--admin-config', help='仓库外的内测管理凭据文件')
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('allocate-build')
    create = commands.add_parser('create-campaign')
    create.add_argument('--name', required=True); create.add_argument('--expires-at'); create.add_argument('--max-uses', type=int)
    create.add_argument('--out', required=True, help='内测码交付文件，请放仓库外保密目录')
    edit = commands.add_parser('campaign')
    edit.add_argument('id'); edit.add_argument('--active', choices=['yes', 'no']); edit.add_argument('--expires-at')
    edit.add_argument('--max-uses', type=int, help='调整累计安装名额，0表示不限')
    commands.add_parser('list-campaigns')
    stage = commands.add_parser('prepare')
    for option in ['version', 'build', 'windows', 'deb', 'appimage', 'out']: stage.add_argument('--'+option, required=True)
    stage.add_argument('--identity', action='append', required=True)
    stage.add_argument('--windows-x86', help='可选 32 位 NSIS 包；严格使用 Win-qtox-v<版本>-32.exe')
    stage.add_argument('--existing-only', action='store_true', help='只核验用户已上传的软件包，不自动上传')
    binary = commands.add_parser('prepare-binary')
    for option in ['version', 'build', 'out']: binary.add_argument('--'+option, required=True)
    for option in ['exe', 'runtime', 'identity', 'patch']: binary.add_argument('--'+option)
    binary.add_argument('--base-runtime', action='append')
    for option in ['x86-exe', 'x86-runtime', 'x86-identity', 'x86-patch']: binary.add_argument('--'+option)
    binary.add_argument('--x86-base-runtime', action='append')
    for option in ['deb-bin', 'deb-runtime', 'deb-identity', 'deb-patch']: binary.add_argument('--'+option)
    binary.add_argument('--deb-base-runtime', action='append')
    binary.add_argument('--existing-only', action='store_true')
    for name in ['publish-beta', 'publish-stable', 'promote', 'verify-stable']:
        cmd = commands.add_parser(name); cmd.add_argument('--descriptor', required=True)
        if name in ['publish-beta', 'promote']: cmd.add_argument('--campaign', required=True)
        if name == 'promote': cmd.add_argument('--accepted', action='store_true', help='确认本构建已验收合格')
    args = parser.parse_args()
    if args.command == 'allocate-build': print(allocate_build()); return
    if args.command == 'create-campaign':
        if Path(args.out).resolve().is_relative_to(ROOT): raise ValueError('内测码必须保存到源码仓库外的保密目录')
        if Path(args.out).exists(): raise ValueError('内测码交付文件已存在，请复用原轮次，或为新轮次指定另一个文件')
        result = admin(args, '/admin/campaigns', 'POST', {'name': args.name, 'expiresAt': args.expires_at, 'maxUses': args.max_uses}).json()
        Path(args.out).write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding='utf-8')
        print('内测轮次与8位码已保存：', args.out); return
    if args.command == 'list-campaigns': print(json.dumps(admin(args, '/admin/campaigns').json(), ensure_ascii=False, indent=2)); return
    if args.command == 'campaign':
        body = {}
        if args.active: body['active'] = args.active == 'yes'
        if args.expires_at: body['expiresAt'] = None if args.expires_at == 'none' else args.expires_at
        if args.max_uses is not None: body['maxUses'] = args.max_uses or None
        print(json.dumps(admin(args, '/admin/campaigns/' + args.id, 'PATCH', body).json(), ensure_ascii=False)); return
    if args.command == 'prepare': prepare(args); return
    if args.command == 'prepare-binary': prepare_binary(args); return
    descriptor = json.loads(Path(args.descriptor).read_text(encoding='utf-8-sig'))
    if args.command == 'verify-stable': verify_stable(descriptor); return
    payload = validate_descriptor(descriptor)
    s3 = storage()
    for info in descriptor['evidence'].values(): verify_head(s3, info['key'], info)
    if args.command == 'publish-beta':
        admin(args, '/admin/campaigns/' + args.campaign + '/manifest', 'PUT', json.loads(signed(payload)))
        actual = verified(admin(args, '/admin/campaigns/' + args.campaign + '/manifest').content)
        if actual != payload: raise RuntimeError('内测入口回读不一致')
        print('仅内测通道已更新，正式入口未改动'); return
    if args.command == 'promote':
        if not args.accepted: raise ValueError('必须明确确认本构建已验收合格')
        actual = verified(admin(args, '/admin/campaigns/' + args.campaign + '/manifest').content)
        if actual != payload: raise ValueError('待转正式的构建与线上内测构建不一致')
    publish_stable(s3, payload)
    for name in descriptor['evidence']:
        info = payload['releases'][0]['platforms'][name]
        print(name, info['fullUrl'], 'SHA256=' + info['fullHash'])

if __name__ == '__main__':
    try: main()
    except Exception as error:
        print('操作失败：' + str(error), file=sys.stderr); sys.exit(1)
