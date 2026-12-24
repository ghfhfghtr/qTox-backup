#!/usr/bin/env python3
"""Build relocatable inference runtime only; never reads/downloads model files."""
import sys,os,json,zlib,struct,zipfile,subprocess,hashlib,shutil
from pathlib import Path
platform='windows-x64' if os.name=='nt' else 'linux-x64'
base=Path('C:/qtox_Build/development/staging/voice-runtime') if os.name=='nt' else Path('/root/qtox-workspaces/development/staging/voice-runtime')
base.mkdir(parents=True,exist_ok=True)
entries={}
def add(source,name,executable=False):
 source=Path(source)
 if source.is_file(): entries[name]=(source.read_bytes(),executable)
def tree(source,prefix,exclude=()):
 source=Path(source)
 for p in sorted(source.rglob('*')):
  rel=p.relative_to(source)
  if not p.is_file() or '__pycache__' in rel.parts or any(x in rel.parts for x in exclude):continue
  if p.suffix in ['.pyc','.pyo','.a','.lib']:continue
  add(p,prefix+'/'+rel.as_posix(),p.suffix=='.so')
if os.name=='nt':
 home=Path(sys.base_prefix)
 stdzip=base/'python313.zip'
 with zipfile.ZipFile(stdzip,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as archive:
  for p in sorted((home/'Lib').rglob('*')):
   rel=p.relative_to(home/'Lib')
   if not p.is_file() or any(x in rel.parts for x in ['site-packages','__pycache__','test','tests','tkinter','idlelib','ensurepip','venv']):continue
   if p.suffix in ['.pyc','.pyo']:continue
   archive.write(p,rel.as_posix())
 add(stdzip,'python313.zip')
 for name in ['python.exe','python313.dll','python3.dll','vcruntime140.dll','vcruntime140_1.dll','LICENSE.txt']:add(home/name,name,True)
 tree(home/'DLLs','DLLs',('tcl','tk'))
 site=home/'Lib/site-packages'
 for name in ['numpy','numpy.libs','onnxruntime','flatbuffers','packaging','coloredlogs','humanfriendly']:
  tree(site/name,'Lib/site-packages/'+name,('tests','test','transformers','quantization','tools','datasets'))
 for p in site.glob('*dist-info'):
  if any(p.name.lower().startswith(n) for n in ['numpy-','onnxruntime-','flatbuffers-','packaging-','coloredlogs-','humanfriendly-']):
   tree(p,'Lib/site-packages/'+p.name)
 entries['python313._pth']=(b'python313.zip\nDLLs\nLib/site-packages\n',False)
 executable='python.exe'
else:
 site=base/'packages'
 if not (site/'onnxruntime').is_dir():
  subprocess.run([sys.executable,'-m','pip','install','--target',str(site),'--no-cache-dir','--no-compile','--only-binary=:all:','numpy','onnxruntime'],check=True)
 home=Path('/usr/lib/python'+str(sys.version_info.major)+'.'+str(sys.version_info.minor))
 add(Path(sys.executable).resolve(),'bin/python3',True)
 tree(home,'lib/'+home.name,('test','tests','tkinter','idlelib','ensurepip','venv','__pycache__'))
 tree(site,'lib/'+home.name+'/site-packages',('tests','test','transformers','quantization','tools','datasets','bin'))
 libraries={}
 for source in [Path(sys.executable).resolve()]+list(home.glob('lib-dynload/*.so'))+list(site.rglob('*.so')):
  text=subprocess.run(['ldd',str(source)],capture_output=True,text=True).stdout
  for line in text.splitlines():
   if '=>' not in line:continue
   dest=line.split('=>',1)[1].strip().split(' ',1)[0]
   if not dest.startswith('/'):continue
   lib=Path(dest)
   if lib.name.startswith(('libc.so','libm.so','libpthread.so','libdl.so','librt.so','ld-linux')):continue
   libraries[lib.name]=lib
 for name,lib in libraries.items():add(lib,'lib/'+name,True)
 for license in Path('/usr/share/doc').glob('python3.11*/copyright'):add(license,'licenses/'+license.parent.name+'.txt')
 entries['bin/python3._pth']=(('../lib/'+home.name+'\n../lib/'+home.name+'/lib-dynload\n../lib/'+home.name+'/site-packages\n').encode(),False)
 executable='bin/python3'
manifest=[];compressed=[]
for name,(data,execute) in sorted(entries.items()):
 payload=struct.pack('>I',len(data))+zlib.compress(data,6)
 manifest.append({'path':name,'size':len(data),'compressed':len(payload),'executable':execute})
 compressed.append(payload)
header=json.dumps(manifest,separators=(',',':')).encode()
output=base/(platform+'-v1.qvr')
with output.open('wb') as f:
 f.write(b'QTVR1\n'+struct.pack('>I',len(header))+header)
 for data in compressed:f.write(data)
sha=hashlib.sha256(output.read_bytes()).hexdigest()
proof={'platform':platform,'path':str(output),'sha256':sha,'size':output.stat().st_size,'unpackedSize':sum(x['size'] for x in manifest),'files':len(manifest),'executable':executable}
evidence=Path('C:/qtox_Build/maintenance') if os.name=='nt' else Path('/mnt/c/qtox_Build/maintenance')
# Verify relocation using a separate directory, never global Python modules.
test=base/'relocation-test';test.mkdir(exist_ok=True)
for name,(data,execute) in entries.items():
 p=test/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(data)
 if execute:p.chmod(0o755)
env=os.environ.copy()
for key in ['PYTHONHOME','PYTHONPATH','VIRTUAL_ENV']:env.pop(key,None)
if os.name!='nt':env['LD_LIBRARY_PATH']=str(test/'lib')
result=subprocess.run([str(test/executable),'-I','-c','import numpy,onnxruntime;print(numpy.__version__,onnxruntime.__version__)'],env=env,capture_output=True,text=True)
if result.returncode:raise RuntimeError('Relocation test failed: '+result.stderr[-2000:])
proof['relocationVerified']=True
(evidence/('voice-runtime-'+platform+'.json')).write_text(json.dumps(proof,indent=2),encoding='utf-8')
print(json.dumps(proof),result.stdout)
shutil.rmtree(test)
