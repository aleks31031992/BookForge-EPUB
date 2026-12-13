import json, subprocess, sys, tempfile, zipfile
from pathlib import Path
root=Path(__file__).parents[1]
with tempfile.TemporaryDirectory() as d:
    source=Path(d)/"source.epub"; target=Path(d)/"target.epub"
    container='<?xml version="1.0"?><container xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf"/></rootfiles></container>'
    opf='<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0"><manifest><item id="nav" href="navigation.xhtml" properties="nav" media-type="application/xhtml+xml"/><item id="chapter" href="chapter.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="chapter"/></spine></package>'
    nav='<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><body><nav epub:type="toc"><ul><li><a href="chapter.xhtml">Chapter</a></li></ul></nav></body></html>'
    with zipfile.ZipFile(source,"w") as z:
        z.writestr("mimetype","application/epub+zip",compress_type=zipfile.ZIP_STORED)
        z.writestr("META-INF/container.xml",container)
        z.writestr("OEBPS/content.opf",opf)
        z.writestr("OEBPS/navigation.xhtml",nav)
        z.writestr("OEBPS/chapter.xhtml","<html xmlns='http://www.w3.org/1999/xhtml'><head/><body><p>Text</p></body></html>")
    result=subprocess.run([sys.executable,str(root/"tools"/"epub_export_pipeline.py"),str(source),str(target)],capture_output=True,text=True,check=True)
    assert '"NAV005"' in result.stdout
    with zipfile.ZipFile(target) as z:
        assert "<ol>" in z.read("OEBPS/navigation.xhtml").decode()
print("export pipeline regression passed")
