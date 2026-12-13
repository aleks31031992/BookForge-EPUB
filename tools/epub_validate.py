#!/usr/bin/env python3
from __future__ import annotations
import argparse
import json
import os
import posixpath
import re
import shutil
import subprocess
import zipfile
from xml.etree import ElementTree as ET

def diagnostic(level, code, path, line, message):
    return {"level": level, "code": code, "file": path, "line": line, "message": message}

def line_number(text, position):
    return text.count("\n", 0, max(0, position)) + 1

def local_name(tag):
    return tag.rsplit("}", 1)[-1]

def css_url(value):
    match = re.search(r"""url\(\s*["']?([^"')]+)""", value, re.I)
    return match.group(1).strip() if match else None

def inspect_epub(path):
    findings = []
    try:
        with zipfile.ZipFile(path) as archive:
            names = set(archive.namelist())
            if "mimetype" not in names:
                findings.append(diagnostic("error", "BF001", "mimetype", 1, "EPUB must contain a mimetype member"))
            elif archive.read("mimetype") != b"application/epub+zip":
                findings.append(diagnostic("error", "BF002", "mimetype", 1, "mimetype must be exactly application/epub+zip"))
            if "META-INF/container.xml" not in names:
                findings.append(diagnostic("error", "BF003", "META-INF/container.xml", 1, "Missing EPUB container.xml"))

            for name in sorted(names):
                lower_name = name.lower()
                if lower_name.endswith((".xhtml", ".html", ".htm")):
                    text = archive.read(name).decode("utf-8", "replace")
                    try:
                        root = ET.fromstring(text)
                    except ET.ParseError as error:
                        line = getattr(error, "position", (1, 0))[0]
                        findings.append(diagnostic("error", "BF010", name, line, f"XML parse error: {error}"))
                        continue

                    for match in re.finditer(r"""<meta\b[^>]*>""", text, re.I):
                        tag = match.group(0)
                        name_match = re.search(r"""\bname\s*=\s*["']viewport["']""", tag, re.I)
                        content_match = re.search(r"""\bcontent\s*=\s*["']([^"']*)["']""", tag, re.I)
                        if name_match and content_match and re.search(r"""\bwidth\s*=\s*-\s*\d""", content_match.group(1), re.I):
                            findings.append(diagnostic("warning", "BF021", name, line_number(text, match.start()), "Viewport width is negative"))

                    search_from = 0
                    for parent in root.iter():
                        if local_name(parent.tag) != "p":
                            continue
                        for child in list(parent):
                            if local_name(child.tag) != "ul":
                                continue
                            pattern = re.compile(r"""<p\b[^>]*>\s*<ul\b""", re.I)
                            match = pattern.search(text, search_from)
                            position = match.start() if match else 0
                            findings.append(diagnostic("error", "BF022", name, line_number(text, position), "ul is a direct child of p, which is invalid XHTML content model"))
                            search_from = max(position + 1, search_from)

                if lower_name.endswith(".css"):
                    text = archive.read(name).decode("utf-8", "replace")
                    for match in re.finditer(r"""@font-face\s*\{([^}]*)\}""", text, re.I | re.S):
                        block = match.group(1)
                        line = line_number(text, match.start())
                        family = re.search(r"""font-family\s*:\s*([^;]+)""", block, re.I)
                        source = re.search(r"""src\s*:\s*([^;]+)""", block, re.I)
                        if not family or not family.group(1).strip().strip("'\""):
                            findings.append(diagnostic("warning", "BF023", name, line, "font-face declaration has an empty font-family"))
                        if not source:
                            findings.append(diagnostic("warning", "BF024", name, line, "font-face declaration has no src"))
                        else:
                            reference = css_url(source.group(1))
                            if reference and not reference.startswith(("http:", "https:", "data:")):
                                target = posixpath.normpath(posixpath.join(posixpath.dirname(name), reference))
                                if target not in names:
                                    findings.append(diagnostic("warning", "BF025", name, line, f"font-face src references missing EPUB member {target}"))

            try:
                ET.fromstring(archive.read("META-INF/container.xml"))
            except (KeyError, ET.ParseError) as error:
                findings.append(diagnostic("error", "BF011", "META-INF/container.xml", 1, f"XML parse error: {error}"))
    except (OSError, zipfile.BadZipFile) as error:
        findings.append(diagnostic("error", "BF000", str(path), 1, f"Cannot open EPUB: {error}"))
    return findings

def run_external(path):
    executable = os.environ.get("BOOKFORGE_EPUB_VALIDATOR") or shutil.which("flightcrew") or shutil.which("epubcheck")
    if not executable:
        return [], None
    try:
        result = subprocess.run([executable, str(path)], capture_output=True, text=True, timeout=120)
        lines = (result.stdout + "\n" + result.stderr).splitlines()
        level = "error" if result.returncode else "info"
        return [diagnostic(level, "EXT", str(path), 1, line) for line in lines if line.strip()], executable
    except (OSError, subprocess.SubprocessError) as error:
        return [diagnostic("warning", "BF900", str(path), 1, f"External validator failed: {error}")], executable

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("epub")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--external", action="store_true")
    arguments = parser.parse_args()
    findings = inspect_epub(arguments.epub)
    tool = "bookforge-internal"
    if arguments.external:
        external_findings, external_tool = run_external(arguments.epub)
        findings.extend(external_findings)
        if external_tool:
            tool = external_tool
    report = {"tool": tool, "diagnostics": findings, "ok": not any(item["level"] == "error" for item in findings)}
    if arguments.json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
    else:
        print(f"{tool}: {'OK' if report['ok'] else 'FAILED'}")
        for item in findings:
            print(f"{item['level'].upper()} {item['file']}:{item['line']} {item['code']} {item['message']}")
    return 0 if report["ok"] else 2

if __name__ == "__main__":
    raise SystemExit(main())
