#!/usr/bin/env python3
"""Publish an isolated signed Android release; never downloads remote APK bytes."""
import argparse,base64,hashlib,json,re,subprocess,sys,time
import requests
from urllib.parse import urlparse
from pathlib import Path
import boto3
from botocore.config import Config
from botocore.exceptions import ClientError
from cryptography.hazmat.primitives import serialization
from release_policy import package_key, primary_key, require_upgrade
ROOT=Path(__file__).resolve().parents[2]
def run(*args):subprocess.run([sys.executable,*map(str,args)],cwd=ROOT,check=True)
def dump(path,value):path.write_text(json.dumps(value,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
def main():
 p=argparse.ArgumentParser(description=__doc__)
 for name in ('apk','verification','config','out'):p.add_argument('--'+name,type=Path,required=True)
 for name in ('version','build'):p.add_argument('--'+name,required=True)
 p.add_argument('--publish',action='store_true');a=p.parse_args()
 run('tools/workspace_guard.py','--purpose','publish','--channel','android','--require-clean','--build-cache','C:/qtox_Build/android/client/CMakeCache.txt')
 a.out.mkdir(parents=True,exist_ok=True)
 cfg=json.loads(a.config.read_text(encoding='utf-8-sig'))
 public=Path(cfg['signing_pub']).read_bytes()
 try:key=serialization.load_pem_public_key(public)
 except ValueError:key=serialization.load_der_public_key(public)
 der=key.public_bytes(serialization.Encoding.DER,serialization.PublicFormat.SubjectPublicKeyInfo)
 header=(ROOT/'src/net/update_public_key.h').read_text(encoding='utf-8-sig').split('kQtoxUpdatePublicKeyDerBase64',1)[1].split(';',1)[0]
 assert der==base64.b64decode(''.join(re.findall(r'"([A-Za-z0-9+/=]+)"',header))),'Signing public key mismatch'
 expected='Android-qtox-v'+a.version+'-arm64.apk';assert a.apk.name==expected
 apk_key=package_key(a.version,a.build)
 url='https://tox.ccwu.cc/'+apk_key
 run('tools/android/make-update-payload.py','--apk',a.apk,'--verification',a.verification,'--version',a.version,'--build',a.build,'--url',url,'--out',a.out/'payload.json')
 payload=json.loads((a.out/'payload.json').read_text(encoding='utf-8'));artifact=payload['releases'][0]['platforms']['android']
 run('tools/make_manifest.py','build','--key',cfg['signing_key'],'--pub',cfg['signing_pub'],'--passphrase-file',cfg['signing_passphrase_file'],'--payload',a.out/'payload.json','--out',a.out/'manifest.json')
 if not a.publish:print('Dry run PASS: signed Android-only manifest prepared');return
 s3=boto3.client('s3',endpoint_url='https://'+cfg['account_id']+'.r2.cloudflarestorage.com',aws_access_key_id=cfg['access_key'],aws_secret_access_key=cfg['secret_key'],region_name='auto',config=Config(connect_timeout=30,read_timeout=300,retries={'max_attempts':4,'mode':'standard'}))
 bucket='tox'
 def get(key):
  try:return s3.get_object(Bucket=bucket,Key=key)['Body'].read(1048577)
  except ClientError as e:
   if e.response['Error']['Code'] in ('NoSuchKey','404'):return None
   raise
 def head(key):
  try:return s3.head_object(Bucket=bucket,Key=key)
  except ClientError as e:
   if e.response['Error']['Code'] in ('NoSuchKey','404'):return None
   raise
 def put(key,data):
  assert key.startswith('android/')
  s3.put_object(Bucket=bucket,Key=key,Body=data,ContentType='application/json',CacheControl='no-store, max-age=0')
  assert get(key)==data,'JSON readback mismatch: '+key
 desktop_keys=('manifest.json','manifest-v2.json','update-baseline.json','release-index.json','update_paused.json')
 desktop_before={k:(head(k) or {}).get('ETag') for k in desktop_keys}
 small_keys=('android/manifest.json','android/manifest-v2.json','android/update-baseline.json','android/release-index.json','android/update_paused.json')
 previous={k:get(k) for k in small_keys};dump(a.out/'remote-before.json',{k:base64.b64encode(v).decode() if v else None for k,v in previous.items()})
 sys.path.insert(0,str(ROOT/'tools'))
 import update_signing
 old_manifest=previous['android/manifest-v2.json'] or previous['android/manifest.json']
 old_payload=None
 if old_manifest:
  verified=update_signing.verify_envelope(json.loads(old_manifest),key)
  if not verified:raise RuntimeError('Existing Android manifest signature is invalid')
  old_payload=json.loads(verified)
 require_upgrade(old_payload,a.version,a.build,artifact['versionCode'])
 with a.apk.open('rb') as f:md5=hashlib.file_digest(f,'md5').hexdigest()
 existing=head(apk_key)
 if existing:assert existing['ContentLength']==artifact['fullSize'] and existing['ETag'].strip('"')==md5,'Immutable APK key already has other bytes'
 else:
  with a.apk.open('rb') as f:s3.put_object(Bucket=bucket,Key=apk_key,Body=f,ContentLength=artifact['fullSize'],ContentMD5=base64.b64encode(bytes.fromhex(md5)).decode(),ContentType='application/vnd.android.package-archive',CacheControl='public, max-age=31536000, immutable',Metadata={'sha256':artifact['fullHash'],'version':a.version,'build':a.build})
 remote=head(apk_key);assert remote['ContentLength']==artifact['fullSize'] and remote['ETag'].strip('"')==md5
 assert remote.get('Metadata',{}).get('sha256')==artifact['fullHash']
 # Root is the user-facing copy; clients always download the immutable shared build copy.
 root_key=primary_key(a.version,a.build)
 root_head=head(root_key)
 if root_head and (root_head['ContentLength']!=artifact['fullSize'] or root_head['ETag'].strip('"')!=md5):
  if not old_payload:raise RuntimeError('Cannot replace an unrecognized Android root package')
  old_artifact=old_payload['releases'][0]['platforms']['android']
  if root_head.get('Metadata',{}).get('sha256')!=old_artifact['fullHash']:
   raise RuntimeError('Android root package does not match previous signed release')
  old_url=urlparse(old_artifact['fullUrl'])
  if old_url.netloc!='tox.ccwu.cc' or old_url.path.lstrip('/')==root_key:
   raise RuntimeError('Previous update still references mutable root; migrate it to builds first')
  old_backup=head(old_url.path.lstrip('/'))
  if not old_backup or old_backup['ContentLength']!=old_artifact['fullSize'] or old_backup.get('Metadata',{}).get('sha256')!=old_artifact['fullHash']:
   raise RuntimeError('Previous immutable Android package is missing or mismatched')
 if not root_head or root_head['ContentLength']!=artifact['fullSize'] or root_head['ETag'].strip('"')!=md5:
  s3.copy_object(Bucket=bucket,Key=root_key,CopySource={'Bucket':bucket,'Key':apk_key},Metadata={'sha256':artifact['fullHash'],'version':a.version,'build':a.build},MetadataDirective='REPLACE',ContentType='application/vnd.android.package-archive',CacheControl='no-cache, must-revalidate')
 root_head=head(root_key)
 if root_head['ContentLength']!=artifact['fullSize'] or root_head['ETag'].strip('"')!=md5:raise RuntimeError('Android root copy mismatch')
 def public_request(method,key):
  for attempt in range(5):
   try:
    response=requests.request(method,'https://tox.ccwu.cc/'+key,timeout=30,allow_redirects=False)
    response.raise_for_status()
    if response.status_code != 200:raise RuntimeError('Unexpected public HTTP status: '+str(response.status_code))
    return response
   except Exception:
    if attempt==4:raise
    time.sleep(2)
 for k in (root_key,apk_key):
  response=public_request('HEAD',k)
  if int(response.headers.get('Content-Length','-1'))!=artifact['fullSize'] or response.headers.get('ETag','').strip('"').lower()!=md5:raise RuntimeError('Public Android package mismatch: '+k)
 for k in small_keys:
  if get(k)!=previous[k]:raise RuntimeError('Android entry changed during preparation: '+k)
 def baseline(key):
  old=previous[key];value=json.loads(old) if old else {'schema':1,'versions':{}}
  value.update(latest=a.version,build=a.build);value.setdefault('versions',{})[a.version]={'build':a.build,'platforms':{'android':artifact}}
  return (json.dumps(value,ensure_ascii=False,indent=2)+'\n').encode()
 pending={'android/update-baseline.json':baseline('android/update-baseline.json'),'android/release-index.json':baseline('android/release-index.json'),'android/manifest-v2.json':(a.out/'manifest.json').read_bytes(),'android/manifest.json':(a.out/'manifest.json').read_bytes(),'android/update_paused.json':b'{"paused":false}'}
 written=[]
 try:
  for k,v in pending.items():written.append(k);put(k,v)
  for k in desktop_keys:assert (head(k) or {}).get('ETag')==desktop_before[k],'Desktop entry changed during Android release'
  for k in ('android/manifest.json','android/manifest-v2.json'):
   public=public_request('GET',k).content
   if public!=(a.out/'manifest.json').read_bytes() or not update_signing.verify_envelope(json.loads(public),key):raise RuntimeError('Public Android manifest not verified: '+k)
 except Exception:
  for k in reversed(written):
   if previous[k] is None:s3.delete_object(Bucket=bucket,Key=k)
   else:put(k,previous[k])
  raise
 report={'version':a.version,'build':a.build,'url':url,'sha256':artifact['fullHash'],'bytes':artifact['fullSize'],'versionCode':artifact['versionCode'],'r2_etag':md5,'remote_apk_downloaded':False,'desktop_entries_unchanged':True,'manifests_verified':True,'device_online_install_verified':False}
 dump(a.out/'published.json',report);print(json.dumps(report,ensure_ascii=False))
if __name__=='__main__':main()
