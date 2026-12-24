# -*- coding: utf-8 -*-
# 列出并中止所有进行中的 multipart 上传残片
import boto3, json, sys
cfg = json.load(open(r"D:\tox\qTox-master\qTox-master\tools\release_config.json", encoding="utf-8"))
s = boto3.client(
    "s3",
    endpoint_url="https://%s.r2.cloudflarestorage.com" % cfg["account_id"],
    aws_access_key_id=cfg["access_key"],
    aws_secret_access_key=cfg["secret_key"],
    region_name="auto",
)
BUCKET = "tox"
uploads = s.list_multipart_uploads(Bucket=BUCKET)
ups = uploads.get("Uploads", [])
print("进行中的 multipart 上传:", len(ups))
for u in ups:
    print("  key=", u["Key"], "  uploadId=", u["UploadId"], "  init=", u.get("Initiated"))

if "--abort" in sys.argv:
    for u in ups:
        s.abort_multipart_upload(Bucket=BUCKET, Key=u["Key"], UploadId=u["UploadId"])
        print("  已中止:", u["Key"])
    print("DONE")