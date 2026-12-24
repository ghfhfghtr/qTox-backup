#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
update_maintenance.py - qTox 更新维护/暂停开关管理

管理远端 `update_paused.json`（与客户端 updatecheck.cpp 读取格式一致：
是否暂停 + 原因 + 时间戳）。维护只是操作控制，不是安全撤回；真正的恶意
撤回仍需：签名清单切换 + 对象隔离 + 发布更高修复版本（见 SP 06-pitfalls 22/10）。

用法：
  python update_maintenance.py status                 # 查看当前状态
  python update_maintenance.py pause  --reason "..."  # 暂停更新
  python update_maintenance.py resume                 # 恢复更新

对象:   update_paused.json
        {"paused": true/false, "reason": "..", "updated_at": "..",
         "message": "给普通用户的提示(可选)"}
"""

import argparse
import json
import sys
import os
from datetime import datetime, timezone
from pathlib import Path

import boto3


CONFIG = Path(__file__).resolve().parent / "release_config.json"
BUCKET = "tox"
KEY = "update_paused.json"


def get_s3():
    cfg = json.load(open(CONFIG, encoding="utf-8"))
    return boto3.client(
        "s3",
        endpoint_url="https://%s.r2.cloudflarestorage.com" % cfg["account_id"],
        aws_access_key_id=cfg["access_key"],
        aws_secret_access_key=cfg["secret_key"],
        region_name="auto",
    ), cfg


def read_current(s3):
    try:
        resp = s3.get_object(Bucket=BUCKET, Key=KEY)
        return json.loads(resp["Body"].read())
    except s3.exceptions.ClientError:
        return None


def write(s3, obj):
    body = json.dumps(obj, ensure_ascii=False, indent=2).encode("utf-8")
    s3.put_object(Bucket=BUCKET, Key=KEY, Body=body,
                  ContentType="application/json", CacheControl="public, max-age=60")
    print("已写入 %s/%s" % (BUCKET, KEY))
    print(json.dumps(obj, ensure_ascii=False, indent=2))


def cmd_status(args):
    s3, _ = get_s3()
    cur = read_current(s3)
    if cur is None:
        print("未找到 update_paused.json（默认未暂停）")
        return 0
    print(json.dumps(cur, ensure_ascii=False, indent=2))
    return 0


def cmd_pause(args):
    s3, _ = get_s3()
    now = datetime.now(timezone.utc).isoformat()
    cur = read_current(s3) or {}
    cur.update({
        "paused": True,
        "reason": args.reason or cur.get("reason", ""),
        "message": args.message or cur.get("message", ""),
        "updated_at": now,
    })
    write(s3, cur)
    return 0


def cmd_resume(args):
    s3, _ = get_s3()
    cur = read_current(s3)
    if cur is None:
        cur = {}
    cur.update({
        "paused": False,
        "reason": args.reason or "",
        "message": args.message or "",
        "updated_at": datetime.now(timezone.utc).isoformat(),
    })
    write(s3, cur)
    return 0


def main():
    p = argparse.ArgumentParser(description="qTox 更新维护/暂停开关")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("status")
    s.set_defaults(fn=cmd_status)
    pa = sub.add_parser("pause")
    pa.add_argument("--reason")
    pa.add_argument("--message")
    pa.set_defaults(fn=cmd_pause)
    r = sub.add_parser("resume")
    r.add_argument("--reason")
    r.add_argument("--message")
    r.set_defaults(fn=cmd_resume)
    args = p.parse_args()
    sys.exit(args.fn(args))


if __name__ == "__main__":
    main()
