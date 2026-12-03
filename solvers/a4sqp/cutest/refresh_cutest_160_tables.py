#!/usr/bin/env python3
"""Refresh the overview's tables from the checked-in 160-case profile matrix."""

import re
from pathlib import Path

from generate_cutest_progress import markdown_table

REPORT_DIR = Path(__file__).resolve().parents[1]
PROFILES = {
    "A4SQP Lag BFGS (row retry)": "A4SQP Lag BFGS",
    "A4SQP Exact obj (row retry)": "A4SQP exact obj",
    "A4SQP Exact Lagr (LSQ AUTO)": "A4SQP exact Lagr + LSQ AUTO",
    "IPOPT L-BFGS": "IPOPT L-BFGS",
    "IPOPT Exact": "IPOPT exact",
    "SLSQP": "SLSQP",
    "CONOPT": "CONOPT",
}


def table_span(report, heading):
    """Locate the single Markdown table in a report section."""
    start = report.index(f"\n## {heading}\n")
    end = report.find("\n## ", start + 1)
    section = report[start:end if end != -1 else len(report)]
    match, = re.finditer(r"^\|[^\n]+(?:\n\|[^\n]+)*", section, re.MULTILINE)
    return start + match.start(), start + match.end()


def project_table(matrix, heading, columns):
    start, end = table_span(matrix, heading)
    header, _, *data = [
        [cell.strip() for cell in line.strip("|").split("|")]
        for line in matrix[start:end].splitlines()
    ]
    indices = [header.index(name) for name in columns]
    return markdown_table(list(columns.values()), [[row[i] for i in indices] for row in data])


def main():
    overview = REPORT_DIR / "CUTEST_PROGRESS_160.md"
    text = overview.read_text(encoding="utf-8")
    matrix = (REPORT_DIR / "CUTEST_PROFILE_MATRIX_160.md").read_text(encoding="utf-8")
    for heading, columns in [
        ("Category Summary", {**{name: name for name in ("Cat", "Meaning", "Problems")}, **PROFILES}),
        ("Problem Outcomes", {**{name: name for name in ("Problem", "Cat", "Class", "n", "m")}, **PROFILES}),
        ("Outcome Key", {"Code": "Code", "Meaning": "Meaning"}),
    ]:
        table = project_table(matrix, heading, columns)
        start, end = table_span(text, heading)
        text = text[:start] + table + text[end:]
    overview.write_text(text, encoding="utf-8")


if __name__ == "__main__":
    main()
