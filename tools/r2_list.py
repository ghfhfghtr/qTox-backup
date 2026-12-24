# -*- coding: utf-8 -*-
import boto3, json
cfg = json.load(open(r"D:\tox\qTox-master\qTox-master\tools\release_config.json", encoding="utf-8"))
s = boto3.client(
    "s3",
    endpoint_url="https://%s.r2.cloudflarestorage.com" % cfg["account_id"],
    aws_access_key_id=cfg["access_key"],
    aws_secret_access_key=cfg["secret_key"],
    region_name="auto",
)
BUCKET = "tox"
r = s.list_objects_v2(Bucket=BUCKET)
objs = r.get("Contents", [])
print("对象数:", len(objs))
for o in objs:
    print("  %-60s %10.1f MB   ETag=%s" % (o["Key"], o["Size"] / 1e6, o["ETag"]))