#!/usr/bin/env python3
from __future__ import annotations
import argparse, json, os, posixpath, re, shutil, subprocess, zipfile
from xml.etree import ElementTree as ET

def diag(level, code, path, line, message):
    return {"level": level, "code": code, "file": path, "line": line, "message": message}

def line_of(text, needle, start=0):
    pos = text.find(needle, start)
    return text.count("\n", 0, max(0, pos)) + 1

def local_name(tag):
    return tag.rsplit("}", 1)[-1]

def css_url(value):
    start = value.lower().find("url(")
    if start < 0: return None
    token = value[start + 4:].strip().lstrip(""'")
    return token.split(""", 1)[0].split("'", 1)[0].split(")", 1)[0].strip()
    return match.group(1) if match else None

def internal(path):
    out = []
    try:
        with zipfile.ZipFile(path) as z:
            names = set(z.namelist())
            if "mimetype" not in names:
                out.append(diag("error", "BF001", "mimetype", 1, "EPUB must contain a mimetype member"))
            elif z.read("mimetype") != b"application/epub+zip":
                out.append(diag("error", "BF002", "mimetype", 1, "mimetype must be exactly application/epub+zip"))
            if "META-INF/container.xml" not in names:
                out.append(diag("error", "BF003", "META-INF/container.xml", 1, "Missing EPUB container.xml"))
            for name in sorted(names):
                if not name.lower().endswith((".xhtml", ".html", ".htm")):
                    continue
                text = z.read(name).decode("utf-8", "replace")
                try:
                    root = ET.fromstring(text)
                except ET.ParseError as e:
                    out.append(diag("error", "BF010", name, getattr(e, "position", (1, 0))[0], f"XML parse error: {e}"))
                    continue
                for m in re.finditer(r"<meta\b[^>]*>", text, re.I):
                    tag = m.group(0)
                    if re.search(r"\bname\s*=\s*["']viewport["']", tag, re.I):
                        content = re.search(r"\bcontent\s*=\s*["']([^"']*)["']", tag, re.I)
                        if content and re.search(r"\bwidth\s*=\s*-\s*\d", content.group(1), re.I):
                            out.append(diag("warning", "BF021", name, line_of(text, tag), "Viewport width is negative; review for device compatibility"))
                search_from = 0
                for parent in root.iter():
                    if local_name(parent.tag) != "p":
                        continue
                    for child in list(parent):
                        if local_name(child.tag) == "ul":
    start = value.lower().find("url(")
    if start < 0: return None
    token = value[start + 4:].strip().lstrip(""'")
    return token.split(""", 1)[0].split("'", 1)[0].split(")", 1)[0].strip()
                            start = search_from + (match.start() if match else 0)
                            out.append(diag("error", "BF022", name, line_of(text, "<p", start), "ul is a direct child of p, which is invalid XHTML content model"))
                            search_from = max(start + 1, search_from)
            for name in sorted(names):
                if not name.lower().endswith(".css"):
                    continue
                text = z.read(name).decode("utf-8", "replace")
                for m in re.finditer(r"@font-face\s*\{([^}]*)\}", text, re.I | re.S):
                    block = m.group(1)
                    family = re.search(r"font-family\s*:\s*([^;]+)", block, re.I)
                    source = re.search(r"src\s*:\s*([^;]+)", block, re.I)
                    line = line_of(text, "@font-face", m.start())
                    if not family or not family.group(1).strip().strip("'\""):
                        out.append(diag("warning", "BF023", name, line, "font-face declaration has an empty font-family"))
                    if not source:
                        out.append(diag("warning", "BF024", name, line, "font-face declaration has no src"))
                    else:
                        ref = css_url(source.group(1))
                        if ref and not ref.startswith(("http:", "https:", "data:")):
                            target = posixpath.normpath(posixpath.join(posixpath.dirname(name), ref))
                            if target not in names:
                                out.append(diag("warning", "BF025", name, line, f"font-face src references missing EPUB member {target}"))
            try:
                ET.fromstring(z.read("META-INF/container.xml"))
            except (KeyError, ET.ParseError) as e:
                out.append(diag("error", "BF011", "META-INF/container.xml", 1, f"XML parse error: {e}"))
    except (OSError, zipfile.BadZipFile) as e:
        out.append(diag("error", "BF000", str(path), 1, f"Cannot open EPUB: {e}"))
    return out

def external(path):
    exe = os.environ.get("BOOKFORGE_EPUB_VALIDATOR") or shutil.which("flightcrew") or shutil.which("epubcheck")
    if not exe:
        return [], None
    try:
        p = subprocess.run([exe, str(path)], capture_output=True, text=True, timeout=120)
        lines = (p.stdout + "\n" + p.stderr).splitlines()
        return [diag("error" if p.returncode else "info", "EXT", str(path), 1, x) for x in lines if x.strip()], exe
    except (OSError, subprocess.SubprocessError) as e:
        return [diag("warning", "BF900", str(path), 1, f"External validator failed: {e}")], exe

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("epub")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--external", action="store_true")
    args = ap.parse_args()
    result = internal(args.epub)
    tool = None
    if args.external:
        ext, tool = external(args.epub)
        result.extend(ext)
    payload = {"tool": tool or "bookforge-internal", "diagnostics": result, "ok": not any(x["level"] == "error" for x in result)}
    if args.json:
        print(json.dumps(payload, ensure_ascii=False, indent=2))
    else:
        print(f"{payload['tool']}: {'OK' if payload['ok'] else 'FAILED'}")
        for d in result:
            print(f"{d['level'].upper()} {d['file']}:{d['line']} {d['code']} {d['message']}")
    return 0 if payload["ok"] else 2

if __name__ == "__main__":
    raise SystemExit(main())
