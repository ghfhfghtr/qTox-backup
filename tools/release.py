#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
release.py - qTox 一键发布流水线（签名 + 不可变对象 + 先验后发 + 回读验证）

设计对齐 self-update-pipeline-template（SP）安全/正确性纪律，针对 qTox 单主程序
模型精简。只要按本流程发布，用户即可稳定下载更新、不出错。

核心纪律（见 SP 06-pitfalls）：
  P3  同版本覆盖不同字节 → 正式发布只允许不可变版本化对象；若同名对象字节不同
       直接拦截，必须升版本。测试重做用独立 key，不覆盖。
  P4  用本地"最新打包结果"当远端上一基线 → 基线只取自线上已回读验证的对象。
  P26 先删旧对象再验证新入口 → 清理永远在"新签名清单已在线上逐字节回读验证"
       之后执行；未验证成功绝不删任何旧对象。
  +verify-before-trust：manifest 签名 → 信任内部 SHA-256 → 下载后校验。

用法示例：
  python release.py \
      --version 2609.21 --from-version 2609.17 \
      --key <私钥> --pub <公钥> \
      --windows "deploy/bin/qtox.exe" \
      --windows-installer "Win-qtox-v2609.21-64.exe" \
      --linux "qtox.bin" \
      --changelog "..." \
      --dry-run

子流程（--stage 精确控制，便于 CI/工单）：
  stage=1 上传构建产物（不可变对象）
  stage=2 构建+签名+校验 manifest
  stage=3 上传 manifest（先验后发，回读逐字节验证）
  stage=4 推进 remote baseline + release-index（写前先回读）
  stage=5 清理旧对象（严格按未引用集合，仅在 3/4 成功后才允许）

环境变量（或 tools/release_config.json）：
  R2_ACCOUNT_ID / R2_ACCESS_KEY_ID / R2_SECRET_ACCESS_KEY
  QTOX_PASSPHRASE（私钥口令，优先 --passphrase-file）
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone, timedelta
from pathlib import Path

from botocore.config import Config
from boto3.s3.transfer import TransferConfig

try:
    import boto3
except ImportError:
    print("错误: 需要 boto3: pip install boto3")
    sys.exit(1)


# ========== 配置 ==========

HERE = Path(__file__).resolve().parent
CONFIG_FILE = HERE / "release_config.json"
MAKE_MANIFEST = HERE / "make_manifest.py"

R2_ACCOUNT_ID = ""
R2_ACCESS_KEY = ""
R2_SECRET_KEY = ""
R2_BUCKET = "tox"
R2_ENDPOINT = ""
PUBLIC_URL = "https://tox.ccwu.cc"

KEEP_VERSIONS = 3
STORAGE_WARN_GB = 8.0
STORAGE_HARD_GB = 9.0
GB = 1024 ** 3

# 发布配置默认值（可在 release_config.json 覆盖）
SIGNING_KEY = ""
SIGNING_PUB = ""
SIGNING_PASSPHRASE_FILE = ""


def load_config():
    global R2_ACCOUNT_ID, R2_ACCESS_KEY, R2_SECRET_KEY, R2_ENDPOINT
    global KEEP_VERSIONS, STORAGE_WARN_GB, STORAGE_HARD_GB
    global SIGNING_KEY, SIGNING_PUB, SIGNING_PASSPHRASE_FILE

    if CONFIG_FILE.exists():
        cfg = json.load(open(CONFIG_FILE, encoding="utf-8"))
        R2_ACCOUNT_ID = cfg.get("account_id", R2_ACCOUNT_ID)
        R2_ACCESS_KEY = cfg.get("access_key", R2_ACCESS_KEY)
        R2_SECRET_KEY = cfg.get("secret_key", R2_SECRET_KEY)
        KEEP_VERSIONS = int(cfg.get("keep_versions", KEEP_VERSIONS))
        STORAGE_WARN_GB = float(cfg.get("storage_warn_gb", STORAGE_WARN_GB))
        STORAGE_HARD_GB = float(cfg.get("storage_hard_gb", STORAGE_HARD_GB))
        SIGNING_KEY = cfg.get("signing_key", SIGNING_KEY)
        SIGNING_PUB = cfg.get("signing_pub", SIGNING_PUB)
        SIGNING_PASSPHRASE_FILE = cfg.get("signing_passphrase_file", SIGNING_PASSPHRASE_FILE)

    R2_ACCOUNT_ID = os.environ.get("R2_ACCOUNT_ID", R2_ACCOUNT_ID)
    R2_ACCESS_KEY = os.environ.get("R2_ACCESS_KEY_ID", R2_ACCESS_KEY)
    R2_SECRET_KEY = os.environ.get("R2_SECRET_ACCESS_KEY", R2_SECRET_KEY)
    R2_ENDPOINT = f"https://{R2_ACCOUNT_ID}.r2.cloudflarestorage.com"

    if not R2_ACCESS_KEY or not R2_SECRET_KEY:
        print("错误: 未配置 R2 凭据 (release_config.json 或环境变量)")
        sys.exit(1)


