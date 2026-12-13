#!/usr/bin/env python3
"""Builds the self-contained pages (index.html, explorer.html, trainer.html, third_street.html) from the templates in src/
and the strategy data in data/.

    python3 web/src/build.py                     # all four pages, from web/data/
    python3 web/src/build.py --data other/dir    # from another export of the solver

The data comes from the cfr_razz_full tool (see web/README.md), run from the repository root:
    cfr_razz_full export-explorer --strategy razz.mccfr --dir web/data/strategy     # explorer and trainer
    cfr_razz_full export --strategy razz.mccfr --out web/data/third_street.json     # third-street grid
Files may be plain or gzipped (.gz). The pages embed the data (gzipped, base64), so they open from disk in
any modern browser, with no server.
"""
import argparse, base64, gzip, os, shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")
TABLES = ["manifest.json", "bucket4.bin", "late.bin"] + [f"s{k}.bin" for k in range(3, 8)]


def read(path):
    """A data file, plain or gzipped (path or path + '.gz')."""
    if os.path.exists(path):
        return open(path, "rb").read()
    if os.path.exists(path + ".gz"):
        return gzip.decompress(open(path + ".gz", "rb").read())
    raise SystemExit(f"missing {path} (or {path}.gz)")


def add_site_shell(page, page_id):
    """Inline shared chrome and the banner; keep each output usable as a standalone file."""
    css = open(os.path.join(SRC, "site.css"), encoding="utf-8").read()
    banner = base64.b64encode(open(os.path.join(SRC, "assets", "banner_poker.jpg"), "rb").read()).decode()
    css = css.replace("@@BANNER_IMAGE@@", "data:image/jpeg;base64," + banner)
    header = open(os.path.join(SRC, "site-header.html"), encoding="utf-8").read()
    for name in ("index", "trainer", "explorer", "third_street", "taiwanese"):
        header = header.replace("@@CURRENT_" + name.upper() + "@@", 'aria-current="page"' if name == page_id else "")
    footer = open(os.path.join(SRC, "site-footer.html"), encoding="utf-8").read()
    if page_id == "taiwanese":
        footer = footer.replace("index.html#gto", "#tw-rules").replace("Strategy, measurements and limitations", "Taiwanese rules and limitations")
    fonts = '<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=Inter:wght@400;500;600;700&amp;family=JetBrains+Mono:wght@400;500&amp;display=swap">'
    for marker, value in (("/*SITE_CSS*/", css), ("<!--SITE_HEADER-->", header), ("<!--SITE_FOOTER-->", footer), ("<!--SITE_FONTS-->", fonts)):
        if page.count(marker) != 1:
            raise SystemExit(f"Expected exactly one {marker} in {page_id}")
        page = page.replace(marker, value, 1)
    return page


def build_index(out):
    page = open(os.path.join(SRC, "index.template.html"), encoding="utf-8").read()
    open(out, "w", encoding="utf-8").write(add_site_shell(page, "index"))
    print(f"Wrote {out} ({os.path.getsize(out) / 1e6:.1f} MB)")


def build_strategy_page(template, data_dir, out):
    page = open(os.path.join(SRC, template), encoding="utf-8").read()
    page = add_site_shell(page, template.split(".")[0])
    page = page.replace("/*ENGINE*/", open(os.path.join(SRC, "razz_engine.js"), encoding="utf-8").read(), 1)
    for file in TABLES:
        marker = "/*" + file.split(".")[0] + "*/"
        if marker not in page:
            raise SystemExit(f"marker {marker} missing in {template}")
        page = page.replace(marker, base64.b64encode(gzip.compress(read(os.path.join(data_dir, file)), 9, mtime=0)).decode(), 1)
    open(out, "w", encoding="utf-8").write(page)
    print(f"Wrote {out} ({os.path.getsize(out) / 1e6:.1f} MB)")


def build_third_street(json_path, out):
    page = open(os.path.join(SRC, "third_street.template.html"), encoding="utf-8").read()
    page = add_site_shell(page, "third_street")
    page = page.replace("/*DATA*/", read(json_path).decode("utf-8").strip(), 1)
    open(out, "w", encoding="utf-8").write(page)
    print(f"Wrote {out} ({os.path.getsize(out) / 1e6:.1f} MB)")


def build_taiwanese(out_dir, website_dir=None):
    body = open(os.path.join(SRC, "taiwanese-body.html"), encoding="utf-8").read()
    page = open(os.path.join(SRC, "taiwanese.template.html"), encoding="utf-8").read()
    page = add_site_shell(page, "taiwanese").replace("<!--TAIWANESE_APP-->", body)
    open(os.path.join(out_dir, "taiwanese.html"), "w", encoding="utf-8").write(page)
    destinations = [out_dir] + ([website_dir] if website_dir else [])
    for destination in destinations:
        assets = os.path.join(destination, "taiwanese")
        os.makedirs(assets, exist_ok=True)
        for source, name in (("taiwanese-core.js", "core.js"), ("taiwanese-worker.js", "worker.js"), ("taiwanese-app.js", "app.js"), ("taiwanese.css", "trainer.css")):
            shutil.copyfile(os.path.join(SRC, source), os.path.join(assets, name))
        data_dir = os.path.join(destination, "taiwanese-data")
        os.makedirs(data_dir, exist_ok=True)
        placeholder = os.path.join(data_dir, "manifest.json")
        if not os.path.exists(placeholder):
            open(placeholder, "w", encoding="utf-8").write('{"format":"taiwanese-top4-v1","status":"not-installed"}\n')
    if website_dir:
        shutil.copyfile(os.path.join(SRC, "taiwanese-website.php"), os.path.join(website_dir, "taiwanese.php"))
        open(os.path.join(website_dir, "taiwanese_content.php"), "w", encoding="utf-8").write(body)
    print("Wrote Taiwanese trainer and browser worker assets")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", default=os.path.join(ROOT, "data"), help="folder with strategy/ and third_street.json")
    ap.add_argument("--out", default=ROOT, help="where to write the pages")
    ap.add_argument("--taiwanese-only", action="store_true", help="build only the Taiwanese page and assets")
    ap.add_argument("--website-dir", help="also install the Taiwanese page into the PHP poker website")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    build_taiwanese(args.out, args.website_dir)
    if args.taiwanese_only:
        return
    build_index(os.path.join(args.out, "index.html"))
    build_strategy_page("explorer.template.html", os.path.join(args.data, "strategy"), os.path.join(args.out, "explorer.html"))
    build_strategy_page("trainer.template.html", os.path.join(args.data, "strategy"), os.path.join(args.out, "trainer.html"))
    build_third_street(os.path.join(args.data, "third_street.json"), os.path.join(args.out, "third_street.html"))


if __name__ == "__main__":
    main()
