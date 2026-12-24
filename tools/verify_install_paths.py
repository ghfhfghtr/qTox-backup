from pathlib import Path
import subprocess,json,winreg,uuid,os
project=Path(__file__).resolve().parent.parent
workspace='stable' if project==Path('D:/tox/qTox-master/qTox-master') else 'development' if project==Path('D:/tox/qTox-development') else None
assert workspace,'Unknown workspace'
root=Path('C:/qtox_Build')/workspace/'tests/install-path-fixture';root.mkdir(parents=True,exist_ok=True)
hive='Software\\qToxMaintenanceFixture\\'+uuid.uuid4().hex
source=project/'platform/windows/installupgrade.nsh'
nsi=r'''Unicode True
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!define REG_ROOT HKCU
!define UNINSTALL_PATH "@HIVE@\Uninstall"
!define REG_APP_PATH "@HIVE@\AppPath"
!define QTOX_UPDATE_INSTALL_DIR "@ROOT@\default"
Name "qTox isolated path test"
OutFile "@ROOT@\fixture.exe"
InstallDir "@ROOT@\default"
RequestExecutionLevel user
SilentInstall silent
!include "@SOURCE@"
Section
 FileOpen $R0 "@ROOT@\result.txt" w
 FileWriteUTF16LE $R0 "$INSTDIR"
 FileClose $R0
SectionEnd
'''.replace('@ROOT@',str(root)).replace('@HIVE@',hive).replace('@SOURCE@',str(source))
(root/'fixture.nsi').write_text(nsi,encoding='utf-8')
res=subprocess.run(['C:/Program Files (x86)/NSIS/makensis.exe',str(root/'fixture.nsi')],capture_output=True)
Path('C:/qtox_Build/maintenance/stable-install-fixture-build.log').write_bytes(res.stdout+res.stderr)
assert res.returncode==0,'fixture installer did not compile'
def seed(folder):
 path=root/folder/'bin/qtox.exe';path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(b'isolated fixture');return path.parent.parent
old=seed('original custom');explicit=seed('中文 自定义目录')
result={}
try:
 with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER,hive+'\\Uninstall',0,winreg.KEY_WRITE|winreg.KEY_WOW64_64KEY) as k:winreg.SetValueEx(k,'InstallLocation',0,winreg.REG_SZ,str(old))
 for name,args,expected in [('explicit-unicode',' /S /D='+str(explicit),root/'default'),('registered-custom',' /S',root/'default')]:
  command='"'+str(root/'fixture.exe')+'"'+args
  run=subprocess.run(command,shell=False,timeout=20);assert run.returncode==0
  actual=(root/'result.txt').read_bytes().decode('utf-16-le').lstrip('\ufeff')
  assert Path(actual)==expected,(name,actual,str(expected))
  result[name]=str(expected)
 with winreg.OpenKey(winreg.HKEY_CURRENT_USER,hive+'\\Uninstall',0,winreg.KEY_WRITE|winreg.KEY_WOW64_64KEY) as k:winreg.SetValueEx(k,'InstallLocation',0,winreg.REG_SZ,str(root/'missing'))
 with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER,hive+'\\AppPath',0,winreg.KEY_WRITE|winreg.KEY_WOW64_64KEY) as k:winreg.SetValueEx(k,'',0,winreg.REG_SZ,str(old/'bin/qtox.exe'))
 run=subprocess.run('"'+str(root/'fixture.exe')+'" /S',shell=False,timeout=20);assert run.returncode==0
 actual=(root/'result.txt').read_bytes().decode('utf-16-le').lstrip('\ufeff');assert Path(actual)==root/'default'
 result['app-path-fallback']=actual
finally:
 for name in ['Uninstall','AppPath','']:
  try:winreg.DeleteKeyEx(winreg.HKEY_CURRENT_USER,hive+('\\'+name if name else ''),winreg.KEY_WOW64_64KEY)
  except FileNotFoundError:pass
Path('C:/qtox_Build/maintenance/stable-install-path-proof.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
print(json.dumps(result,ensure_ascii=False))
