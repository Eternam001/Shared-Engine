import re
import shutil
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from xml.etree import ElementTree
from cli_fixture import run_cli
from compare_coverage import compare
from test_scope import describe_scope, verify_results

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from core_build import (
    CORE_BUILD_FIELD,
    CORE_DIR,
    CORE_SOURCES,
    core_source_sha256,
    read_core_build_sha256,
    verify_core_build,
    write_core_build_header,
)


class CoverageScopeTests(unittest.TestCase):
    def test_native_scope_rejects_drift_even_when_grand_totals_match(self):
        def report(*entries):
            files = [{"filename": name, "summary": {
                "lines": {"count": lines, "covered": 1},
                "branches": {"count": branches, "covered": 0},
            }} for name, lines, branches in entries]
            return {"type": "llvm.coverage.json.export", "data": [{"files": files}]}

        before = report((r"shared-engine\core\a.cpp", 3, 2), ("core/b.cpp", 5, 4), ("core/h.h", 40, 10))
        after = report(("core/b.cpp", 5, 4), ("/build/shared-engine/core/a.cpp", 3, 2))
        self.assertIn("2/8 (25,0 %)", compare(before, after))
        moved = report(("core/b.cpp", 5, 4), ("/build/shared-engine/multi-window/core/a.cpp", 3, 2))
        self.assertIn("2/8 (25,0 %)", compare(before, moved))
        for invalid in (
            report(("core/a.cpp", 3, 2), ("core/c.cpp", 5, 4)),
            report(("core/a.cpp", 3, 4), ("core/b.cpp", 5, 2)),
            report(("core/a.cpp", 4, 2), ("core/b.cpp", 4, 4)),
            report(("core/a.cpp", 3, 2), (r"core\a.cpp", 3, 2), ("core/b.cpp", 5, 4)),
        ):
            with self.subTest(report=invalid), self.assertRaises(ValueError):
                compare(before, invalid)

    def test_python_lines_and_branches_are_measured_separately(self):
        def report(covered, enabled=True):
            counts = dict(num_statements=10, covered_lines=covered, num_branches=2, covered_branches=1)
            return {"meta": {"branch_coverage": enabled}, "files": {"scripts/a.py": {"summary": counts}}}

        result = compare(report(1), report(9))
        self.assertIn("1/10 (10,0 %) → 9/10 (90,0 %)", result)
        self.assertIn("1/2 (50,0 %) → 1/2 (50,0 %)", result)
        for invalid in (report(1, False), report(11)):
            with self.assertRaises(ValueError):
                compare(report(1), invalid)


