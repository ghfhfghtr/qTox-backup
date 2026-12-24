#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
update_signing.py - qTox 更新签名核心（RSA-3072 + SHA-256）

设计对齐 self-update-pipeline-template（SP）安全方案，但针对 qTox 单主程序
模型做精简：
  - 只签 manifest 信封（发布文件的真实性由 manifest 内的 SHA-256 保证）。
  - 先验签 manifest，再信任其中的 URL/大小/SHA-256（verify-before-trust）。
  - 私钥只保存在发布机私有目录，用强口令加密（openssl 加密 PEM）。

命令：
  python update_signing.py gen-key --key <path> [--pub <path>]
      生成新的 3072 位 RSA 私钥（口令交互或 --passphrase-file）。
  python update_signing.py pub --key <path> [--passphrase-file <f>] [--out <der-or-pem>]
      导出公钥（DER/PEM）。用于生成客户端内置头。
  python update_signing.py c-header --key <path> [--passphrase-file <f>] [--out header.h]
      按客户端内置公钥头格式输出（DER base64 字节数组）。
  python update_signing.py sign --key <path> --payload <json> [--passphrase-file <f>]
      对 payload 生成 {schema,payload,signature} 信封并打印 JSON。
  python update_signing.py verify --envelope <json> [--pub <path>|--pub-pem <stdin>]
      校验信封签名，合法则回显 payload。退出码 0=合法，1=非法/失败。
  python update_signing.py fingerprint --pub <path>
      打印公钥指纹（SHA-256，仅日志/审计，不泄露机密）。

依赖：pip install cryptography

安全注意事项（见 SP 05-security.md）：
  - 私钥路径必须位于仓库外。
  - 口令通过交互或 --passphrase-file / stdin 输入，绝不进命令行。
  - 发布日志只记录公钥指纹，不记录私钥内容。
