#!/usr/bin/env python3
"""Publish voice assets only. Never changes release/update manifests or deletes objects."""
from pathlib import Path
import argparse,json,sys,hashlib,struct
import requests
import channel_release as channels
import release
def main():
 parser=argparse.ArgumentParser()
 parser.add_argument('--config',required=True)
 parser.add_argument('--windows-runtime',required=True)
 parser.add_argument('--linux-runtime',required=True)
 parser.add_argument('--evidence',required=True)
 args=parser.parse_args()
 cfg=json.loads(Path(args.config).read_text(encoding='utf-8-sig'))
 channels.config=lambda:cfg;release.CONFIG_FILE=Path(args.config)
 channels.BUILD=Path(args.evidence)/'voice-manifest-signing'
 channels.BUILD.mkdir(parents=True,exist_ok=True)
 release.load_config();s3=release.get_s3()
 base='https://tox.ccwu.cc/'
 assets=[]
 names=['wavlm_layer6_q8.onnx','hifigan_knnvc_q8.onnx']+[
  'reference/'+v+'.wav' for v in ['male-1','male-2','female-1','female-2','neutral-1','neutral-2']]
 for i,name in enumerate(names):
  key='models/voice-changer/v1/'+name
  dest=s3.head_object(Bucket='tox',Key=key);original=s3.head_object(Bucket='session',Key=key)
  assert dest['ContentLength']==original['ContentLength'] and dest['ETag']==original['ETag'],'source/copy mismatch'
  sha=dest['Metadata'].get('sha256','')
  assert len(sha)==64
  id=['encoder-q8','vocoder-q8'][i] if i<2 else Path(name).stem
  assets.append(dict(id=id,name=name,size=dest['ContentLength'],sha256=sha,url=base+key))
 runtimes={}
 for platform,path in [('windows-x64',Path(args.windows_runtime)),('linux-x64',Path(args.linux_runtime))]:
  with path.open('rb') as f:
   assert f.read(6)==b'QTVR1\n'
   count=struct.unpack('>I',f.read(4))[0];assert count<2*1024*1024
   entries=json.loads(f.read(count));unpacked=sum(e['size'] for e in entries)
  size=path.stat().st_size;sha=hashlib.sha256(path.read_bytes()).hexdigest()
  validation=json.loads((Path(args.evidence)/('voice-runtime-'+platform+'.json')).read_text(encoding='utf-8'))
  assert validation.get('relocationVerified') is True and validation.get('sha256')==sha,'Runtime relocation has not been verified'
  name='runtime/'+platform+'-'+sha[:16]+'.qvr'
  key='models/voice-changer/v1/'+name
  try:head=s3.head_object(Bucket='tox',Key=key)
  except s3.exceptions.ClientError as e:
   if e.response['Error']['Code'] not in ['404','NoSuchKey']:raise
   head=None
  if not head:
   s3.upload_file(str(path),'tox',key,ExtraArgs={'ContentType':'application/octet-stream',
    'CacheControl':'public, max-age=31536000, immutable','Metadata':{'sha256':sha}},Config=release.MULTIPART_CONFIG)
   head=s3.head_object(Bucket='tox',Key=key)
  assert head['ContentLength']==size and head['Metadata'].get('sha256')==sha
  parts=[]
  with path.open('rb') as f:
   for block in iter(lambda:f.read(16*1024*1024),b''):parts.append(hashlib.md5(block).digest())
  expected=(hashlib.md5(b''.join(parts)).hexdigest()+'-'+str(len(parts))) if size>=16*1024*1024 else hashlib.md5(path.read_bytes()).hexdigest()
  assert head['ETag'].strip('"')==expected,'runtime remote integrity mismatch'
  runtimes[platform]=dict(id='runtime-'+platform,name=name,url=base+key,size=size,sha256=sha,unpackedSize=unpacked)
 payload=dict(schema='qtox-voice-assets-v1',revision='v1',assets=assets,runtimes=runtimes)
 raw=channels.signed(payload);key='models/voice-changer/manifest-v1.json'
 channels.put_small(s3,key,raw)
 # Read only the small signed catalog. Never download full model objects.
 remote=requests.get(base+key,headers={'Cache-Control':'no-cache'},timeout=60)
 remote.raise_for_status();assert channels.verified(remote.content)==payload
 checked=[]
 for a in assets+list(runtimes.values()):
  with requests.get(a['url'],headers={'Range':'bytes=0-31','Accept-Encoding':'identity'},stream=True,timeout=60) as response:
   response.raise_for_status()
   assert response.status_code==206 and response.headers.get('Content-Range')==f"bytes 0-31/{a['size']}"
   assert len(response.raw.read(32))==32
  checked.append(dict(url=a['url'],size=a['size'],sha256=a['sha256'],range=True))
 evidence=Path(args.evidence);evidence.mkdir(parents=True,exist_ok=True)
 (evidence/'voice-online-assets-proof.json').write_text(json.dumps(dict(manifest=base+key,payload=payload,objects=checked,
  session_preserved=True,release_manifests_changed=False),indent=2),encoding='utf-8')
 print(json.dumps({'manifest':base+key,'windows_initial_bytes':128485008+420044+runtimes['windows-x64']['size'],
  'linux_initial_bytes':128485008+420044+runtimes['linux-x64']['size'],'objects_checked':len(checked),
  'session_preserved':True,'release_manifests_changed':False},indent=2))
if __name__=='__main__':main()
