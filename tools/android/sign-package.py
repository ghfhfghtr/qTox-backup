"""签名并核验独立安卓测试包；密钥保存在源码和临时构建目录之外。"""
import argparse, hashlib, json, os, re, struct, subprocess, zipfile
import xml.etree.ElementTree as ET
from pathlib import Path
parser=argparse.ArgumentParser()
parser.add_argument("unsigned",type=Path)
parser.add_argument("output",type=Path)
parser.add_argument("--signing-config",type=Path,required=True)
a=parser.parse_args()
root=Path(__file__).resolve().parents[2]
subprocess.run(["python","-X","utf8",str(root/"tools/workspace_guard.py"),"--purpose","build","--build-cache","C:/qtox_Build/android/client/CMakeCache.txt","--require-clean"],cwd=root,check=True)
sdk=Path("C:/qtox_Build/android/toolchain/sdk/build-tools/35.0.0")
java=Path("C:/Program Files/Eclipse Adoptium/jdk-21.0.11.10-hotspot/bin/java.exe")
secret=json.loads(a.signing_config.read_text(encoding="utf-8"))
env=os.environ.copy();env["QTOX_ANDROID_STOREPASS"]=secret["password"]
logs=Path("C:/qtox_Build/maintenance/android-apk")
aligned=Path("C:/qtox_Build/android/aligned-release.apk")
subprocess.run([str(sdk/"zipalign.exe"),"-P","16","-f","4",str(a.unsigned),str(aligned)],check=True)
a.output.parent.mkdir(parents=True,exist_ok=True)
signer=[str(java),"-jar",str(sdk/"lib/apksigner.jar")]
subprocess.run(signer+["sign","--ks",secret["keystore"],"--ks-key-alias",secret["alias"],"--ks-pass","env:QTOX_ANDROID_STOREPASS","--key-pass","env:QTOX_ANDROID_STOREPASS","--out",str(a.output),str(aligned)],env=env,check=True)
r=subprocess.run(signer+["verify","--verbose","--print-certs",str(a.output)],check=True,capture_output=True)
(logs/"apk-signature.txt").write_bytes(r.stdout)
subprocess.run([str(sdk/"zipalign.exe"),"-c","-P","16","4",str(a.output)],check=True)
r=subprocess.run([str(sdk/"aapt.exe"),"dump","badging",str(a.output)],capture_output=True,check=True)
(logs/"apk-badging.txt").write_bytes(r.stdout)
assert b"sdkVersion:'29'" in r.stdout and b"targetSdkVersion:'35'" in r.stdout
assert b"native-code: 'arm64-v8a'" in r.stdout
manifest=ET.parse(root/'platform/android/mobile/AndroidManifest.xml').getroot()
android='{http://schemas.android.com/apk/res/android}'
package=re.search(rb"package: name='([^']+)' versionCode='([0-9]+)' versionName='([^']+)'",r.stdout)
assert package and package[1].decode()==manifest.attrib['package'],'APK package mismatch'
assert package[2].decode()==manifest.attrib[android+'versionCode'],'Stale Android manifest versionCode'
assert package[3].decode()==manifest.attrib[android+'versionName'],'Stale Android manifest versionName'
permissions=subprocess.check_output([str(sdk/'aapt.exe'),'dump','permissions',str(a.output)])
(logs/'apk-permissions.txt').write_bytes(permissions)
for permission in manifest.findall('uses-permission'):
 assert permission.attrib[android+'name'].encode() in permissions,'Missing Android permission'

system={"libc.so","libm.so","libdl.so","liblog.so","libandroid.so","libz.so","libOpenSLES.so","libEGL.so","libGLESv2.so","libmediandk.so","libcamera2ndk.so","libjnigraphics.so","libvulkan.so"}
readelf=Path("C:/qtox_Build/android/toolchain/sdk/ndk/27.2.12479018/toolchains/llvm/prebuilt/windows-x86_64/bin/llvm-readelf.exe")
checked=[]
with zipfile.ZipFile(a.output) as z:
 assert z.testzip() is None
 dex=b''.join(z.read(n) for n in z.namelist() if n.endswith('.dex'))
 for source in (root/'platform/android/mobile/src').rglob('*.java'):
  text=source.read_text(encoding='utf-8');namespace=re.search(r'package\s+([\w.]+)\s*;',text)
  assert namespace and ('L'+namespace[1].replace('.','/')+'/'+source.stem+';').encode() in dex,('Missing installer Java class',source.name)

 libs={Path(n).name:n for n in z.namelist() if n.startswith("lib/") and n.endswith(".so")}
 assert "libqtox_arm64-v8a.so" in libs
 assert any("ZXing-LICENSE.txt" in n for n in z.namelist()), "QR decoder license missing"
 identity=json.loads(Path("C:/qtox_Build/android/client/update-build.json").read_text())
 binary=z.read(libs["libqtox_arm64-v8a.so"])
 assert identity["git"].encode("utf-16-le") in binary,"APK native source identity mismatch"
 assert identity["build"].encode("utf-16-le") in binary,"APK build identity mismatch"
 for name,entry in libs.items():
  assert entry.startswith("lib/arm64-v8a/")
  assert "stub" not in name.lower()
  data=z.read(entry);assert data[:5]==b"\x7fELF\x02" and struct.unpack_from("<H",data,18)[0]==183
  off=struct.unpack_from("<Q",data,32)[0];size,count=struct.unpack_from("<HH",data,54)
  for i in range(count):
   h=off+i*size
   if struct.unpack_from("<I",data,h)[0]==1:assert struct.unpack_from("<Q",data,h+48)[0]>=16384,name
  probe=Path("C:/qtox_Build/android/verify-library.so");probe.write_bytes(data)
  deps=subprocess.check_output([str(readelf),"-d",str(probe)],text=True)
  missing=set(re.findall(r"Shared library: \[(.*?)\]",deps))-libs.keys()-system
  assert not missing,(name,missing)
  checked.append(name)
 probe.unlink(missing_ok=True)
record={"file":str(a.output),"bytes":a.output.stat().st_size,"sha256":hashlib.sha256(a.output.read_bytes()).hexdigest(),"commit":json.loads(Path("C:/qtox_Build/android/client/update-build.json").read_text())["git"],"tooling_commit":subprocess.check_output(["git","rev-parse","HEAD"],cwd=root,text=True).strip(),"libraries_checked":checked,"minimum_android":29,"target_android":35,"device_tested":False,"package":package[1].decode(),"version_code":int(package[2]),"installer_class_verified":True}
(logs/"apk-verification.json").write_text(json.dumps(record,ensure_ascii=False,indent=2),encoding="utf-8")
print(json.dumps({k:v for k,v in record.items() if k!="libraries_checked"},ensure_ascii=False))
