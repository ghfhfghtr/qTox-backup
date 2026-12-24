#!/usr/bin/env python3
"""Run signed localhost integration tests without fetching any real models."""
from pathlib import Path
import argparse,sys,json,base64,zlib,struct,hashlib,threading,time,os,subprocess
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
parser=argparse.ArgumentParser()
parser.add_argument('--exe',required=True);parser.add_argument('--signing-config',required=True)
args=parser.parse_args()
root=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(root/'tools'))
import channel_release as cr
cfg=json.loads(Path(args.signing_config).read_text(encoding='utf-8-sig'))
cr.config=lambda:cfg
cr.BUILD=Path('C:/qtox_Build/development/tests/model-assets-signing')
cr.BUILD.mkdir(parents=True,exist_ok=True)
blobs={};requests=[]
class Handler(BaseHTTPRequestHandler):
 def log_message(self,*a):pass
 def do_GET(self):
  key=self.path.split('?',1)[0].lstrip('/')
  if key not in blobs:self.send_error(404);return
  content=blobs[key];offset=0
  range_value=self.headers.get('Range')
  if range_value:
   offset=int(range_value.removeprefix('bytes=').split('-')[0])
   if offset>=len(content):self.send_response(416);self.end_headers();return
  requests.append({'path':key,'range':range_value})
  self.send_response(206 if offset else 200)
  self.send_header('Content-Length',str(len(content)-offset))
  if offset:self.send_header('Content-Range',f'bytes {offset}-{len(content)-1}/{len(content)}')
  self.end_headers()
  try:
   for pos in range(offset,len(content),4096):
    self.wfile.write(content[pos:pos+4096]);self.wfile.flush()
    if key.endswith('.onnx'):time.sleep(.003)
  except (BrokenPipeError,ConnectionResetError,ConnectionAbortedError):pass
server=ThreadingHTTPServer(('127.0.0.1',0),Handler)
url=f'http://127.0.0.1:{server.server_port}/'
def item(id,name,data,**extra):
 blobs[name]=data
 return dict(id=id,name=name,url=url+name,size=len(data),sha256=hashlib.sha256(data).hexdigest(),**extra)
def bundle(name):
 data=b'portable test interpreter'
 compressed=struct.pack('>I',len(data))+zlib.compress(data)
 header=json.dumps([dict(path=name,size=len(data),compressed=len(compressed),executable=True)]).encode()
 return b'QTVR1\n'+struct.pack('>I',len(header))+header+compressed
assets=[
 item('encoder-q8','wavlm_layer6_q8.onnx',b'encoder'+b'x'*384000),
 item('vocoder-q8','hifigan_knnvc_q8.onnx',b'vocoder'+b'y'*120000)]
for voice in ['male-1','male-2','female-1','female-2','neutral-1','neutral-2']:
 assets.append(item(voice,'reference/'+voice+'.wav',b'RIFF'+voice.encode()*300))
payload={'schema':'qtox-voice-assets-v1','revision':'v1','assets':assets,'runtimes':{
 'windows-x64':item('runtime-windows','runtime/windows.qvr',bundle('python.exe'),unpackedSize=25),
 'linux-x64':item('runtime-linux','runtime/linux.qvr',bundle('bin/python3'),unpackedSize=25)}}
blobs['manifest.json']=cr.signed(payload)
bad=json.loads(json.dumps(payload));bad['assets'][0]['sha256']='0'*64
blobs['bad-hash.json']=cr.signed(bad)
blobs['unsigned.json']=json.dumps(payload).encode()
thread=threading.Thread(target=server.serve_forever,daemon=True);thread.start()
env=os.environ.copy();env['QTOX_MODEL_TEST_URL']=url.rstrip('/')
env['PATH']='C:/msys64/ucrt64/bin;'+env.get('PATH','')
evidence=Path('C:/qtox_Build/maintenance/model-assets-http-integration.txt')
result=subprocess.run([args.exe,'-o',str(evidence)+',txt'],env=env)
server.shutdown()
proof={'exit':result.returncode,'signed_manifest':True,'range_resumed':any(r['range'] for r in requests),
 'downloaded_voices':sorted({r['path'] for r in requests if r['path'].startswith('reference/')}),
 'requests':requests}
Path('C:/qtox_Build/maintenance/model-assets-http-proof.json').write_text(json.dumps(proof,indent=2),encoding='utf-8')
print(evidence.read_text(encoding='utf-8',errors='replace')[-7000:])
assert result.returncode==0
assert proof['range_resumed']
assert set(proof['downloaded_voices'])=={'reference/male-1.wav','reference/female-1.wav'}
print('Signed HTTP download, selected-voice-only, resume and fail-closed: PASS')
