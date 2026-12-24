#!/usr/bin/env python3
"""Windows x86 (windows-x86) 增量补丁制作与发布辅助工具。

设计原则（详见《上传部署手册》2026-11-23「x86 增量发布字段补全方案」）：
  - 默认 dry-run：只解包、算指纹、生成补丁、本地还原校验、打印应写入的字段，不上传。
  - 前置闸门：新版 bin/ 下非主程序文件必须与 2611.23 基线逐项一致，否则拒绝生成增量（只发全量）。
  - 还原校验：用新版包内 32 位 bspatch.exe 做 base+patch->new，SHA-256 必须等于新版 qtox.exe。
  - --apply 才上传 .patch；脚本不改动任何线上 manifest/基线，字段由发布流程填入并签名。

用法：
  python -X utf8 tools/x86_diff_publish.py --old <2611.23安装包> --new <新版安装包> \
      --from 2611.23 --to <新版本号> [--apply]
"""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import release
import channel_release as c

# 2611.23 垫底基线常量（来自 x86SeedBaseline，勿随意改）
BASE_FINGERPRINT = '10bfb31104ae9357f6b321c369c37a8ab40c72c9ba06cc1f0ad61ffe5b750fa9'
BASE_EXE_SHA = 'e8f51a74ab72b79a36c9e1aa2473dc436cf25d96601e3a467679d62b3b2e8a4c'
BASE_EXE_SIZE = 43213110
BASE_VERSION = '2611.23'
PLATFORM_KEY = 'windows-x86'

SEVENZIP = pathlib.Path(os.environ.get('QTOX_7ZIP', r'C:\Program Files\7-Zip\7z.exe'))
BSDIFF = ROOT / 'tools' / 'win-tools' / 'bsdiff.exe'


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def unpack(pkg, out):
    if not SEVENZIP.is_file():
        raise RuntimeError('缺少 7-Zip：' + str(SEVENZIP))
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(SEVENZIP), 'x', '-y', '-o' + str(out), str(pkg)],
                       capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode:
        raise RuntimeError('解包失败：' + pkg.name + '\n' + r.stdout[-1500:])
    return out


def runtime_map(root):
    """取实际安装到 bin/ 的非主程序文件，按基线算法算汇总指纹。"""
    files = {}
    for p in sorted(root.rglob('*')):
        if not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        if not rel.startswith('bin/'):
            continue
        name = rel[len('bin/'):]
        if name.lower() == 'qtox.exe':
            continue
        files[name] = sha256_file(p)
    h = hashlib.sha256()
    for k in sorted(files):
        h.update(k.encode('utf-8'))
        h.update(b'\0')
        h.update(files[k].encode('ascii'))
        h.update(b'\n')
    return len(files), h.hexdigest(), files


