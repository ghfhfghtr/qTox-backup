#!/usr/bin/env python3
"""
upload_r2.py - 上传文件到 Cloudflare R2
用法: python upload_r2.py <local_file> <r2_key> [--content-type type]
"""
import argparse
import hashlib
import hmac
import os
import sys
from datetime import datetime, timezone

try:
    import requests
except ImportError:
    print("pip install requests")
    sys.exit(1)

ACCOUNT_ID = "c637f316b1b4d26da3c27c3ca7e4914a"
ACCESS_KEY_ID = ""  # 需要 R2 API Token 的 Access Key
SECRET_ACCESS_KEY = ""  # 需要 R2 API Token 的 Secret Key
BUCKET = "tox"
PUBLIC_URL = "https://tox.ccwu.cc"


def sign_s3_v4(method, url, headers, access_key, secret_key, region="auto", payload_hash=None):
    """AWS Signature V4 signing"""
    for k in list(headers.keys()):
        headers[k.lower()] = headers.pop(k)

    now = datetime.now(timezone.utc)
    date_stamp = now.strftime("%Y%m%d")
    amz_date = now.strftime("%Y%m%dT%H%M%SZ")

    headers["x-amz-date"] = amz_date
    if payload_hash:
        headers["x-amz-content-sha256"] = payload_hash

    # Canonical request
    parsed = url.split("/", 3)
    canonical_uri = "/" + parsed[3] if len(parsed) > 3 else "/"
    canonical_querystring = ""
    host = parsed[2]

    signed_headers_list = sorted(k.lower() for k in headers)
    canonical_headers = ""
    for k in signed_headers_list:
        canonical_headers += f"{k}:{headers[k]}\n"

    signed_headers = ";".join(signed_headers_list)
    canonical_request = f"{method}\n{canonical_uri}\n{canonical_querystring}\n{canonical_headers}\n{signed_headers}\n{payload_hash or 'UNSIGNED-PAYLOAD'}"

    # String to sign
    credential_scope = f"{date_stamp}/{region}/s3/aws4_request"
    string_to_sign = f"AWS4-HMAC-SHA256\n{amz_date}\n{credential_scope}\n{hashlib.sha256(canonical_request.encode()).hexdigest()}"

    # Signing key
    def sign(key, msg):
        return hmac.new(key, msg.encode(), hashlib.sha256).digest()

    k_date = sign(("AWS4" + secret_key).encode(), date_stamp)
    k_region = sign(k_date, region)
    k_service = sign(k_region, "s3")
    k_signing = sign(k_service, "aws4_request")

    signature = hmac.new(k_signing, string_to_sign.encode(), hashlib.sha256).hexdigest()

    auth_header = f"AWS4-HMAC-SHA256 Credential={access_key}/{credential_scope}, SignedHeaders={signed_headers}, Signature={signature}"
    headers["Authorization"] = auth_header
    return headers


def upload_file(local_path, r2_key, content_type="application/octet-stream", access_key="", secret_key=""):
    if not access_key or not secret_key:
        print("错误: 需要设置 R2_ACCESS_KEY 和 R2_SECRET_KEY 环境变量")
        print("  在 Cloudflare Dashboard → R2 → 管理 R2 API 令牌 中创建")
        sys.exit(1)

    with open(local_path, "rb") as f:
        data = f.read()

    payload_hash = hashlib.sha256(data).hexdigest()
    url = f"https://{ACCOUNT_ID}.r2.cloudflarestorage.com/{BUCKET}/{r2_key}"

    headers = {
        "Host": f"{ACCOUNT_ID}.r2.cloudflarestorage.com",
        "Content-Type": content_type,
    }

    headers = sign_s3_v4("PUT", url, headers, access_key, secret_key, payload_hash=payload_hash)

    resp = requests.put(url, headers=headers, data=data)
    if resp.status_code in (200, 201):
        print(f"✓ 上传成功: {PUBLIC_URL}/{r2_key} ({len(data)} bytes)")
        return True
    else:
        print(f"✗ 上传失败 ({resp.status_code}): {resp.text[:200]}")
        return False


def main():
    parser = argparse.ArgumentParser(description="上传文件到 Cloudflare R2")
    parser.add_argument("local_path", help="本地文件路径")
    parser.add_argument("r2_key", help="R2 对象键 (如 releases/2608.30/qtox.exe)")
    parser.add_argument("--content-type", default="application/octet-stream")
    args = parser.parse_args()

    access_key = os.environ.get("R2_ACCESS_KEY", "")
    secret_key = os.environ.get("R2_SECRET_KEY", "")

    upload_file(args.local_path, args.r2_key, args.content_type, access_key, secret_key)


if __name__ == "__main__":
    main()
