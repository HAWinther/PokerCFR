#!/usr/bin/env python3
"""Builds the self-contained pages (explorer.html, trainer.html, third_street.html) from the templates in src/
and the strategy data in data/.

    python3 web/src/build.py                     # all three pages, from web/data/
    python3 web/src/build.py --data other/dir    # from another export of the solver

The data comes from the cfr_razz_full tool (see web/README.md), run from the repository root:
    cfr_razz_full export-explorer --strategy razz.mccfr --dir web/data/strategy     # explorer and trainer
    cfr_razz_full export --strategy razz.mccfr --out web/data/third_street.json     # third-street grid
Files may be plain or gzipped (.gz). The pages embed the data (gzipped, base64), so they open from disk in
any modern browser, with no server.
"""
import argparse, base64, gzip, os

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


def build_strategy_page(template, data_dir, out):
    page = open(os.path.join(SRC, template), encoding="utf-8").read()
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
    page = page.replace("/*DATA*/", read(json_path).decode("utf-8").strip(), 1)
    open(out, "w", encoding="utf-8").write(page)
    print(f"Wrote {out} ({os.path.getsize(out) / 1e6:.1f} MB)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", default=os.path.join(ROOT, "data"), help="folder with strategy/ and third_street.json")
    ap.add_argument("--out", default=ROOT, help="where to write the pages")
    args = ap.parse_args()
    build_strategy_page("explorer.template.html", os.path.join(args.data, "strategy"), os.path.join(args.out, "explorer.html"))
    build_strategy_page("trainer.template.html", os.path.join(args.data, "strategy"), os.path.join(args.out, "trainer.html"))
    build_third_street(os.path.join(args.data, "third_street.json"), os.path.join(args.out, "third_street.html"))


if __name__ == "__main__":
    main()