def require_base_exe(exe, expect_sha, expect_size, label):
    if not exe.is_file():
        raise RuntimeError(label + ' 缺少 bin/qtox.exe')
    size = exe.stat().st_size
    sha = sha256_file(exe)
    if sha != expect_sha or size != expect_size:
        raise RuntimeError(f'{label} bin/qtox.exe 与基线不符：size={size} sha={sha}；'
                           f'期望 size={expect_size} sha={expect_sha}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--old', required=True, type=pathlib.Path, help='2611.23 的 32 位安装包')
    ap.add_argument('--new', required=True, type=pathlib.Path, help='新版 32 位安装包')
    ap.add_argument('--from', dest='from_ver', default=BASE_VERSION, help='基准版本，默认 2611.23')
    ap.add_argument('--to', required=True, help='新版本号，例如 2611.24')
    ap.add_argument('--apply', action='store_true', help='实际上传 patch；默认只 dry-run')
    args = ap.parse_args()

    for p in (args.old, args.new):
        if not p.is_file():
            raise SystemExit('安装包不存在：' + str(p))
    if args.from_ver != BASE_VERSION:
        raise SystemExit('本工具只支持以 ' + BASE_VERSION + ' 为基准，收到：' + args.from_ver)
    if not BSDIFF.is_file():
        raise SystemExit('缺少 bsdiff.exe：' + str(BSDIFF))

    work = pathlib.Path(__import__('tempfile').mkdtemp(prefix='x86-diff-'))
    try:
        old_dir = unpack(args.old, work / 'old')
        new_dir = unpack(args.new, work / 'new')

        old_exe = old_dir / 'bin' / 'qtox.exe'
        new_exe = new_dir / 'bin' / 'qtox.exe'
        require_base_exe(old_exe, BASE_EXE_SHA, BASE_EXE_SIZE, '旧包(2611.23)')

        # ---- 前置闸门：依赖必须未变 ----
        count, fingerprint, new_files = runtime_map(new_dir)
        print(f'[gate] 新版 bin/ 非主程序文件数={count}，指纹={fingerprint}')
        if count != 38 or fingerprint != BASE_FINGERPRINT:
            # 诊断：从线上 x86SeedBaseline 读取基线逐项对比，脚本不依赖任何临时文件
            try:
                import requests
                raw = requests.get(release.PUBLIC_URL + '/update-baseline.json', timeout=30).content
                seed = c.verified(raw)['x86SeedBaseline']['runtime']['files']
                changed = [k for k, v in seed.items() if new_files.get(k) != v]
                added = [k for k in new_files if k not in seed]
                print('[gate] 变化项:', changed[:20], '新增项:', added[:20])
            except Exception as e:
                print('[gate] 读取线上基线诊断失败（不影响拒绝结论）:', e)
            print('[gate] 指纹与基线不一致，只发全量安装包，禁止增量。')
            raise SystemExit(2)
        print('[gate] PASS：依赖与 2611.23 基线逐项一致，允许生成增量')

        # ---- 生成补丁 ----
        patch = work / 'x86.patch'
        r = subprocess.run([str(BSDIFF), str(old_exe), str(new_exe), str(patch)],
                           capture_output=True, text=True)
        if r.returncode or not patch.is_file():
            raise RuntimeError('bsdiff 生成补丁失败：' + r.stderr[:500])
        patch_sha = sha256_file(patch)
        new_sha = sha256_file(new_exe)
        print(f'[patch] size={patch.stat().st_size} sha256={patch_sha}')
        print(f'[new]   qtox.exe size={new_exe.stat().st_size} sha256={new_sha}')

        # ---- 用新版包内 32 位 bspatch 还原校验 ----
        bspatch = new_dir / 'bin' / 'bspatch.exe'
        if not bspatch.is_file():
            raise RuntimeError('新版包缺少 bin/bspatch.exe，无法还原校验')
        restored = work / 'restored.exe'
        r = subprocess.run([str(bspatch), str(old_exe), str(restored), str(patch)],
                           capture_output=True, text=True)
        if r.returncode or not restored.is_file():
            raise RuntimeError('bspatch 还原失败：' + r.stderr[:500])
        restored_sha = sha256_file(restored)
        print(f'[verify] restored sha256={restored_sha}')
        if restored_sha != new_sha:
            raise RuntimeError('还原结果 SHA-256 与新版 qtox.exe 不一致，禁止发布')
        print('[verify] PASS：base + patch -> new 还原一致')

        # ---- 组装字段 ----
        key = f'diffs/{args.from_ver}-{args.to}-{PLATFORM_KEY}.patch'
        diff_url = release.PUBLIC_URL + '/' + key
        full_url = (release.PUBLIC_URL +
                    f'/releases/{args.to}/{PLATFORM_KEY}/Win-qtox-v{args.to}-32.exe')
        fields = {
            'fullUrl': full_url,
            'fullHash': '<新版安装包 SHA-256，按实际安装包填写>',
            'fullSize': '<新版安装包字节数，按实际安装包填写>',
            'installMode': 'package',
            'updaterMin': '2609.26',
            'diffUrl': diff_url,
            'diffHash': patch_sha,
            'diffBaseHash': BASE_EXE_SHA,
        }
        print('\n===== 应写入新版 windows-x86 条目的字段 =====')
        print(json.dumps(fields, ensure_ascii=False, indent=2))
        print('===== 注意：fullHash/fullSize 用新版完整安装包的实际值 =====')

        if not args.apply:
            print('\nDRY_RUN_OK — 未上传。确认无误后加 --apply。')
            return

        # ---- 上传 patch + 回读校验 ----
        s3 = c.storage()
        print('[upload]', key)
        if not release.upload_file(s3, patch, key):
            raise RuntimeError('patch 上传失败')
        import requests
        r = requests.head(diff_url, timeout=30, allow_redirects=False)
        if r.status_code != 200 or int(r.headers.get('Content-Length', -1)) != patch.stat().st_size:
            raise RuntimeError('公网 HEAD 校验失败：' + str(r.status_code) + ' ' + str(r.headers))
        print('[upload] PASS：R2 上传 + 公网 HEAD 校验通过')
        print('\nDONE：patch 已上传；请将上面字段写入新版清单并按既有流程签名发布。')
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == '__main__':
    main()
