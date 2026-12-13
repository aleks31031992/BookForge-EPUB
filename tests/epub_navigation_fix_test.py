import tempfile, zipfile, subprocess, sys
from pathlib import Path
root=Path(__file__).parents[1]
with tempfile.TemporaryDirectory() as d:
    src=Path(d)/"source.epub"; dst=Path(d)/"fixed.epub"
    nav='<?xml version="1.0"?><html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><body><nav epub:type="toc"><ul><li><a href="main.xhtml">Main</a></li></ul></nav></body></html>'
    with zipfile.ZipFile(src,"w") as z: z.writestr("navigation.xhtml",nav)
    subprocess.run([sys.executable,str(root/"tools"/"epub_navigation_fix.py"),str(src),str(dst)],check=True)
    with zipfile.ZipFile(dst) as z:
        assert "<ol>" in z.read("navigation.xhtml").decode()
print("navigation repair regression passed")
