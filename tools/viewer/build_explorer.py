#!/usr/bin/env python3
"""Builds a self-contained razz_explorer.html from the data written by `cfr_razz_full export-explorer`.

    cfr_razz_full export-explorer --strategy razz.mccfr --dir razz_explorer
    python3 tools/viewer/build_explorer.py razz_explorer razz_explorer_standalone.html

The data is gzipped and embedded as base64 (about 4 MB for the default abstraction); open the result in any
modern browser, no server needed.
"""
import base64, gzip, os, sys

def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data_dir, out = sys.argv[1], sys.argv[2]
    template = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "razz_explorer.html"), encoding="utf-8").read()
    for name, file in [("manifest", "manifest.json"), ("bucket4", "bucket4.bin"), ("late", "late.bin")] + [(f"s{k}", f"s{k}.bin") for k in range(3, 8)]:
        raw = open(os.path.join(data_dir, file), "rb").read()
        blob = base64.b64encode(gzip.compress(raw, 9)).decode()
        marker = f"/*{name}*/"
        if marker not in template:
            sys.exit(f"marker {marker} missing in the template")
        template = template.replace(marker, blob, 1)
    open(out, "w", encoding="utf-8").write(template)
    print(f"Wrote {out} ({os.path.getsize(out) / 1e6:.1f} MB)")

if __name__ == "__main__":
    main()
