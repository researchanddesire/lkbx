#!/usr/bin/env python3
"""Validate hardware/**/bom.csv against the RAD BOM schema.

The schema is read from researchanddesire/dev-docs schemas/bom.schema.json on
every run. See
https://dev.researchanddesire.com/meta/bom-standard/

Checks (intentionally minimal — structure, not taste):
  - exact header row (display titles, in order), the current one or the
    earlier one with a single "Source" column
  - required fields present (not blank, not the empty marker)
  - integer / number typed fields parse
  - category is one of the closed enum
  - no blank cells: empty values must be written as the en-dash "–"
"""

from __future__ import annotations

import csv
import glob
import json
import os
import sys
import time
import urllib.request

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, "..", "..", ".."))
SCHEMA_URL = (
    "https://raw.githubusercontent.com/researchanddesire/dev-docs/main/"
    "schemas/bom.schema.json"
)


def load_schema(url: str = SCHEMA_URL) -> dict:
    """Read the published standard. A copy kept here would fall behind it."""
    for attempt in range(4):
        try:
            with urllib.request.urlopen(url, timeout=20) as response:
                return json.load(response)
        except OSError:
            if attempt == 3:
                raise
            time.sleep(2**attempt)
    raise AssertionError("unreachable")


def legacy_fields(fields: list[dict]) -> list[dict]:
    """The columns before "Source" became "Design Source" and "Purchase Source"."""
    return [
        {**f, "title": "Source"} if f["name"] == "design_source" else f
        for f in fields
        if f["name"] != "purchase_source"
    ]


def check_value(field: dict, raw: str, missing: list[str]) -> str | None:
    name = field["name"]
    required = field.get("constraints", {}).get("required", False)
    enum = field.get("constraints", {}).get("enum")
    ftype = field.get("type", "string")

    if raw == "":
        return f"{name}: blank cell — use '–' for an empty value"

    is_missing = raw in missing
    if is_missing:
        if required:
            return f"{name}: required, but is empty ('{raw}')"
        return None  # legitimately empty optional field

    if ftype == "integer":
        try:
            int(raw)
        except ValueError:
            return f"{name}: '{raw}' is not an integer"
    elif ftype == "number":
        try:
            float(raw)
        except ValueError:
            return f"{name}: '{raw}' is not a number"

    if enum is not None and raw not in enum:
        return f"{name}: '{raw}' is not a valid code (closed set)"

    return None


def lint_file(path: str, fields: list[dict], missing: list[str]) -> list[str]:
    errors: list[str] = []
    rel = os.path.relpath(path, REPO_ROOT)
    with open(path, newline="", encoding="utf-8") as fh:
        rows = list(csv.reader(fh))

    if not rows:
        return [f"{rel}: file is empty (missing header row)"]

    header = rows[0]
    legacy = legacy_fields(fields)
    if header == [f["title"] for f in legacy]:
        fields = legacy
    expected_header = [f["title"] for f in fields]
    if header != expected_header:
        errors.append(
            f"{rel}: header mismatch\n  expected: {','.join(expected_header)}\n  found:    {','.join(header)}"
        )
        return errors  # header wrong → row checks would be noise

    ncols = len(expected_header)
    for i, row in enumerate(rows[1:], start=2):
        if not any(cell.strip() for cell in row):
            continue  # tolerate stray blank line
        if len(row) != ncols:
            errors.append(f"{rel}:{i}: expected {ncols} columns, found {len(row)}")
            continue
        for field, raw in zip(fields, row):
            msg = check_value(field, raw, missing)
            if msg:
                errors.append(f"{rel}:{i}: {msg}")
    return errors


def main() -> int:
    try:
        schema = load_schema()
    except OSError as error:
        print(f"ERROR: could not read {SCHEMA_URL}: {error}", file=sys.stderr)
        return 2
    fields = schema["fields"]
    missing = schema.get("missingValues", [""])

    bom_files = sorted(glob.glob(os.path.join(REPO_ROOT, "hardware", "**", "bom.csv"), recursive=True))
    if not bom_files:
        print("No hardware/**/bom.csv found — nothing to lint.")
        return 0

    all_errors: list[str] = []
    for path in bom_files:
        errs = lint_file(path, fields, missing)
        rel = os.path.relpath(path, REPO_ROOT)
        if errs:
            all_errors.extend(errs)
        else:
            print(f"OK  {rel}")

    if all_errors:
        print("\nBOM lint failed:\n", file=sys.stderr)
        for e in all_errors:
            print(f"  - {e}", file=sys.stderr)
        print(
            "\nSee the BOM standard: https://dev.researchanddesire.com/meta/bom-standard/",
            file=sys.stderr,
        )
        return 1

    print("\nAll BOMs conform to the standard.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
