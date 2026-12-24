#!/usr/bin/env python3
"""正式维护／新功能工作区的统一检查入口；不执行编译、上传或发布。"""
import argparse
import json
from pathlib import Path
import subprocess
import sys

WINDOWS_BUILD_ROOT = Path('C:/qtox_Build')


WORKSPACES = {
    'stable': {'root': 'D:/tox/qTox-master/qTox-master', 'branch': 'stable', 'channel': 'stable'},
    'development': {'root': 'D:/tox/qTox-development', 'branch': 'development', 'channel': 'beta'},
    'android': {'root': 'D:/tox/qTox-android', 'branch': 'android', 'channel': 'android'},
}


def normalize(value):
    result = str(value).replace('\\', '/').rstrip('/').casefold()
    if result.startswith('/mnt/') and len(result) > 6 and result[6] == '/':
        result = result[5] + ':' + result[6:]
    return result


def validate_context(root, branch, purpose, channel=None):
    selected = next((name for name, item in WORKSPACES.items()
                     if normalize(item['root']) == normalize(root)), None)
    if selected is None:
        raise ValueError('当前目录不是指定的正式维护或新功能工作区，禁止继续修改或发布。')
    policy = WORKSPACES[selected]
    if branch != policy['branch']:
        raise ValueError('目录与分支不匹配，或处于游离提交状态。')
    if selected == 'android' and channel and channel != 'android':
        raise ValueError('安卓构建与发布尚未配置，禁止借用桌面缓存或更新通道。')
    if purpose == 'fix' and selected != 'stable':
        raise ValueError('正式修复必须在正式维护目录执行；开发中发现的问题使用 inspect/build。')
    if purpose == 'feature' and selected not in ('development', 'android'):
        raise ValueError('新功能必须在新功能开发目录执行。')
    if purpose == 'publish' and not channel:
        raise ValueError('发布检查必须明确指定 --channel stable 或 beta。')
    if channel and channel != policy['channel']:
        raise ValueError('工作区与发布通道不匹配；验收转正式须先按手册同步正式分支。')
    return selected, policy


def validate_cache(root, workspace, cache_path):
    cache = Path(cache_path)
    x86_build = Path(root) / '_build-x86' / 'client'
    migrated_stable = Path('C:/DevEnv/qTox/build/qtox')
    if (sys.platform == 'win32' and workspace == 'stable'
            and normalize(cache.parent.resolve()) == normalize(migrated_stable)):
        expected_build = str(migrated_stable)
        prefix = 'C:/DevEnv/qTox/deps'
    elif sys.platform == 'win32' and normalize(cache.parent.resolve()) == normalize(x86_build):
        # x86 是同一份工作区下唯一允许使用 E 盘的独立构建树。
        expected_build = str(x86_build)
        prefix = str(Path(root) / '_build-x86' / 'toxcore-install')
    else:
        expected_build = (str(WINDOWS_BUILD_ROOT / workspace / 'client') if sys.platform == 'win32'
                          else '/root/qtox_build-' + workspace)
        prefix = (str(WINDOWS_BUILD_ROOT / workspace / 'toxcore-install') if sys.platform == 'win32'
                  else '/root/qtox-workspaces/' + workspace + '/toxcore-install')
    if normalize(cache.parent.resolve()) != normalize(expected_build):
        raise ValueError('构建目录不属于当前工作区。')
    entries = {}
    for line in cache.read_text(encoding='utf-8-sig').splitlines():
        if line and not line.startswith(('#', '//')) and '=' in line:
            key, value = line.split('=', 1)
            entries[key.split(':', 1)[0]] = value
    if normalize(entries.get('CMAKE_HOME_DIRECTORY', '')) != normalize(root):
        raise ValueError('CMake 缓存指向另一份源码。')
    if workspace == 'android':
        if sys.platform != 'win32' or entries.get('ANDROID_ABI') != 'arm64-v8a' or entries.get('ANDROID_PLATFORM') != 'android-29':
            raise ValueError('安卓测试包必须使用独立 ARM64／Android 10 工具链。')
        sdk = str(WINDOWS_BUILD_ROOT / 'android/toolchain/sdk')
        if normalize(entries.get('ANDROID_SDK_ROOT', '')) != normalize(sdk):
            raise ValueError('安卓 SDK 不属于固定工具链目录。')
        ndk = entries.get('ANDROID_NDK_ROOT', entries.get('CMAKE_ANDROID_NDK', ''))
        if not normalize(ndk).startswith(normalize(sdk) + '/ndk/'):
            raise ValueError('安卓 NDK 不属于固定工具链目录。')
    if normalize(entries.get('QTOX_TOXCORE_PREFIX', '')) != normalize(prefix):
        raise ValueError('CMake 未使用本工作区独立通信库。')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--purpose', choices=['inspect', 'fix', 'feature', 'build', 'publish'], required=True)
    parser.add_argument('--channel', choices=['stable', 'beta', 'android'])
    parser.add_argument('--build-cache', help='配置后检查该 CMakeCache.txt 的源码和通信库归属')
    parser.add_argument('--require-clean', action='store_true')
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1]
    def git(*values):
        return subprocess.check_output(['git', '-C', str(source), *values], text=True, encoding='utf-8').strip()
    root = git('rev-parse', '--show-toplevel')
    if normalize(source.resolve()) != normalize(root):
        raise ValueError('检查脚本不属于当前源码根目录。')
    current = normalize(Path.cwd().resolve())
    if current != normalize(root) and not current.startswith(normalize(root) + '/'):
        raise ValueError('终端当前目录不在目标工作区；先切换到该目录再执行任务。')
    workspace, policy = validate_context(root, git('branch', '--show-current'), args.purpose, args.channel)
    if args.require_clean and git('status', '--porcelain'):
        raise ValueError('工作区尚有未提交修改，禁止作为正式打包基准。')
    if args.build_cache:
        validate_cache(root, workspace, args.build_cache)
    print(json.dumps({'result': 'PASS', 'workspace': workspace, **policy,
                      'commit': git('rev-parse', 'HEAD'), 'purpose': args.purpose}, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        print('工作区检查失败：' + str(error), file=sys.stderr)
        sys.exit(1)
