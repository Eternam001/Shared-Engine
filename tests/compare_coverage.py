"""Compare deux exports LLVM ou coverage.py à périmètre et dénominateurs constants."""

import argparse
import json
from pathlib import Path
import sys
from typing import NamedTuple


class Counts(NamedTuple):
    lines: int
    branches: int
    hit_lines: int
    hit_branches: int


def inventory(report: dict) -> dict[str, Counts]:
    files = {}

    def record(path, scope, counts):
        normalized = "/" + path.replace("\\", "/")
        marker = f"/shared-engine/multi-window/{scope}/"
        if marker not in normalized:
            marker = f"/shared-engine/{scope}/"
        if marker not in normalized and not normalized.startswith(f"/{scope}/"):
            raise ValueError(f"Chemin hors périmètre — {path}")
        name = scope + "/" + normalized.split(marker if marker in normalized else f"/{scope}/", 1)[1]
        if name in files:
            raise ValueError(f"Fichier en double — {name}")
        if (any(type(n) is not int or n < 0 for n in counts)
                or counts.hit_lines > counts.lines or counts.hit_branches > counts.branches):
            raise ValueError(f"Compteurs incohérents — {name}")
        files[name] = counts

    if report.get("type") == "llvm.coverage.json.export":
        for unit in report["data"]:
            for item in unit["files"]:
                if item["filename"].endswith(".cpp"):
                    lines, branches = item["summary"]["lines"], item["summary"]["branches"]
                    record(item["filename"], "core", Counts(lines["count"], branches["count"],
                                                           lines["covered"], branches["covered"]))
    else:
        if not report["meta"]["branch_coverage"]:
            raise ValueError("Mesure Python sans branches")
        for path, item in report["files"].items():
            summary = item["summary"]
            record(path, "scripts", Counts(summary["num_statements"], summary["num_branches"],
                                           summary["covered_lines"], summary["covered_branches"]))
    if not files or not any(c.lines for c in files.values()):
        raise ValueError("Aucune ligne mesurable")
    return files


def compare(before: dict, after: dict) -> str:
    old, new = inventory(before), inventory(after)
    changed = old.keys() ^ new.keys()
    changed.update(name for name in old.keys() & new.keys() if old[name][:2] != new[name][:2])
    if changed:
        raise ValueError("Comparaison impossible, périmètre modifié — " + ", ".join(sorted(changed)))

    def metric(label, total, start, end):
        if not total:
            return f"{label} sans élément mesurable"
        return (f"{label} — {start}/{total} ({start / total:.1%}) → {end}/{total} ({end / total:.1%})"
                .replace(".", ",").replace("%", " %"))

    a = Counts(*map(sum, zip(*old.values())))
    b = Counts(*map(sum, zip(*new.values())))
    return "\n".join((
        f"{len(old)} fichiers comparés",
        metric("Lignes", a.lines, a.hit_lines, b.hit_lines),
        metric("Branches", a.branches, a.hit_branches, b.hit_branches),
    ))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    try:
        print(compare(*(json.loads(path.read_text(encoding="utf-8-sig")) for path in (args.before, args.after))))
    except (OSError, ValueError, KeyError, TypeError) as error:
        sys.exit(f"Comparaison refusée — {error}")
