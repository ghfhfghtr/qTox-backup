"""安卓磁盘路径转换不得改变任何 Qt 资源标识。"""
import sys,posixpath,xml.etree.ElementTree as E
from pathlib import Path
def resource_names(path):
    result=set()
    for section in E.parse(path).getroot():
        prefix=section.attrib.get("prefix","").strip("/")
        for file in section:
            name=file.attrib.get("alias",file.text or "").strip("/")
            key="/"+posixpath.normpath("/".join(part for part in (prefix,name) if part)).lstrip("/")
            if key in result:raise RuntimeError("Duplicate resource identity: "+key)
            result.add(key)
    return result
original=resource_names(sys.argv[1]);generated=resource_names(sys.argv[2])
assert original==generated,{"missing":sorted(original-generated)[:8],"unexpected":sorted(generated-original)[:8]}
assert "/img/icons/256x256/qtox.png" in generated
print("Android resource identities verified:",len(generated))
