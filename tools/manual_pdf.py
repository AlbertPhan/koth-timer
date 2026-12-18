"""
Builds MANUAL.pdf from MANUAL.md for printing.

    python tools/manual_pdf.py

Converts the markdown (headings, paragraphs, lists, tables, bold, `code` and raw HTML such as the
page-break divs) to print-styled HTML, then prints it with headless Chrome or Edge, which honours the
page breaks. Only the markdown that MANUAL.md uses is supported.
"""
import html
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE = os.path.join(ROOT, "MANUAL.md")
OUTPUT = os.path.join(ROOT, "MANUAL.pdf")

BROWSERS = [
    r"C:\Program Files\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
    "google-chrome", "chromium", "chromium-browser", "chrome", "msedge",
]


def find_browser():
    for candidate in BROWSERS:
        if os.path.isfile(candidate):
            return candidate
        found = shutil.which(candidate)
        if found:
            return found
    sys.exit("No Chrome or Edge found; add its path to BROWSERS in tools/manual_pdf.py")


def inline(t):
    t = html.escape(t, quote=False)
    t = re.sub(r'`([^`]+)`', r'<code>\1</code>', t)
    t = re.sub(r'\*\*([^*]+)\*\*', r'<strong>\1</strong>', t)
    return t


css = """
@page { size: Letter; margin: 12mm 14mm; }
body { font-family: 'Segoe UI', Arial, sans-serif; font-size: 10.5pt; line-height: 1.27; color: #111; }
h1 { font-size: 22pt; border-bottom: 3px solid #111; padding-bottom: 4px; margin-top: 0; }
h2 { font-size: 17pt; border-bottom: 1.5px solid #111; padding-bottom: 3px; margin-top: 0; }
h3 { font-size: 13pt; margin: 14px 0 4px; }
table { border-collapse: collapse; margin: 8px 0 12px; }
th, td { border: 1px solid #555; padding: 4px 10px; text-align: left; }
th { background: #e8e8e8; }
code { font-family: Consolas, monospace; background: #eee; padding: 0 3px; }
li { margin: 2px 0; }
table, li { break-inside: avoid; }
td.dots { font-family: 'Segoe UI Symbol', 'DejaVu Sans', sans-serif; font-size: 15pt; letter-spacing: 3px; line-height: 1.1; }
"""


def markdown_to_html(lines):
    out = []
    para = []

    def flush():
        if para:
            out.append('<p>' + '<br>'.join(inline(p) for p in para) + '</p>')
            para.clear()

    i = 0
    while i < len(lines):
        l = lines[i]
        if l.startswith('<div'):
            flush(); out.append(l); i += 1; continue
        m = re.match(r'^(#{1,6}) (.*)', l)
        if m:
            flush(); n = len(m.group(1)); out.append(f'<h{n}>{inline(m.group(2))}</h{n}>'); i += 1; continue
        if l.startswith('|'):
            flush()
            rows = []
            while i < len(lines) and lines[i].startswith('|'):
                rows.append([c.strip() for c in lines[i].strip().strip('|').split('|')]); i += 1
            h = rows[0]; body = rows[2:]
            t = '<table><thead><tr>' + ''.join(f'<th>{inline(c)}</th>' for c in h) + '</tr></thead><tbody>'
            for r in body:
                t += '<tr>' + ''.join((f'<td class="dots">{inline(c)}</td>' if ('\u25cf' in c or '\u25cb' in c) else f'<td>{inline(c)}</td>') for c in r) + '</tr>'
            out.append(t + '</tbody></table>'); continue
        if re.match(r'^\d+\. ', l) or l.startswith('- '):
            flush()
            ordered = bool(re.match(r'^\d+\. ', l))
            tag = 'ol' if ordered else 'ul'
            items = []
            while i < len(lines) and (re.match(r'^\d+\. ', lines[i]) if ordered else lines[i].startswith('- ')):
                items.append(re.sub(r'^(\d+\. |- )', '', lines[i])); i += 1
            out.append(f'<{tag}>' + ''.join(f'<li>{inline(x)}</li>' for x in items) + f'</{tag}>'); continue
        if l.strip() == '':
            flush(); i += 1; continue
        para.append(l); i += 1
    flush()
    flush()
    return '\n'.join(out)


def main():
    with open(SOURCE, encoding='utf-8') as f:
        lines = f.read().replace('\r\n', '\n').split('\n')
    page = ('<!DOCTYPE html><html><head><meta charset="utf-8"><title>TALK &amp; DEFUSE Manual</title><style>'
            + css + '</style></head><body>' + markdown_to_html(lines) + '</body></html>')
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        html_path = os.path.join(tmp, "MANUAL.html")
        with open(html_path, 'w', encoding='utf-8') as f:
            f.write(page)
        # A profile of its own: without one, a browser that is already open takes the job over and
        # the command exits without printing anything. Print to the temp folder, then copy it over.
        pdf_path = os.path.join(tmp, "MANUAL.pdf")
        subprocess.run([find_browser(), "--headless=new", "--disable-gpu", "--no-pdf-header-footer",
                        "--user-data-dir=" + os.path.join(tmp, "profile"),
                        "--print-to-pdf=" + pdf_path, "file:///" + html_path.replace(os.sep, "/")],
                       check=True, capture_output=True)
        if not os.path.isfile(pdf_path) or os.path.getsize(pdf_path) == 0:
            sys.exit("The browser did not write a PDF")
        try:
            shutil.copyfile(pdf_path, OUTPUT)
        except PermissionError:
            sys.exit("Could not replace " + OUTPUT + ": it is open somewhere (a PDF viewer, or another computer if it is on a network share). Close it and run again")
    print("Wrote", OUTPUT)


if __name__ == "__main__":
    main()
