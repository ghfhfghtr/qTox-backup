"""更新产物校验：安装包与单文件程序分开处理，运行库不一致时禁止单文件发布。"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess


def sha256(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def validate_windows_program(path, expected_machine=0x8664):
    with Path(path).open('rb') as stream:
        header = stream.read(2 * 1024 * 1024)
    if len(header) < 64 or header[:2] != b'MZ' or is_nsis_installer(path):
        raise ValueError('单文件更新必须是主程序，不能是安装器或差分文件')
    offset = struct.unpack_from('<I', header, 60)[0]
    expected_magic = 0x20b if expected_machine == 0x8664 else 0x10b
    arch_label = '64 位' if expected_machine == 0x8664 else '32 位'
    if (offset + 94 > len(header) or header[offset:offset + 4] != b'PE\0\0'
            or struct.unpack_from('<H', header, offset + 4)[0] != expected_machine
            or struct.unpack_from('<H', header, offset + 22)[0] & 0x2000
            or struct.unpack_from('<H', header, offset + 24)[0] != expected_magic):
        raise ValueError(f'单文件更新必须是有效的 Windows {arch_label}程序')


def validate_linux_program(path):
    with Path(path).open('rb') as stream:
        header = stream.read(64)
    if len(header) < 64 or header[:4] != b'\x7fELF':
        raise ValueError('Linux 单文件更新必须是有效的 ELF 主程序')
    if header[8:11] == b'AI\x02':
        raise ValueError('Linux 单文件更新不能是 AppImage 整包')
    if header[4] != 2 or header[5] != 1:
        raise ValueError('Linux 单文件更新必须是 64 位小端 ELF 程序')
    e_type, e_machine = struct.unpack_from('<HH', header, 16)
    if e_type not in (2, 3) or e_machine != 62:
        raise ValueError('Linux 单文件更新必须是 x86-64 可执行主程序')


def create_bsdiff_patch(old_binary, new_binary, out_patch):
    bsdiff = shutil.which('bsdiff')
    if not bsdiff:
        raise RuntimeError('未找到 bsdiff 命令，无法生成增量补丁文件')
    out_path = Path(out_patch)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([bsdiff, str(old_binary), str(new_binary), str(out_patch)], check=True)
    if not out_path.is_file() or out_path.stat().st_size <= 0:
        raise ValueError('生成的增量补丁文件为空或不存在')
    return out_path


def pe_machine(path):
    """返回 PE CPU 架构；损坏或非 PE 文件直接拒绝。"""
    with Path(path).open('rb') as stream:
        header = stream.read(4096)
    if len(header) < 64 or header[:2] != b'MZ':
        raise ValueError('不是有效的 Windows PE 文件')
    offset = struct.unpack_from('<I', header, 60)[0]
    if offset + 26 > len(header) or header[offset:offset + 4] != b'PE\0\0':
        raise ValueError('Windows PE 头无效')
    return struct.unpack_from('<H', header, offset + 4)[0]


def validate_windows_installer(path):
    if not is_nsis_installer(path):
        raise ValueError('完整 Windows 更新包必须是 NSIS 安装器')


def is_nsis_installer(path):
    # 主程序内嵌更新助手，也包含 NSIS 识别字符串，不能按全文搜字串判断。
    try:
        with Path(path).open('rb') as stream:
            header = stream.read(4096)
            if header[:2] != b'MZ': return False
            pe = struct.unpack_from('<I', header, 60)[0]
            if pe + 24 > len(header) or header[pe:pe + 4] != b'PE\0\0': return False
            sections = struct.unpack_from('<H', header, pe + 6)[0]
            optional = struct.unpack_from('<H', header, pe + 20)[0]
            if not 1 <= sections <= 96: return False
            stream.seek(pe + 24 + optional)
            table = stream.read(sections * 40)
            if len(table) != sections * 40: return False
            overlay = max(struct.unpack_from('<II', table, i * 40 + 16)[1]
                          + struct.unpack_from('<II', table, i * 40 + 16)[0] for i in range(sections))
            if overlay <= 0: return False
            stream.seek(overlay)
            return b'\xef\xbe\xad\xdeNullsoftInst' in stream.read(4096)
    except (OSError, struct.error, ValueError):
        return False


def runtime_files_for_platform(directory, platform='windows'):
    directory = Path(directory).resolve()
    files = {}
    ignored = ({'app/qtox.orig', 'app/qtox.bin', 'app/updater.sh', 'app/bspatch',
                'app/updater.ver', 'update-build.json', 'package-manifest.json'}
               if platform == 'linux-deb'
               else {'qtox.exe', 'update-build.json', 'package-manifest.json'})
    for path in sorted(directory.rglob('*')):
        if not path.is_file():
            continue
        relative = path.relative_to(directory).as_posix()
        if relative.lower() in ignored:
            continue
        if path.is_symlink() or not path.resolve().is_relative_to(directory):
            raise ValueError('运行库清单不允许符号链接或越界路径')
        files[relative] = sha256(path)
    if platform == 'linux-deb':
        if not any(name.startswith('lib/libtoxcore.so') for name in files):
            raise ValueError('必须提供完整 Debian 运行目录，缺少 libtoxcore 核心库')
        if 'plugins/platforms/libqxcb.so' not in files:
            raise ValueError('必须提供完整 Debian 运行目录，缺少 Qt XCB 平台插件')
    else:
        if not any(name.lower() == 'libtoxcore.dll' for name in files):
            raise ValueError('必须提供完整运行目录，缺少核心库')
        if not any(name.lower().endswith('platforms/qwindows.dll') for name in files):
            raise ValueError('必须提供完整运行目录，缺少 Qt 平台插件')
    if len(files) > 4096:
        raise ValueError('运行库清单过大，请检查是否选错目录')
    return files


def runtime_files(directory):
    return runtime_files_for_platform(directory, 'windows')


def verify_compatible_runtime(previous, current, platform='windows'):
    old, new = runtime_files_for_platform(previous, platform), runtime_files_for_platform(current, platform)
    if old != new:
        raise ValueError('依赖、资源或运行库发生变化，本轮必须使用全量安装包')
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--platform', default='windows', choices=['windows', 'windows-x86', 'linux-deb'])
    parser.add_argument('--exe', help='主程序路径（默认从运行目录中自动定位）')
    parser.add_argument('--runtime', required=True)
    parser.add_argument('--build-identity', required=True)
    parser.add_argument('--out', required=True)
    args = parser.parse_args()
    root = Path(args.runtime).resolve()
    output = Path(args.out).resolve()
    if output.is_relative_to(root):
        raise ValueError('身份记录请放运行目录外，避免把身份文件自身算作依赖')
    identity = json.loads(Path(args.build_identity).read_text(encoding='utf-8-sig'))
    exe_path = Path(args.exe).resolve() if args.exe else (
        root/'app/qtox.orig' if args.platform == 'linux-deb' else root/'qtox.exe'
    )
    if args.platform == 'linux-deb':
        validate_linux_program(exe_path)
    else:
        validate_windows_program(exe_path, 0x14c if args.platform == 'windows-x86' else 0x8664)
    identity.update(exeHash=sha256(exe_path), runtimeFiles=runtime_files_for_platform(root, args.platform))
    output.write_text(json.dumps(identity, ensure_ascii=False, indent=2), encoding='utf-8')
    print('运行目录身份已记录：', output)


if __name__ == '__main__': main()
