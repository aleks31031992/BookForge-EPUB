#!/usr/bin/env python3
"""Repair and validate EPUB3 navigation without overwriting the source."""
from __future__ import annotations
import argparse
import zipfile
from xml.etree import ElementTree as ET

EPUB_NS = "http://www.idpf.org/2007/ops"

def repair(source, target):
    with zipfile.ZipFile(source) as zin, zipfile.ZipFile(target, "w") as zout:
        for info in zin.infolist():
            data = zin.read(info.filename)
            if info.filename.endswith(("navigation.xhtml", "nav.xhtml")):
                root = ET.fromstring(data)
                navs = [node for node in root.iter() if node.tag.rsplit("}", 1)[-1] == "nav" and node.attrib.get(f"{{{EPUB_NS}}}type") == "toc"]
                if not navs:
                    raise ValueError("No EPUB3 toc nav element found")
                for nav in navs:
                    lists = [child for child in list(nav) if child.tag.rsplit("}", 1)[-1] in ("ul", "ol")]
                    if len(lists) != 1:
                        raise ValueError("TOC nav must contain exactly one list")
                    if lists[0].tag.rsplit("}", 1)[-1] == "ul":
                        lists[0].tag = "ol"
                data = ET.tostring(root, encoding="utf-8", xml_declaration=True)
            zout.writestr(info, data)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("source")
    parser.add_argument("target")
    args = parser.parse_args()
    repair(args.source, args.target)

if __name__ == "__main__":
    main()