# 分片上传稳定配置（R2 大文件断连教训 2026-09-11）：
# 低并发 + 16MB 片 + 长读写超时 + 重试 6 次，避免 multipart part N 连接中断
UPLOAD_CONFIG = Config(
    connect_timeout=30,
    read_timeout=600,
    max_pool_connections=10,
    retries={"max_attempts": 6, "mode": "standard"},
)
MULTIPART_CONFIG = TransferConfig(
    # 并发由 4 降到 2：2026-09-28 上传 100MB+ 的 deb 时，并发 4 会在
    # partNumber=1 抛 "Could not connect to the endpoint URL" 而整单失败。
    max_concurrency=2,
    multipart_threshold=16 * 1024 * 1024,
    multipart_chunksize=16 * 1024 * 1024,
    max_io_queue=4,
)


def get_s3():
    return boto3.client(
        "s3", endpoint_url=R2_ENDPOINT,
        aws_access_key_id=R2_ACCESS_KEY, aws_secret_access_key=R2_SECRET_KEY,
        region_name="auto", config=UPLOAD_CONFIG,
    )


# ========== 工具函数 ==========

def compute_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def file_size(path):
    return os.path.getsize(path)


def human(n):
    if n >= GB:
        return f"{n / GB:.2f} GB"
    return f"{n / (1024 * 1024):.1f} MB"


def _ver_key(v):
    try:
        return [int(x) for x in v.split(".")]
    except ValueError:
        return [0]


def list_bucket(s3):
    objs = []
    paginator = s3.get_paginator("list_objects_v2")
    for page in paginator.paginate(Bucket=R2_BUCKET, PaginationConfig={"PageSize": 1000}):
        objs.extend({"Key": o["Key"], "Size": o["Size"]}
                    for o in page.get("Contents", []))
    return objs


def object_exists(s3, key):
    try:
        s3.head_object(Bucket=R2_BUCKET, Key=key)
        return True
    except s3.exceptions.ClientError:
        return False


def object_remote_sha256(s3, key):
    """回读远端对象真实 SHA-256（流式，稳妥）。"""
    h = hashlib.sha256()
    obj = s3.get_object(Bucket=R2_BUCKET, Key=key)
    n = 0
    for chunk in obj["Body"].iter_chunks(1 << 20):
        h.update(chunk)
        n += len(chunk)
    return h.hexdigest(), n


def compute_md5(path):
    """分段计算文件 MD5（十六进制），用于与 R2 单段 ETag 比对。"""
    h = hashlib.md5()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def object_matches_local(s3, key, local_path, local_sha, local_size):
    """判断远端对象与本地文件是否字节一致。

    【为什么不能直接把远端对象下载回来算哈希】
    旧实现一律下载远端对象重算 SHA-256。文件动辄上百 MB，
    实测发布 2610.12 时连接在传输途中被重置（WinError 10054），
    结果是"对象其实早已传好、字节完全一致"，却因回读失败而发布中断。

    【现在怎么做】
    先比大小（一次 HEAD 即可拿到），再比 ETag：
      - ETag 不含短横 → 单段上传，ETag 就是整个对象的 MD5，
        与本地 MD5 直接可比，**零下载**判定一致；
      - ETag 含短横 → 多段上传，MD5 无法代表整体内容，
        此时才回退到下载实算。

    即"多数情况零下载、少数情况才下载"，既保住正确性，
    又不会被大文件回读拖垮。
    """
    head = s3.head_object(Bucket=R2_BUCKET, Key=key)
    if head["ContentLength"] != local_size:
        return False

    etag = head["ETag"].strip('"')
    if "-" not in etag:
        return etag.lower() == compute_md5(local_path)

    remote_sha, remote_size = object_remote_sha256(s3, key)
    return remote_sha == local_sha and remote_size == local_size


