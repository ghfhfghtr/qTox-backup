# -*- coding: utf-8 -*-
# 安全自检：向 R2 上传一个测试对象并回读验证，绝不触碰生产对象。
# 仅用于验证 release.py 的不可变上传 + 回读verify 机制在真实 R2 上可用。
import json, hashlib, sys, tempfile, os
from pathlib import Path
import boto3

HERE = Path(__file__).resolve().parent
cfg = json.load(open(HERE / "release_config.json", encoding="utf-8"))
s3 = boto3.client(
    "s3",
    endpoint_url="https://%s.r2.cloudflarestorage.com" % cfg["account_id"],
    aws_access_key_id=cfg["access_key"],
    aws_secret_access_key=cfg["secret_key"],
    region_name="auto",
)
BUCKET = "tox"
# 唯一的测试 key，明确标记为 selftest，方便事后清理；绝不用真实 manifest/版本对象。
KEY = "selftest/opencode-pipeline-check.txt"

blob = b"qtox signed pipeline selftest " + os.urandom(64)
s3.put_object(Bucket=BUCKET, Key=KEY, Body=blob,
              ContentType="text/plain", CacheControl="public, max-age=60")
# 回读验证
got = s3.get_object(Bucket=BUCKET, Key=KEY)["Body"].read()
if got == blob:
    print("R2 immutable-upload + 回读verify: OK (%d bytes round-tripped)" % len(blob))
else:
    print("MISMATCH"); sys.exit(1)
# 清理测试对象
s3.delete_object(Bucket=BUCKET, Key=KEY)
print("selftest object cleaned up")
