#!/usr/bin/env python3
"""离线生成安卓专属更新 payload；不上传、不签名、不修改桌面更新基线。"""
import argparse,hashlib,json,re,zipfile
from pathlib import Path
from release_policy import is_allowed_package_url
p=argparse.ArgumentParser()
p.add_argument('--apk',type=Path,required=True)
p.add_argument('--verification',type=Path,required=True)
p.add_argument('--url',required=True)
p.add_argument('--version',required=True)
p.add_argument('--build',required=True)
p.add_argument('--out',type=Path,required=True)
a=p.parse_args()
version=a.version.removeprefix('v')
if not re.fullmatch(r'[0-9]{4}\.[0-9]{2}',version) or not re.fullmatch(r'[0-9]{10,14}',a.build):p.error('版本或构建编号无效')
if not is_allowed_package_url(a.url,version,a.build):p.error('安卓 APK 地址必须位于指定根目录或对应构建备份目录')
record=json.loads(a.verification.read_text(encoding='utf-8-sig'))
if record.get('package')!='io.github.qtox.android' or not record.get('installer_class_verified'):p.error('缺少安卓清单和安装器核验记录')
with a.apk.open('rb') as source: digest=hashlib.file_digest(source,'sha256').hexdigest()
if digest!=record.get('sha256') or a.apk.stat().st_size!=record.get('bytes'):p.error('APK 与签名核验记录不匹配')
with zipfile.ZipFile(a.apk) as archive:
    if not any(name.startswith('lib/arm64-v8a/') for name in archive.namelist()) or 'AndroidManifest.xml' not in archive.namelist():p.error('不是已核验的 ARM64 安卓包')
payload={'schema':2,'latest':version,'build':a.build,'channel':'stable','releases':[{'from':'*','to':version,'build':a.build,'platforms':{'android':{'artifactType':'android-apk','installMode':'package','versionCode':record['version_code'],'fullUrl':a.url,'fullSize':a.apk.stat().st_size,'fullHash':digest}}}]}
a.out.parent.mkdir(parents=True,exist_ok=True)
a.out.write_text(json.dumps(payload,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
print('Android-only payload prepared; publication has not occurred.')