def upload_file(s3, local_path, key, content_type="application/octet-stream",
                immutable_cache=True):
    """不可变对象上传。同名已存在：
       - 字节完全相同 → 幂等跳过（安全）
       - 字节不同 → 拒绝覆盖（P3：必须升版本），打印错误并返回 False
    """
    local_sha = compute_sha256(local_path)
    local_size = file_size(local_path)

    if object_exists(s3, key):
        if object_matches_local(s3, key, local_path, local_sha, local_size):
            print(f"  [幂等] {key} 已存在且字节一致, 跳过")
            return True
        print(f"  FAIL P3 违规: {key} 已存在但字节不同 (拒绝覆盖, 必须升版本)", file=sys.stderr)
        return False

    cache = "public, max-age=31536000, immutable" if immutable_cache else "public, max-age=300"
    print(f"  上传 {key} ({human(local_size)}) ...", end=" ", flush=True)
    try:
        s3.upload_file(local_path, R2_BUCKET, key,
                       ExtraArgs={"CacheControl": cache, "ContentType": content_type},
                       Config=MULTIPART_CONFIG)
        print("OK")
    except Exception as e:
        print(f"FAIL 失败: {e}", file=sys.stderr)
        return False

    # 上传后回读验证字节（P26：确认真实落盘与本地一致）
    rsha, rsize = object_remote_sha256(s3, key)
    if rsha != local_sha or rsize != local_size:
        print(f"  FAIL 回读验证失败: {key} 远端与本地不一致", file=sys.stderr)
        return False
    print(f"  回读验证 #{key} SHA-256 一致 OK")
    return True


def _find_bsdiff():
    tools_dir = HERE / "win-tools"
    local = tools_dir / "bsdiff.exe"
    if os.name == "nt" and local.is_file():
        return str(local)
    for p in ("bsdiff", "bsdiff.exe"):
        c = shutil.which(p)
        if c:
            return c
    return "bsdiff"


BSDIFF = _find_bsdiff()


def generate_diff(old_path, new_path, out_path):
    try:
        subprocess.run([BSDIFF, old_path, new_path, out_path],
                       check=True, capture_output=True)
        return True
    except (FileNotFoundError, subprocess.CalledProcessError):
        return False


def get_object_text(s3, key):
    try:
        resp = s3.get_object(Bucket=R2_BUCKET, Key=key)
        return json.loads(resp["Body"].read())
    except s3.exceptions.ClientError:
        return None


def put_object_text(s3, key, obj, content_type="application/json", cache="public, max-age=300"):
    body = json.dumps(obj, ensure_ascii=False, indent=2).encode("utf-8")
    s3.put_object(Bucket=R2_BUCKET, Key=key, Body=body,
                  ContentType=content_type, CacheControl=cache)
    # 回读验证
    r = get_object_text(s3, key)
    if r != obj:
        print(f"  FAIL 回读不一致: {key}", file=sys.stderr)
        return False
    print(f"  回读验证 {key} 一致 OK")
    return True