"""

import argparse
import base64
import json
import sys
import getpass
import tempfile
import os

try:
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import padding, rsa
    from cryptography.exceptions import InvalidSignature
except ImportError:
    print("错误: 需要 cryptography: pip install cryptography")
    sys.exit(1)

SCHEMA = 2
# PKCS#1 v1.5 + SHA-256：与客户端 OpenSSL RSA_verify 默认一致。
PADDING = padding.PKCS1v15()
HASH_ALG = hashes.SHA256()


# ---------- 私有口令获取（不进命令行） ----------

def read_passphrase_file(path):
    with open(path, "r", encoding="utf-8") as f:
        val = f.read().strip()
    if not val:
        print("错误: 口令文件为空", file=sys.stderr)
        sys.exit(1)
    return val.encode("utf-8")


def prompt_passphrase(confirm=False):
    pw = getpass.getpass("私钥口令 (不显示): ").encode("utf-8")
    if confirm:
        pw2 = getpass.getpass("再次输入确认: ").encode("utf-8")
        if pw != pw2:
            print("错误: 两次口令不一致", file=sys.stderr)
            sys.exit(1)
    if not pw:
        print("错误: 口令不能为空", file=sys.stderr)
        sys.exit(1)
    return pw


def resolve_passphrase(args, confirm=False):
    """优先级: --passphrase-file > 环境变量 QTOX_PASSPHRASE > 交互。"""
    if getattr(args, "passphrase_file", None):
        return read_passphrase_file(args.passphrase_file)
    env = os.environ.get("QTOX_PASSPHRASE")
    if env:
        return env.encode("utf-8")
    return prompt_passphrase(confirm=confirm)


# ---------- 密钥 ----------

def load_private_key(path, passphrase=None):
    with open(path, "rb") as f:
        data = f.read()
    try:
        return serialization.load_pem_private_key(data, password=passphrase or None)
    except Exception as e:
        print(f"错误: 无法加载私钥 {path}: {e}", file=sys.stderr)
        sys.exit(1)


def get_public_der(key):
    return key.public_key().public_bytes(
        serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo
    )


def key_fingerprint(pub_der):
    h = hashes.Hash(HASH_ALG)
    h.update(pub_der)
    return h.finalize().hex()


def build_envelope(payload_bytes, key):
    sig = key.sign(payload_bytes, PADDING, HASH_ALG)
    envelope = {
        "schema": SCHEMA,
        "payload": base64.b64encode(payload_bytes).decode("ascii"),
        "signature": base64.b64encode(sig).decode("ascii"),
    }
    return envelope


def verify_envelope(envelope, pub_key):
    """校验信封。成功返回 payload 字节，失败抛异常/返回 None。"""
    try:
        schema = envelope.get("schema")
        if schema != SCHEMA:
            print(f"错误: 未知 schema {schema!r}（只接受 {SCHEMA}）", file=sys.stderr)
            return None
        payload = base64.b64decode(envelope.get("payload") or "", validate=True)
        sig = base64.b64decode(envelope.get("signature") or "", validate=True)
    except Exception as e:
        print(f"错误: 信封字段非法: {e}", file=sys.stderr)
        return None
    try:
        pub_key.verify(sig, payload, PADDING, HASH_ALG)
        return payload
    except InvalidSignature:
        return None
    except Exception as e:
        print(f"错误: 验签失败: {e}", file=sys.stderr)
        return None


# ---------- 子命令 ----------

def cmd_gen_key(args):
    if os.path.exists(args.key):
        print(f"错误: 私钥已存在 {args.key}（不覆盖，避免破坏现有信任）", file=sys.stderr)
        sys.exit(1)
    os.makedirs(os.path.dirname(os.path.abspath(args.key)) or ".", exist_ok=True)
    pw = resolve_passphrase(args, confirm=True)
    key = rsa.generate_private_key(public_exponent=65537, key_size=3072)
    pem = key.private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8,
        serialization.BestAvailableEncryption(pw),
    )
    with open(args.key, "wb") as f:
        f.write(pem)
    os.chmod(args.key, 0o600) if os.name != "nt" else None
    print(f"私钥已生成: {args.key}")
    if args.pub:
        pub = key.public_key().public_bytes(
            serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo
        )
        with open(args.pub, "wb") as f:
            f.write(pub)
        print(f"公钥已导出: {args.pub}")
    print(f"公钥指纹: {key_fingerprint(get_public_der(key))}")


def cmd_pub(args):
    pw = resolve_passphrase(args)
    key = load_private_key(args.key, pw)
    der = get_public_der(key)
    if args.out:
        ext = os.path.splitext(args.out)[1].lower()
        with open(args.out, "wb") as f:
            if ext == ".pem":
                f.write(key.public_key().public_bytes(
                    serialization.Encoding.PEM,
                    serialization.PublicFormat.SubjectPublicKeyInfo))
            else:
                f.write(der)
        print(f"公钥已导出: {args.out}")
    else:
        sys.stdout.buffer.write(der)


def cmd_verify_pub(args):
    """load pub from --pub or stdin pen/pem for verify."""
    if args.pub:
        with open(args.pub, "rb") as f:
            data = f.read()
        try:
            return serialization.load_der_public_key(data)
        except Exception:
            return serialization.load_pem_public_key(data)
    print("错误: verify 需要 --pub（或 --pub-pem 从 stdin）", file=sys.stderr)
    sys.exit(1)


def cmd_sign(args):
    with open(args.payload, "rb") as f:
        payload = f.read()
    # 确保 payload 是合法 JSON（确定性编码在调用方完成）
    json.loads(payload.decode("utf-8"))
    pw = resolve_passphrase(args)
    key = load_private_key(args.key, pw)
    env = build_envelope(payload, key)
    sys.stdout.write(json.dumps(env, ensure_ascii=False))
    sys.stdout.write("\n")


def cmd_verify(args):
    with open(args.envelope, "r", encoding="utf-8") as f:
        env = json.load(f)
    pub = cmd_verify_pub(args)
    payload = verify_envelope(env, pub)
    if payload is None:
        print("验签失败: 签名非法或数据被篡改", file=sys.stderr)
        sys.exit(1)
    sys.stdout.buffer.write(payload)
    sys.stdout.write("\n")
    print("验签通过", file=sys.stderr)
    sys.exit(0)


def cmd_c_header(args):
    """生成客户端内置公钥头文件（DER 的 base64 多行字符串字面量）。"""
    pw = resolve_passphrase(args)
    key = load_private_key(args.key, pw)
    der = get_public_der(key)
    b64 = base64.b64encode(der).decode("ascii")
    lines = [b64[i:i + 76] for i in range(0, len(b64), 76)]
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write("/* SPDX-License-Identifier: GPL-3.0-or-later */\n")
            f.write("/* WARNING: 由 tools/update_signing.py c-header 自动生成, 请勿手改. */\n")
            f.write("#pragma once\n\n")
            f.write("// 公钥指纹 (SHA-256): %s\n" % key_fingerprint(der))
            f.write("// base64 拆分为相邻字符串字面量, C/C++ 自动拼接为单个字节串.\n")
            f.write('static const char kQtoxUpdatePublicKeyDerBase64[] =\n')
            for ln in lines:
                f.write('    "%s"\n' % ln)
            f.write("    ;\n")
        print(f"内置公钥头已生成: {args.out}")
    else:
        for ln in lines:
            print(ln)


def cmd_fingerprint(args):
    with open(args.pub, "rb") as f:
        data = f.read()
    try:
        pub = serialization.load_der_public_key(data)
    except Exception:
        pub = serialization.load_pem_public_key(data)
    print(key_fingerprint(pub.public_bytes(
        serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)))


def main():
    p = argparse.ArgumentParser(description="qTox 更新签名工具 (RSA-3072 + SHA-256)")
    sub = p.add_subparsers(dest="cmd", required=True)

    g = sub.add_parser("gen-key", help="生成新 3072 位 RSA 私钥")
    g.add_argument("--key", required=True)
    g.add_argument("--pub")
    g.add_argument("--passphrase-file")
    g.set_defaults(fn=cmd_gen_key)

    g = sub.add_parser("pub", help="导出公钥")
    g.add_argument("--key", required=True)
    g.add_argument("--out")
    g.add_argument("--passphrase-file")
    g.set_defaults(fn=cmd_pub)

    g = sub.add_parser("c-header", help="生成客户端内置公钥头")
    g.add_argument("--key", required=True)
    g.add_argument("--out")
    g.add_argument("--passphrase-file")
    g.set_defaults(fn=cmd_c_header)

    g = sub.add_parser("sign", help="对 payload 生成签名信封")
    g.add_argument("--key", required=True)
    g.add_argument("--payload", required=True)
    g.add_argument("--passphrase-file")
    g.set_defaults(fn=cmd_sign)

    g = sub.add_parser("verify", help="校验信封")
    g.add_argument("--envelope", required=True)
    g.add_argument("--pub")
    g.set_defaults(fn=cmd_verify)

    g = sub.add_parser("fingerprint", help="打印公钥指纹")
    g.add_argument("--pub", required=True)
    g.set_defaults(fn=cmd_fingerprint)

    args = p.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
