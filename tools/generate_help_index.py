"""Regenerates the contents (.hhc) and index (.hhk) of NavKit's help books from their pages.

Each folder in src/resource/help is a help book. Its .hhp project file lists the pages, in contents order, under
[FILES]. A page's <h1> becomes a contents entry, and each <h3><a name="..."> heading on it becomes a contents entry
under the page; the index lists all of them alphabetically. Run this after adding, removing or renaming a page or a
heading:

    python tools/generate_help_index.py

The build packs each folder into a .htb file, and HelpTests checks that the contents and index entries resolve.
"""

import html
import re
import sys
from pathlib import Path

HELP_DIR = Path(__file__).resolve().parent.parent / "src" / "resource" / "help"


def sitemap_entry(name, local):
    return ('<li><object type="text/sitemap"><param name="Name" value="%s"><param name="Local" value="%s"></object>\n'
            % (html.escape(name), local))


def page_entries(page_path):
    text = page_path.read_text(encoding="utf-8")
    title = re.search(r"<h1>(.*?)</h1>", text, re.S)
    if not title:
        sys.exit("%s has no <h1> title" % page_path)
    headings = re.findall(r'<h3><a name="([^"]+)">(.*?)</a></h3>', text, re.S)
    return html.unescape(title.group(1).strip()), [(html.unescape(name.strip()), anchor) for anchor, name in headings]


def build_book(book_dir):
    project_files = list(book_dir.glob("*.hhp"))
    if len(project_files) != 1:
        sys.exit("%s should hold one .hhp project file" % book_dir)
    project = project_files[0]
    project_text = project.read_text(encoding="utf-8")
    pages = [line.strip() for line in project_text.split("[FILES]", 1)[1].splitlines() if line.strip()]
    options = dict(re.findall(r"^([^=\n\[]+)=(.*)$", project_text, re.M))
    contents_file = book_dir / options["Contents file"].strip()
    index_file = book_dir / options["Index file"].strip()

    contents = "<html>\n<body>\n<ul>\n"
    index = []
    for page in pages:
        title, headings = page_entries(book_dir / page)
        contents += sitemap_entry(title, page)
        index.append((title, page))
        if headings:
            contents += "<ul>\n"
            for name, anchor in headings:
                contents += sitemap_entry(name, page + "#" + anchor)
                index.append((name, page + "#" + anchor))
            contents += "</ul>\n"
    contents += "</ul>\n</body>\n</html>\n"
    index_text = "<html>\n<body>\n<ul>\n"
    index_text += "".join(sitemap_entry(name, local) for name, local in sorted(index, key=lambda e: e[0].lower()))
    index_text += "</ul>\n</body>\n</html>\n"
    contents_file.write_text(contents, encoding="utf-8", newline="\n")
    index_file.write_text(index_text, encoding="utf-8", newline="\n")
    print("%s: %d pages, %d index entries" % (book_dir.name, len(pages), len(index)))


def main():
    for book_dir in sorted(path for path in HELP_DIR.iterdir() if path.is_dir()):
        build_book(book_dir)


if __name__ == "__main__":
    main()
