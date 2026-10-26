#!/usr/bin/env python3
"""Builds self-contained razz pages from the data written by `cfr_razz_full export-explorer`.

    cfr_razz_full export-explorer --strategy razz.mccfr --dir razz_explorer
    python3 tools/viewer/build_explorer.py razz_explorer razz_explorer.html               # the hand explorer
    python3 tools/viewer/build_explorer.py razz_explorer razz_trainer.html --page trainer  # play against the strategy

The strategy is gzipped and embedded as base64 (about 4 MB for the default abstraction); open the result in
any modern browser, no server needed.
"""
import argparse, base64, gzip, os

HERE = os.path.dirname(os.path.abspath(__file__))
PAGES = {"explorer": "razz_explorer.html", "trainer": "razz_trainer.html"}

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("data_dir")
    ap.add_argument("out")
    ap.add_argument("--page", choices=sorted(PAGES), default="explorer")
    args = ap.parse_args()
    page = open(os.path.join(HERE, PAGES[args.page]), encoding="utf-8").read()
    engine = open(os.path.join(HERE, "razz_engine.js"), encoding="utf-8").read()
    page = page.replace("/*ENGINE*/", engine, 1)
    for name, file in [("manifest", "manifest.json"), ("bucket4", "bucket4.bin"), ("late", "late.bin")] + [(f"s{k}", f"s{k}.bin") for k in range(3, 8)]:
        raw = open(os.path.join(args.data_dir, file), "rb").read()
        marker = f"/*{name}*/"
        if marker not in page:
            raise SystemExit(f"marker {marker} missing in {PAGES[args.page]}")
        page = page.replace(marker, base64.b64encode(gzip.compress(raw, 9)).decode(), 1)
    open(args.out, "w", encoding="utf-8").write(page)
    print(f"Wrote {args.out} ({os.path.getsize(args.out) / 1e6:.1f} MB)")

if __name__ == "__main__":
    main()