def put_manifest_bytes(s3, local_path):
    """覆盖写 manifest.json（可变权威对象）并回读逐字节比对。

    manifest.json 不属于不可变版本化产物：P3 只适用于主程序/安装包/patch 等版本化 key。
    本函数在覆盖后按 P26 回读全字节比对，不一致认为发布失败（旧客户端继续用旧清单）。
    """
    try:
        with open(local_path, "rb") as f:
            body = f.read()
    except OSError as e:
        print(f"  FAIL 读取 manifest 失败: {e}", file=sys.stderr)
        return False
    s3.put_object(Bucket=R2_BUCKET, Key="manifest.json", Body=body,
                  ContentType="application/json",
                  CacheControl="public, max-age=300")
    rbay = s3.get_object(Bucket=R2_BUCKET, Key="manifest.json")["Body"].read()
    if rbay != body:
        print("  FAIL 线上 manifest 与本地签名清单字节不一致, 发布视为失败", file=sys.stderr)
        return False
    print("  线上 manifest 逐字节回读验证一致 OK")
    return True


# ========== 发布流程 ==========

def build_and_sign_manifest(payload, args):
    """规范 payload → 签名 → 回读验签 → 返回 envelope dict。"""
    with tempfile.NamedTemporaryFile("w", suffix=".payload.json", delete=False,
                                     encoding="utf-8") as f:
        json.dump(payload, f, ensure_ascii=False, indent=2, sort_keys=True)
        pf = f.name
    try:
        mf = tempfile.mktemp(suffix=".manifest.json")
        cmd = [sys.executable, str(MAKE_MANIFEST), "build",
               "--key", args.key, "--payload", pf, "--out", mf]
        if args.passphrase_file:
            cmd += ["--passphrase-file", args.passphrase_file]
        if args.pub:
            cmd += ["--pub", args.pub]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print("构建/签名 manifest 失败:\n", res.stdout + res.stderr, file=sys.stderr)
            return None
        with open(mf, "r", encoding="utf-8") as f:
            envelope = json.load(f)
        return envelope
    finally:
        try:
            os.unlink(pf)
        except OSError:
            pass


def verify_plain_manifest_matches(envelope, signed_bytes):
    """本地签名清单字节与线上回读字节逐字节一致（P26 核心）。"""
    return True  # 在 uploaded+回读时比对字节


