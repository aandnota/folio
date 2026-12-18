#!/usr/bin/env python3
"""Build small EPUB3 test books from NLTK's Gutenberg plain texts."""
import re, sys, zipfile, html, os, uuid

SRC = sys.argv[1]
OUT = sys.argv[2]
os.makedirs(OUT, exist_ok=True)

BOOKS = [
    ("carroll-alice.txt", "Alice's Adventures in Wonderland", "Lewis Carroll", r"^CHAPTER [IVXL]+\.?"),
    ("austen-persuasion.txt", "Persuasion", "Jane Austen", r"^Chapter \d+"),
    ("melville-moby_dick.txt", "Moby Dick; or, The Whale", "Herman Melville", r"^CHAPTER \d+"),
    ("chesterton-thursday.txt", "The Man Who Was Thursday", "G. K. Chesterton", r"^CHAPTER [IVXL]+\.?"),
]

def para_html(p):
    p = html.escape(p)
    # _underscored_ words are italics in Gutenberg texts
    p = re.sub(r"_([^_]+)_", r"<em>\1</em>", p)
    p = p.replace("--", "\u2014")
    return p

for fname, title, author, pat in BOOKS:
    text = open(os.path.join(SRC, fname), encoding="latin-1").read()
    text = text.replace("\r\n", "\n")
    lines = text.split("\n")
    chapters, cur, cur_title = [], [], None
    for ln in lines:
        if re.match(pat, ln.strip()):
            if cur_title is not None:
                chapters.append((cur_title, cur))
            cur_title, cur = ln.strip(), []
        elif cur_title is not None:
            cur.append(ln)
    if cur_title is not None:
        chapters.append((cur_title, cur))
    chapters = chapters[:40]

    bid = str(uuid.uuid5(uuid.NAMESPACE_URL, title))
    path = os.path.join(OUT, re.sub(r"[^A-Za-z]+", "_", title).strip("_") + ".epub")
    z = zipfile.ZipFile(path, "w")
    z.writestr(zipfile.ZipInfo("mimetype"), "application/epub+zip")
    z.writestr("META-INF/container.xml", '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>', zipfile.ZIP_DEFLATED)
    manifest, spine, navli = [], [], []
    for i, (ct, body) in enumerate(chapters):
        paras = [re.sub(r"\s+", " ", p).strip() for p in "\n".join(body).split("\n\n")]
        paras = [p for p in paras if p]
        sub = ""
        if paras and len(paras[0]) < 80 and not paras[0].endswith("."):
            sub = paras.pop(0)
        h = f"<h2>{html.escape(ct.title() if ct.isupper() else ct)}</h2>"
        if sub:
            h += f"<h3>{para_html(sub)}</h3>"
        bodyhtml = h + "\n".join(f"<p>{para_html(p)}</p>" for p in paras)
        doc = f'<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml"><head><title>{html.escape(ct)}</title><style>p{{text-indent:1em}}</style></head><body>{bodyhtml}</body></html>'
        z.writestr(f"OEBPS/ch{i:02d}.xhtml", doc, zipfile.ZIP_DEFLATED)
        manifest.append(f'<item id="ch{i:02d}" href="ch{i:02d}.xhtml" media-type="application/xhtml+xml"/>')
        spine.append(f'<itemref idref="ch{i:02d}"/>')
        label = ct.title() if ct.isupper() else ct
        if sub:
            label += ": " + sub
        navli.append(f'<li><a href="ch{i:02d}.xhtml">{html.escape(label)}</a></li>')
    nav = f'<?xml version="1.0" encoding="utf-8"?><html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Contents</title></head><body><nav epub:type="toc"><ol>{"".join(navli)}</ol></nav></body></html>'
    z.writestr("OEBPS/nav.xhtml", nav, zipfile.ZIP_DEFLATED)
    opf = f'''<?xml version="1.0" encoding="utf-8"?>
<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id">
<metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">urn:uuid:{bid}</dc:identifier>
<dc:title>{html.escape(title)}</dc:title><dc:creator>{html.escape(author)}</dc:creator><dc:language>en</dc:language></metadata>
<manifest><item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>{"".join(manifest)}</manifest>
<spine>{"".join(spine)}</spine></package>'''
    z.writestr("OEBPS/content.opf", opf, zipfile.ZIP_DEFLATED)
    z.close()
    print(path, len(chapters), "chapters")
