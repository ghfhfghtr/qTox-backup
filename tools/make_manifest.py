#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
make_manifest.py - 构建并签名 qTox 更新清单（SP 签名信封形式）

将 payload 做确定性编码后交给 update_signing.py 签名，输出签名信封 manifest.json，
并回读验签确认。发布流水线（release.py）调用本工具；也支持手动重建/恢复线上清单。

命令：
  python make_manifest.py build \
      --key <私钥> \
      --payload <payload.json> \
      --out <manifest.json> \
      [--passphrase-file <f>]

  python make_manifest.py verify \
      --pub <公钥> \
      --manifest <manifest.json>

payload.json 结构（即客户端实际解析的内容，须与客户端 schema 完全一致）：
{
  "schema": 2,
  "latest": "2609.21",
  "minSupported": "2608.16",
  "published_at": "2026-09-21T00:00:00Z",
  "releases": [
    {
      "from": "2609.17",
      "to": "2609.21",
      "changelog": "...",
      "platforms": {
        "windows": {
          "fullUrl": "https://...", "fullSize": 123, "fullHash": "<64hex>",
          "diffUrl": "https://...", "diffSize": 45, "diffHash": "<64hex>",
          "diffBaseHash": "<64hex = 本地安装的 exe SHA-256，diff 基于它生成>"
        },
        "linux": { ... }
      }
    }
  ]
}

口令/私钥安全遵循 SP 05-security：私钥位于仓库外，口令不进命令行，
只用交互 / --passphrase-file / 环境变量 QTOX_PASSPHRASE。
"""

import argparse
import json
import subprocess
import sys
import tempfile
import os
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIGN_TOOL = HERE / "update_signing.py"
CONFIG = HERE / "release_config.json"


def load_config_key():
    """从 release_config.json 读取私钥/公钥路径 + 口令文件（若有）。"""
    if not CONFIG.exists():
        return {}, {}
    cfg = json.load(open(CONFIG, encoding="utf-8"))
    keys = {
        "signing_key": cfg.get("signing_key", ""),
        "signing_pub": cfg.get("signing_pub", ""),
        "passphrase_file": cfg.get("signing_passphrase_file", ""),
    }
    return cfg, keys


def canonical_dumps(payload: dict) -> bytes:
    """确定性编码签名 payload。字段排序 + 2 空格缩进，UTF-8。"""
    return json.dumps(payload, ensure_ascii=False, indent=2, sort_keys=True).encode("utf-8")


def cmd_build(args):
    with open(args.payload, "r", encoding="utf-8-sig") as f:
        payload = json.load(f)
    if payload.get("schema") != 2:
        payload = {"schema": 2, **payload}
    canon = canonical_dumps(payload)

    tmp = Path(tempfile.mkstemp(suffix=".payload.json")[1])
    try:
        tmp.write_bytes(canon)
        cmd = [sys.executable, str(SIGN_TOOL), "sign", "--key", args.key, "--payload", str(tmp)]
        if args.passphrase_file:
            cmd += ["--passphrase-file", args.passphrase_file]
        env = dict(os.environ)
        # 优先用 release_config 里的口令文件，其次命令行
        if not args.passphrase_file:
            _c, ks = load_config_key()
            if ks.get("passphrase_file"):
                cmd += ["--passphrase-file", ks["passphrase_file"]]
        res = subprocess.run(cmd, capture_output=True, text=True, env=env)
        if res.returncode != 0:
            print("签名失败:", res.stderr)
            sys.exit(1)
        envelope = json.loads(res.stdout)
    finally:
        try:
            tmp.unlink()
        except OSError:
            pass

    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(envelope, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"签名清单已写出: {out}")

    # 回读验签（发布前自检）
    pub = args.pub
    if not pub:
        _c, ks = load_config_key()
        pub = ks.get("signing_pub")
    if pub:
        vres = subprocess.run(
            [sys.executable, str(SIGN_TOOL), "verify", "--envelope", str(out), "--pub", pub],
            capture_output=True, text=True,
        )
        if vres.returncode != 0:
            print("自检验签失败，禁止发布!", vres.stderr)
            sys.exit(1)
        print("回读验签通过 OK")
    return 0


def cmd_verify(args):
    res = subprocess.run(
        [sys.executable, str(SIGN_TOOL), "verify", "--envelope", args.manifest, "--pub", args.pub],
        capture_output=True, text=True,
    )
    sys.stdout.write(res.stdout)
    sys.stderr.write(res.stderr)
    return res.returncode


def main():
    p = argparse.ArgumentParser(description="构建并签名 qTox 更新清单 (RSA-3072)")
    sub = p.add_subparsers(dest="cmd", required=True)

    b = sub.add_parser("build", help="构建并签名 manifest")
    b.add_argument("--key", required=True, help="私钥 PEM")
    b.add_argument("--payload", required=True, help="payload.json")
    b.add_argument("--out", required=True, help="输出 manifest.json")
    b.add_argument("--passphrase-file")
    b.add_argument("--pub", help="公钥（回读验签自检）")
    b.set_defaults(fn=cmd_build)

    v = sub.add_parser("verify", help="校验 manifest")
    v.add_argument("--pub", required=True)
    v.add_argument("--manifest", required=True)
    v.set_defaults(fn=cmd_verify)

    args = p.parse_args()
    sys.exit(args.fn(args))


if __name__ == "__main__":
    main()
