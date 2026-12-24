#!/usr/bin/env python3
"""补齐并校验 Windows 安装载荷的同架构 DLL 依赖闭包。"""

import argparse
import os
import shutil
import struct
import subprocess
from pathlib import Path


SYSTEM_DLLS = {
    'advapi32.dll', 'api-ms-win-core-synch-l1-2-0.dll', 'authz.dll', 'avicap32.dll',
    'avrt.dll', 'bcrypt.dll', 'comdlg32.dll', 'crypt32.dll', 'd3d9.dll', 'd3d11.dll', 'd3d12.dll',
    'dbghelp.dll', 'dnsapi.dll', 'dwmapi.dll', 'dwrite.dll', 'dxgi.dll', 'gdi32.dll',
    'imm32.dll', 'iphlpapi.dll', 'kernel32.dll', 'mpr.dll', 'msvcrt.dll', 'ncrypt.dll', 'netapi32.dll', 'ole32.dll',
    'oleaut32.dll', 'secur32.dll', 'setupapi.dll', 'shell32.dll', 'shlwapi.dll', 'user32.dll',
    'userenv.dll', 'uxtheme.dll', 'version.dll', 'winhttp.dll', 'winmm.dll', 'ws2_32.dll',
}


def pe_machine(path):
    with Path(path).open('rb') as stream:
        header = stream.read(4096)
    if len(header) < 64 or header[:2] != b'MZ':
        raise ValueError(f'不是 Windows PE 文件：{path}')
    offset = struct.unpack_from('<I', header, 0x3C)[0]
    if offset + 6 > len(header) or header[offset:offset + 4] != b'PE\0\0':
        raise ValueError(f'Windows PE 头无效：{path}')
    return struct.unpack_from('<H', header, offset + 4)[0]


def imported_dlls(path, objdump, runner=subprocess.run):
    result = runner([str(objdump), '-p', str(path)], check=True, capture_output=True, text=True)
    return [line.partition('DLL Name:')[2].strip() for line in result.stdout.splitlines()
            if 'DLL Name:' in line]


def runtime_files(directory):
    return {path.name.casefold(): path for path in Path(directory).rglob('*') if path.is_file()}


def is_system_dll(name):
    if name in SYSTEM_DLLS or name.startswith('api-ms-win-') or name.startswith('ext-ms-win-'):
        return True
    windir = Path(os.environ.get('WINDIR', 'C:/Windows'))
    return any((windir / directory / name).is_file() for directory in ('System32', 'SysWOW64'))


def resolve_runtime(runtime, search_directories, objdump, runner=subprocess.run):
    """复制缺少的非系统 DLL，并拒绝缺失或混入异架构的运行库。"""
    runtime = Path(runtime).resolve()
    app = runtime / 'qtox.exe'
    if not app.is_file():
        raise ValueError(f'运行目录缺少 qtox.exe：{runtime}')
    architecture = pe_machine(app)
    available = runtime_files(runtime)
    sources = {}
    for directory in search_directories:
        sources.update(runtime_files(directory))

    queue = list(available.values())
    scanned = set()
    copied = []
    while queue:
        path = queue.pop()
        if path in scanned:
            continue
        scanned.add(path)
        try:
            if pe_machine(path) != architecture:
                raise ValueError(f'运行目录混入不同位数文件：{path.name}')
        except ValueError as error:
            if path.suffix.casefold() in {'.exe', '.dll'}:
                raise error
            continue
        for dependency in imported_dlls(path, objdump, runner):
            name = dependency.casefold()
            if name in available:
                continue
            if is_system_dll(name):
                continue
            source = sources.get(name)
            if source is None:
                raise ValueError(f'运行载荷缺少依赖 {dependency}（由 {path.name} 引用）')
            if pe_machine(source) != architecture:
                raise ValueError(f'依赖 {dependency} 与 qtox.exe 位数不一致')
            target = runtime / source.name
            shutil.copy2(source, target)
            available[name] = target
            queue.append(target)
            copied.append(target)
    return copied


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', required=True, help='待打包的 bin 目录')
    parser.add_argument('--search-dir', action='append', required=True,
                        help='可复制运行库的同架构目录，可重复传入')
    parser.add_argument('--objdump', required=True, help='同架构 objdump.exe')
    args = parser.parse_args()
    copied = resolve_runtime(args.runtime, args.search_dir, args.objdump)
    print(f'Windows 运行库闭包校验通过，补齐 {len(copied)} 个 DLL。')
    for path in copied:
        print(path.name)


if __name__ == '__main__':
    main()
