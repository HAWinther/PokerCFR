# Implementation guide

- [Editable Markdown](../SOLVER_IMPLEMENTATION_GUIDE.md)
- [Typeset PDF](Taiwanese_Solver_Implementation_Guide.pdf)

The guide documents the implementation at source snapshot `8cd0e35`, with historical
experiments and user-reported cluster observations labelled separately. It covers both
the natural-card solver/browser policy and the native two-joker preparation. It does
not claim a certified equilibrium or a completed full joker training run.

The two figures are supplied as PNG and SVG under `figures/`; their numeric inputs
and provenance are in `measurements.json`. This guide is documentation only and is
not required to compile or run the solver. The already-created full-solve source ZIP
remains valid; its runtime source snapshot is the same one described here.

## Rebuild

Use Python with `matplotlib`, `reportlab`, `Pillow`, and `pandoc` on PATH:

```bash
python3 taiwanese/guide/build_guide.py
```

If plotting and PDF libraries are in different Python environments:

```bash
python3 taiwanese/guide/build_guide.py --pdf-python /path/to/python-with-reportlab
```

ReportLab creates the PDF. Matplotlib creates the reproducible figures and typesets
math snippets, and Pandoc provides the Markdown syntax tree. Embedded DejaVu fonts
are taken from Matplotlib. Build intermediates are ignored under `.build/`.
The PDF includes a linked contents page, bookmarks, repeated table headers and page
numbers. Validate changes with PDF text extraction and rendered-page inspection;
checking extracted text alone does not establish good layout.