class CoreBuildTests(unittest.TestCase):
    def test_ctest_report_requires_all_registered_tests_to_run_and_pass_once(self):
        names = {"paint", "resize"}
        valid = '<testsuite tests="2"><testcase name="paint" status="run"/><testcase name="resize" status="run"/></testsuite>'
        self.assertIn("2 tests", verify_results(names, ElementTree.fromstring(valid)))
        for invalid in (
            valid.replace('name="resize"', 'name="other"'),
            valid.replace('name="resize"', 'name="paint"'),
            valid.replace('status="run"', 'status="disabled"', 1),
            valid.replace('/>', '><skipped/></testcase>', 1),
            valid.replace('/>', '><failure/></testcase>', 1),
            valid.replace('tests="2"', 'tests="3"'),
            valid.replace('tests="2"', 'tests="2" failures="1"'),
        ):
            with self.subTest(report=invalid), self.assertRaises(ValueError):
                verify_results(names, ElementTree.fromstring(invalid))
        with self.assertRaisesRegex(ValueError, "absents"):
            verify_results(names | {"restore"}, ElementTree.fromstring(valid))

    def test_scope_counts_each_source_once_and_ignores_test_fixtures(self):
        first, second, third = CORE_SOURCES[:3]
        with TemporaryDirectory() as directory:
            inventory = Path(directory) / "sources.tsv"
            inventory.write_text(
                f"EXECUTABLE\t{first}\nEXECUTABLE\t{first}\nOBJECT_LIBRARY\t{first}\n"
                f"OBJECT_LIBRARY\t{second}\nEXECUTABLE\t{Path(directory) / 'fixture.cpp'}\n",
                encoding="utf-8",
            )
            report = describe_scope(inventory)
            self.assertIn("Incluses dans un exécutable de test — 1\n", report)
            self.assertIn("Compilées uniquement en objets — 1\n", report)
            self.assertIn(f"Hors des cibles de tests — {len(CORE_SOURCES) - 2}\n", report)
            objects, missing = report.split("### Hors des cibles")
            self.assertNotIn(first.relative_to(CORE_DIR).as_posix(), report)
            self.assertIn(second.relative_to(CORE_DIR).as_posix(), objects)
            self.assertNotIn(second.relative_to(CORE_DIR).as_posix(), missing)
            self.assertIn(third.relative_to(CORE_DIR).as_posix(), missing)
            self.assertNotIn(str(directory), report)
            with self.assertRaisesRegex(ValueError, "Sources absentes"):
                describe_scope(inventory, require_all=True)
            with inventory.open("a", encoding="utf-8") as stream:
                for path in CORE_SOURCES[2:]:
                    stream.write(f"OBJECT_LIBRARY\t{path}\n")
            complete = describe_scope(inventory, require_all=True)
            self.assertIn("Hors des cibles de tests — 0\n", complete)

    def test_inventory_contains_all_common_translation_units(self):
        separate_client = CORE_DIR / "host/hot_attach_client.cpp"
        self.assertEqual(len(set(CORE_SOURCES)), len(CORE_SOURCES))
        self.assertEqual(set(CORE_SOURCES), set(CORE_DIR.rglob("*.cpp")) - {separate_client})

    def test_revision_tracks_code_and_ignores_checkout_line_endings(self):
        with TemporaryDirectory() as directory:
            copy = Path(directory) / "core"
            shutil.copytree(CORE_DIR, copy)
            expected = core_source_sha256()
            self.assertEqual(core_source_sha256(copy), expected)
            header = copy / "engine_types.h"
            text = header.read_bytes().replace(b"\r\n", b"\n")
            header.write_bytes(text.replace(b"\n", b"\r\n"))
            self.assertEqual(core_source_sha256(copy), expected)
            header.write_bytes(text + b"\n// Changed fixture\n")
            self.assertNotEqual(core_source_sha256(copy), expected)

    def test_incomplete_source_tree_cannot_produce_a_revision(self):
        with TemporaryDirectory() as empty, self.assertRaisesRegex(ValueError, "Source du cœur introuvable"):
            core_source_sha256(Path(empty))

    def test_cli_reports_all_artifacts_even_after_a_failure(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            valid, invalid = root / "valid.dll", root / "invalid.dll"
            record = f"{CORE_BUILD_FIELD}={core_source_sha256()}".encode("ascii")
            valid.write_bytes(record + b"\0")
            invalid.write_bytes(record)
            status, out, err = run_cli("core_build.py", root / "missing.dll", invalid, valid)
            self.assertEqual(status, 1)
            self.assertIn("missing.dll", err)
            self.assertIn(invalid.name, err)
            self.assertIn(f"{valid.name} correspond", out)
            self.assertEqual(run_cli("core_build.py", valid), (0, out, ""))

    def test_generated_marker_identifies_the_core_and_rejects_stale_artifacts(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            embedded = root / "fixture.dll"
            revision = write_core_build_header(root / "generated")
            header = (root / "generated/shared_core_build_generated.h").read_text(encoding="utf-8")
            marker = re.search(rf'"({CORE_BUILD_FIELD}=[0-9a-f]{{64}})"', header)
            self.assertIsNotNone(marker)
            embedded.write_bytes(b"MZ" + marker[1].encode("ascii") + b"\x00")
            self.assertEqual(read_core_build_sha256(embedded), revision)
            verify_core_build(embedded, revision)

            old = "1" * 64
            with self.assertRaisesRegex(ValueError, "attendu"):
                verify_core_build(embedded, old)
            with embedded.open("ab") as stream:
                stream.write(f"{CORE_BUILD_FIELD}={old}".encode("ascii") + b"\x00")
            with self.assertRaisesRegex(ValueError, "plusieurs empreintes"):
                read_core_build_sha256(embedded)

            embedded.write_bytes(b"MZ")
            self.assertIsNone(read_core_build_sha256(embedded))
            with self.assertRaisesRegex(ValueError, "ne contient pas"):
                verify_core_build(embedded, revision)


if __name__ == "__main__":
    unittest.main()