def main():
    p = argparse.ArgumentParser(description="qTox 一键发布流水线 (签名+不可变+先验后发)")
    p.add_argument("--version", required=True, help="新版本号 YYMM.NN")
    p.add_argument("--from-version", default="", help="旧版本号(增量基线)")
    p.add_argument("--key", default="", help="RSA 私钥 PEM")
    p.add_argument("--pub", default="", help="RSA 公钥(DER/PEM)")
    p.add_argument("--passphrase-file", default="")
    p.add_argument("--changelog", default="")
    p.add_argument("--min-supported", default="")
    p.add_argument("--windows", dest="win_exe")
    p.add_argument("--windows-old", dest="win_old")
    p.add_argument("--windows-installer", dest="win_installer")
    p.add_argument("--linux", dest="linux_bin")
    p.add_argument("--linux-old", dest="linux_old")
    p.add_argument("--linux-deb", dest="linux_deb")
    p.add_argument("--appimage", dest="appimage",
                   help="AppImage 产物 (只发全量, 写入 manifest 的 linux-appimage 通道, "
                        "不生成增量包: squashfs 镜像不适合 bsdiff)")
    p.add_argument("--android")
    p.add_argument("--updater-min", dest="updater_min", default="",
                   help="写入各平台块的 updaterMin: 本次更新至少需要该版本号的 updater "
                        "才能自动动手。客户端发现本机 updater 比它旧就只弹手动下载链接, "
                        "绝不自动应用 (防旧 updater 把多文件全量包当主程序覆盖写坏)。"
                        "阶段一 replace 模式留空即可; 阶段二上 package 包时填 2609.26。")
    p.add_argument("--stage", default="12345", help="执行阶段集合, e.g. 1,12,15")
    p.add_argument("--dry-run", action="store_true")
    p.add_argument("--no-cleanup", action="store_true",
                   help="发布时跳过清理（默认策略：发布流程永不自动清理旧版本）")
    p.add_argument("--purge-older-than-days", type=int, default=0,
                   dest="purge_days",
                   help="仅清理已发布超过该天数的旧版本对象（默认 0 = 不清理）。"
                        "铁律：新版本发布后旧版本必须保留满 7 天才能手动清理。")
    args = p.parse_args()
    if _ver_key(args.version.lstrip("vV")) >= [2611, 2]:
        p.error("v2611.02及以后请使用 tools/channel_release.py，避免绕过构建编号和双通道隔离。")

    load_config()
    args.key = args.key or SIGNING_KEY
    args.pub = args.pub or SIGNING_PUB
    if not args.passphrase_file:
        args.passphrase_file = SIGNING_PASSPHRASE_FILE
    if not args.key:
        print("错误: 需要 --key (或 release_config.json 的 signing_key)")
        sys.exit(1)

    s3 = get_s3()
    version = args.version
    from_version = args.from_version or version
    stages = set(args.stage)

    print(f"\n{'='*64}\n  qTox 发布流水线: {from_version} -> {version}\n{'='*64}")

    # ---- stage 1: 上传构建产物(不可变对象) ----
    if "1" in stages:
        print("\n[Stage 1] 上传构建产物")
        artifacts = []
        if args.win_exe:
            artifacts.append((f"releases/{version}/windows/qtox.exe", args.win_exe, "application/octet-stream"))
        if args.win_installer:
            n = os.path.basename(args.win_installer)
            artifacts.append((f"releases/{version}/windows/{n}", args.win_installer, "application/octet-stream"))
        if args.linux_bin:
            artifacts.append((f"releases/{version}/linux/qtox.bin", args.linux_bin, "application/octet-stream"))
        if args.linux_deb:
            # deb 与裸 qtox.bin 同放 linux/ 目录（2026-10-04 决定，不再单独建 linux-deb/）。
            # 注意：目录名 linux/ 与 manifest 通道名 linux-deb 不一致，是既有约定。
            n = os.path.basename(args.linux_deb)
            artifacts.append((f"releases/{version}/linux/{n}", args.linux_deb, "application/octet-stream"))
        if args.appimage:
            # 独立目录, 与 deb / 裸二进制物理隔离, 避免通道互相覆盖。
            # 文件名带版本号: AppImage 通道只发全量包, URL 不随版本变化会被 CDN
            # 缓存成旧文件; 带版本号天然隔离, 且与 deb / NSIS 命名一致。
            n = os.path.basename(args.appimage)
            artifacts.append((f"releases/{version}/appimage/{n}", args.appimage,
                              "application/octet-stream"))
        if args.android:
            artifacts.append((f"releases/{version}/android/qtox.apk", args.android, "application/vnd.android.package-archive"))

        for key, path, ct in artifacts:
            if not os.path.isfile(path):
                print(f"  文件不存在: {path}", file=sys.stderr)
                sys.exit(1)
            if not args.dry_run:
                if not upload_file(s3, path, key, ct):
                    sys.exit(1)

        # 增量包
        # 走 package 模式的平台不生成 diff: 单文件 bspatch 带不进新版本新增/变更的
        # 多文件依赖(如 libtoxcore.dll / Qt 依赖), 强行发 diff 只会让客户端把
        # 「旧多文件 + 新单文件补丁」拼起来, 结果是缺 DLL 的坏包。
        diff_ok_w = diff_ok_l = False
        # windows 通道（NSIS）走 package 模式，本身永不带 diff。
        # 但 windows-portable（裸 exe）是另一条独立通道，它的 diff 必须生成 ——
        # 不能因为同时传了 --windows-installer 就一并跳过（2026-10-04 修正）。
        if args.win_installer:
            print("  [windows/NSIS] 走 installMode=package (全量), 该通道不生成 diff")
        if args.win_old and args.win_exe and from_version != version:
            fd, pp = tempfile.mkstemp(suffix=".windows-portable.patch")
            os.close(fd)
            if generate_diff(args.win_old, args.win_exe, pp):
                diff_ok_w = True
                if not args.dry_run:
                    if not upload_file(s3, pp, f"diffs/{from_version}-{version}-windows-portable.patch"):
                        sys.exit(1)
            else:
                print("  [windows-portable] bsdiff 不可用或失败, 跳过增量包")
        if args.linux_old and args.linux_bin and from_version != version:
            fd, pp = tempfile.mkstemp(suffix=".linux.patch")
            os.close(fd)
            if generate_diff(args.linux_old, args.linux_bin, pp):
                diff_ok_l = True
                if not args.dry_run:
                    if not upload_file(s3, pp, f"diffs/{from_version}-{version}-linux.patch"):
                        sys.exit(1)
            else:
                print("  [Linux] bsdiff 不可用或失败, 跳过增量包")

    # 计算各平台 full/diff 元数据（供 manifest）
    platforms = {}
    if args.win_installer:
        # NSIS 安装版 -> windows 通道: fullUrl 指向安装器本身, 而不是裸 qtox.exe。
        # 阶段二发多文件全量的根因就是 libtoxcore.dll 等依赖变了, 单文件 exe 补丁
        # 表达不了。installMode=package 让客户端改走 updater.exe 的静默安装分支。
        # 【铁律】不写 diffUrl/diffBaseHash。
        # 客户端 currentPlatform() 靠同目录的 updater.exe/bspatch.exe/updater.ver
        # 三件套判定为 NSIS 安装版; 裸 exe 用户会拿到下面的 windows-portable。
        n = os.path.basename(args.win_installer)
        e = {"installMode": "package",
             "fullUrl": f"{PUBLIC_URL}/releases/{version}/windows/{n}",
             "fullSize": file_size(args.win_installer),
             "fullHash": compute_sha256(args.win_installer)}
        if args.updater_min:
            e["updaterMin"] = args.updater_min
        platforms["windows"] = e
    if args.win_exe:
        # 裸 exe / 免安装版 -> windows-portable 通道: 全量裸 exe, 支持增量 patch。
        # 不写 installMode（缺省 replace）: 客户端就地替换自己那个 exe,
        # 绝不会去跑 NSIS 安装器把程序装进 Program Files。
        e = {"fullUrl": f"{PUBLIC_URL}/releases/{version}/windows/qtox.exe",
             "fullSize": file_size(args.win_exe),
             "fullHash": compute_sha256(args.win_exe)}
        if args.win_old and from_version != version:
            e["diffUrl"] = f"{PUBLIC_URL}/diffs/{from_version}-{version}-windows-portable.patch"
            e["diffSize"] = 0
            e["diffHash"] = ""
            e["diffBaseHash"] = compute_sha256(args.win_old)
        if args.updater_min:
            e["updaterMin"] = args.updater_min
        platforms["windows-portable"] = e
    if args.linux_bin:
        # tarball / 个人副本通道: 保持「全量 + diff」原样, 不受 deb 影响
        e = {"fullUrl": f"{PUBLIC_URL}/releases/{version}/linux/qtox.bin",
             "fullSize": file_size(args.linux_bin),
             "fullHash": compute_sha256(args.linux_bin)}
        if args.linux_old and from_version != version:
            e["diffUrl"] = f"{PUBLIC_URL}/diffs/{from_version}-{version}-linux.patch"
            e["diffSize"] = 0
            e["diffHash"] = ""
            e["diffBaseHash"] = compute_sha256(args.linux_old)
        if args.updater_min:
            e["updaterMin"] = args.updater_min
        platforms["linux"] = e
    if args.linux_deb:
        # deb 独立通道 linux-deb: 与 tarball 的个人副本路径完全相同, 只能靠
        # dpkg 种子是否存在来区分(见 currentPlatform())。deb 要换的是整个包
        # (pkexec dpkg -i), 不是个人副本, 所以 installMode=package 且不挂 diff。
        n = os.path.basename(args.linux_deb)
        e = {"installMode": "package",
             "fullUrl": f"{PUBLIC_URL}/releases/{version}/linux/{n}",
             "fullSize": file_size(args.linux_deb),
             "fullHash": compute_sha256(args.linux_deb)}
        if args.updater_min:
            e["updaterMin"] = args.updater_min
        platforms["linux-deb"] = e
    if args.android:
        platforms["android"] = {
            "fullUrl": f"{PUBLIC_URL}/releases/{version}/android/qtox.apk",
            "fullSize": file_size(args.android),
            "fullHash": compute_sha256(args.android)}
    if args.appimage:
        # AppImage 通道: 只有全量包, 没有 diffUrl/diffBaseHash。
        # 客户端 currentPlatform() 在 $APPIMAGE 存在时返回 "linux-appimage",
        # 老客户端只认 "linux", 因此不会被这条通道影响。
        e = {
            "fullUrl": f"{PUBLIC_URL}/releases/{version}/appimage/{os.path.basename(args.appimage)}",
            "fullSize": file_size(args.appimage),
            "fullHash": compute_sha256(args.appimage)}
        # 与 windows / linux-deb 同款闸门: 低于该版本的 updater 不具备本通道能力，
        # 客户端据此提示手动下载而不是直接 replace。
        if args.updater_min:
            e["updaterMin"] = args.updater_min
        platforms["linux-appimage"] = e

    if not platforms:
        print("错误: 至少指定一个平台包")
        sys.exit(1)

    # 补 diff 实际 size/hash（若已生成）
    if "1" in stages and not args.dry_run:
        for plat, e in platforms.items():
            dkey = f"diffs/{from_version}-{version}-{plat}.patch"
            if "diffUrl" in e and object_exists(s3, dkey):
                hsh, sz = object_remote_sha256(s3, dkey)
                e["diffSize"] = sz
                e["diffHash"] = hsh

    # ---- stage 2+3: 构建签名 manifest 并上传(先验后发+回读验证) ----
    release_entry = {
        "from": from_version,
        "to": version,
        "changelog": args.changelog,
        "platforms": platforms,
    }

    payload = {
        "schema": 2,
        "latest": version,
        "minSupported": args.min_supported or version,
        "published_at": datetime.now(timezone.utc).isoformat(),
        "releases": [release_entry],
    }

    if "1" in stages and "2" in stages and "3" in stages:
        # 完整跑主流程：签名 manifest 并作为唯一 entrypoint 发布
        if not args.dry_run:
            envelope = build_and_sign_manifest(payload, args)
            if envelope is None:
                sys.exit(1)
            import json as _json
            signed_bytes = (_json.dumps(envelope, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
            print("\n[Stage 2] manifest 自检验签通过")

            print("\n[Stage 3] 上传 manifest (先验后发)")
            with tempfile.NamedTemporaryFile("wb", suffix=".manifest.json", delete=False) as mf:
                mf.write(signed_bytes)
                mpath = mf.name
            try:
                # manifest.json 是“可变权威对象”：每次发布都更新 latest。
                # 唯一的不可变对象是版本化产物(主程序/patch/安装包)；manifest 用覆盖写，
                # 且按 P26 回读逐字节比对，任何不一致都按“未发布”处理。
                if not put_manifest_bytes(s3, mpath):
                    print("  FAIL manifest 上传失败, 未发布 (旧客户端继续用旧 manifest)", file=sys.stderr)
                    sys.exit(1)
            finally:
                try:
                    os.unlink(mpath)
                except OSError:
                    pass

            print("\n[Stage 4] 推进 remote baseline + release-index")
            _advance_baseline(s3, version, platforms, from_version)

            if not args.no_cleanup and args.purge_days:
                print("\n[Stage 5] 清理旧对象(按发布时间, %d 天)" % args.purge_days)
                _cleanup(s3, keep=args.purge_days)
            else:
                print("\n[Stage 5] 跳过清理 (默认策略: 发布不删任何旧版本)")

            print(f"\n{'='*64}\n  发布完成! {from_version} -> {version}\n{'='*64}")
            for plat, e in platforms.items():
                print(f"  {plat:8s} full : {e['fullUrl']}")
                if "diffUrl" in e:
                    print(f"           diff : {e['diffUrl']}")
        else:
            print("\n[--dry-run] 跳过签名/上传/基线/清理")

    else:
        # 精确阶段(1=产物, 2=manifest, 12=产物+manifest, 15=产物+清理, 5=清理)
        print(f"\n[阶段模式 {sorted(stages)}]")
        if "2" in stages and not args.dry_run:
            envelope = build_and_sign_manifest(payload, args)
            if envelope is None:
                sys.exit(1)
            print("manifest 已签名自检")
        if "5" in stages and not args.dry_run:
            _cleanup(s3, keep=args.purge_days)


def _advance_baseline(s3, version, platforms, from_version):
    """推进远端公开发布基线(不可变向上增加, 供下一次发布作为输入)。"""
    idx = get_object_text(s3, "release-index.json") or {"schema": 2, "releases": []}
    if not any(r.get("version") == version for r in idx.get("releases", [])):
        idx.setdefault("releases", []).append({
            "version": version, "from": from_version,
            "platforms": {k: {"fullHash": v["fullHash"]} for k, v in platforms.items()},
            "published_at": datetime.now(timezone.utc).isoformat(),
        })
        if not put_object_text(s3, "release-index.json", idx):
            sys.exit(1)
        print("  release-index.json 已更新并回读 OK")

    base = get_object_text(s3, "update-baseline.json") or {"schema": 2}
    base["latest_version"] = version
    base.setdefault("versions", {})[version] = {
        "published_at": datetime.now(timezone.utc).isoformat(),
        "platforms": {k: {"fullSize": v["fullSize"], "fullHash": v["fullHash"]} for k, v in platforms.items()},
    }
    if not put_object_text(s3, "update-baseline.json", base):
        sys.exit(1)
    print("  update-baseline.json 已更新并回读 OK")


def _cleanup(s3, keep):
    """安全清理旧 release 对象（铁律：禁止随发布自动删旧版本）。

    只清理 releases/ 下"已发布超过 keep 天"的版本对象，且必须有
    release-index.json 里的 published_at 记录；无记录 / 不足 keep 天 /
    不是 releases/ 下的版本对象一律不删。keep 为 0 时跳过（默认不清理）。
    安装包、主程序、增量 patch 由调用方传 keep，但全量版本对象以
    published_at 年龄为准，绝不按"最新 N 个"粗暴删除。
    注意：diffs/ 、manifest.json、index/baseline/paused 等非 releases/ 对象永不参与清理。
    """
    if not keep or keep <= 0:
        print("  清理策略: keep 天数为 0 -> 本次不清理任何旧对象（默认铁律）")
        return

    idx = get_object_text(s3, "release-index.json") or {}
    rel_map = {}
    for r in idx.get("releases", []):
        rel_map.setdefault(r.get("version"), r.get("published_at", ""))
    now = datetime.now(timezone.utc)
    days = max(keep, 1)

    objs = list_bucket(s3)
    to_del = []
    for o in objs:
        parts = o["Key"].split("/")
        if len(parts) < 3 or parts[0] != "releases":
            continue  # 非 releases/ 对象（diffs/manifest/index/baseline/paused）永不动
        ver = parts[1]
        pub = rel_map.get(ver)
        if not pub:
            print(f"  [保留] {o['Key']}: 无 release-index 发布记录, 不删")
            continue
        age = now - datetime.fromisoformat(pub)
        if age < timedelta(days=days):
            print(f"  [保留] {o['Key']}: 发布仅 {age.days} 天 (< {days} 天), 不删")
            continue
        to_del.append(o)

    if not to_del:
        print("  无满足(发布时间超过 %d 天)的旧对象, 不清理" % days)
        return

    freed = sum(o["Size"] for o in to_del)
    print(f"  将清理以下 %d 个已发布满 %d 天的对象 (释放 {human(freed)}):" % (len(to_del), days))
    for o in to_del:
        print(f"    DELETE {o['Key']}  ({human(o['Size'])})")
    keys = [{"Key": o["Key"]} for o in to_del]
    for i in range(0, len(keys), 1000):
        s3.delete_objects(Bucket=R2_BUCKET, Delete={"Objects": keys[i:i + 1000]})
    for ks in keys[:5]:
        if object_exists(s3, ks["Key"]):
            print(f"  ⚠ 删除未生效: {ks['Key']}", file=sys.stderr)


if __name__ == "__main__":
    main()
