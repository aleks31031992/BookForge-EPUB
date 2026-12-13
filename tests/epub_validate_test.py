import json, subprocess, sys, tempfile, zipfile
from pathlib import Path
root=Path(__file__).parents[1]
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/"v017.epub"
 x='''<?xml version="1.0"?><html xmlns="http://www.w3.org/1999/xhtml"><head><meta name="viewport" content="width=-1,height=1"/><style>@font-face { font-style: normal; }</style></head><body><p>bad<ul><li>x</li></ul></p></body></html>'''
 with zipfile.ZipFile(p,"w") as z:
  z.writestr("mimetype","application/epub+zip",compress_type=zipfile.ZIP_STORED)
  z.writestr("META-INF/container.xml","<container/>")
  z.writestr("OEBPS/cover.xhtml",x)
 r=subprocess.run([sys.executable,str(root/"tools"/"epub_validate.py"),str(p),"--json"],capture_output=True,text=True)
 assert r.returncode==2, r.stdout+r.stderr
 codes={d["code"] for d in json.loads(r.stdout)["diagnostics"]}
 assert {"BF021","BF022","BF023"}<=codes, codes
print("epub validator regression passed")
