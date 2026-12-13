#!/usr/bin/env python3
"""BookForge EPUB export validation and safe EPUB3 navigation repair."""
from __future__ import annotations
import argparse
import json
import posixpath
import zipfile
from xml.etree import ElementTree as ET

EPUB = "http://www.idpf.org/2007/ops"

def issue(level, code, file, message):
    return {"level": level, "code": code, "file": file, "message": message}

def validate_and_export(source, target):
    findings = []
    with zipfile.ZipFile(source) as zin:
        names = set(zin.namelist())
        if "META-INF/container.xml" not in names:
            findings.append(issue("error", "OPF001", "META-INF/container.xml", "Missing container.xml"))
            return findings
        container = ET.fromstring(zin.read("META-INF/container.xml"))
        rootfile = next((e for e in container.iter() if e.tag.rsplit("}", 1)[-1] == "rootfile"), None)
        if rootfile is None or not rootfile.attrib.get("full-path"):
            findings.append(issue("error", "OPF002", "META-INF/container.xml", "No OPF rootfile declared"))
            return findings
        opf_path = rootfile.attrib["full-path"]
        if opf_path not in names:
            findings.append(issue("error", "OPF003", opf_path, "Declared OPF file is missing"))
            return findings
        opf = ET.fromstring(zin.read(opf_path))
        manifest = {}
        for item in opf.iter():
            if item.tag.rsplit("}", 1)[-1] == "item":
                manifest[item.attrib.get("id", "")] = item.attrib.get("href", "")
        spine_ids = [e.attrib.get("idref", "") for e in opf.iter() if e.tag.rsplit("}", 1)[-1] == "itemref"]
        for item_id in spine_ids:
            if item_id not in manifest:
                findings.append(issue("error", "OPF004", opf_path, f"spine idref {item_id} is missing from manifest"))
        nav_ids = [item_id for item_id, href in manifest.items() if href.split("#", 1)[0].lower().endswith(("nav.xhtml", "navigation.xhtml"))]
        if not nav_ids:
            findings.append(issue("error", "NAV001", opf_path, "Manifest has no navigation document"))
        for item_id in nav_ids:
            nav_path = posixpath.normpath(posixpath.join(posixpath.dirname(opf_path), manifest[item_id]))
            if nav_path not in names:
                findings.append(issue("error", "NAV002", nav_path, "Navigation document is missing"))
                continue
            root = ET.fromstring(zin.read(nav_path))
            navs = [e for e in root.iter() if e.tag.rsplit("}", 1)[-1] == "nav" and e.attrib.get(f"{{{EPUB}}}type") == "toc"]
            if len(navs) != 1:
                findings.append(issue("error", "NAV003", nav_path, "EPUB3 TOC must contain exactly one nav epub:type=\"toc\""))
            else:
                lists = [e for e in list(navs[0]) if e.tag.rsplit("}", 1)[-1] in ("ul", "ol")]
                if len(lists) != 1:
                    findings.append(issue("error", "NAV004", nav_path, "TOC nav must contain exactly one direct list"))
                elif lists[0].tag.rsplit("}", 1)[-1] == "ul":
                    findings.append(issue("warning", "NAV005", nav_path, "TOC nav uses ul and will be converted to ol"))
        with zipfile.ZipFile(target, "w") as zout:
            for info in zin.infolist():
                data = zin.read(info.filename)
                if info.filename in names and info.filename.lower().endswith(("nav.xhtml", "navigation.xhtml")):
                    root = ET.fromstring(data)
                    for nav in root.iter():
                        if nav.tag.rsplit("}", 1)[-1] == "nav" and nav.attrib.get(f"{{{EPUB}}}type") == "toc":
                            for child in list(nav):
                                if child.tag.rsplit("}", 1)[-1] == "ul":
                                    child.tag = "ol"
                    data = ET.tostring(root, encoding="utf-8", xml_declaration=True)
                zout.writestr(info, data)
    return findings

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source")
    parser.add_argument("target")
    args = parser.parse_args()
    findings = validate_and_export(args.source, args.target)
    print(json.dumps({"findings": findings, "ok": not any(x["level"] == "error" for x in findings)}, ensure_ascii=False, indent=2))
    return 0 if any(x["level"] == "error" for x in findings) else 0

if __name__ == "__main__":
    raise SystemExit(main())
