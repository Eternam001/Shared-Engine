"""Contrôles d’intégrité des manifestes et des métadonnées de compilation sur données fictives."""

import hashlib
from importlib.util import module_from_spec, spec_from_file_location
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import scripts
from scripts import core_build


def load_isolated(name):
    spec = spec_from_file_location(f"scripts.{name}", ROOT / "scripts" / f"{name}.py")
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class ManifestTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory()))
        with patch.object(core_build, "ENGINE_ROOT", self.root):
            self.catalog = load_isolated("profile_catalog")
        self.directory = self.catalog.PROFILE_DIR
        self.directory.mkdir(parents=True)
        self.source = b"fixture"
        self.metadata = b"fixture metadata"
        self.record = {
            "version": "1.2",
            "assembly_sha256": hashlib.sha256(self.source).hexdigest(),
            "metadata_sha256": hashlib.sha256(self.metadata).hexdigest(),
            "unity_player_sha256": "c" * 64,
            "update_rva": "0",
            "registry_field": "fixture",
        }

    def write_pair(self, version="1.2", **changes):
        profile = {**self.record, "version": version, **changes}
        catalog = {"version": version, "metadata_sha256": self.record["metadata_sha256"]}
        for prefix, data in (("profile", profile), ("symbols", catalog)):
            path = self.directory / f"{prefix}-{version}.json"
            path.write_text(json.dumps(data), encoding="utf-8")

    def test_invalid_fingerprints_are_not_registered(self):
        for field, digest in (("assembly_sha256", "0" * 63), ("metadata_sha256", "z" * 64),
                              ("unity_player_sha256", "")):
            with self.subTest(field=field):
                self.write_pair(**{field: digest})
                with self.assertRaisesRegex(ValueError, "Empreinte"):
                    self.catalog.register_file_profiles()
                self.assertFalse(self.catalog.PROFILES)

    def test_second_manifest_cannot_replace_the_first_for_the_same_digest(self):
        self.write_pair()
        self.write_pair("1.3")
        with self.assertRaisesRegex(ValueError, "dupliquée"):
            self.catalog.register_file_profiles()
        record, = self.catalog.PROFILES.values()
        self.assertEqual(record["version"], "1.2")

    def test_file_name_and_catalog_must_agree_with_the_manifest(self):
        self.write_pair()
        profile = self.directory / "profile-1.2.json"
        profile.write_text(json.dumps({**self.record, "version": "1.3"}), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Nom de profil"):
            self.catalog.register_file_profiles()
        self.write_pair()
        for version, digest in (("1.3", self.record["metadata_sha256"]), ("1.2", "d" * 64)):
            with self.subTest(version=version):
                (self.directory / "symbols-1.2.json").write_text(
                    json.dumps({"version": version, "metadata_sha256": digest}), encoding="utf-8")
                with self.assertRaisesRegex(ValueError, "incompatible"):
                    self.catalog.register_file_profiles()
                self.assertFalse(self.catalog.PROFILES)

    def test_metadata_must_match_even_when_a_valid_fallback_exists(self):
        file = self.root / "sample.bin"
        with self.assertRaisesRegex(ValueError, "Aucun profil"):
            self.catalog.checked_profile(file, self.source)
        self.write_pair()
        self.catalog.register_file_profiles()
        with self.assertRaisesRegex(ValueError, "non vérifié"):
            self.catalog.checked_profile(file, b"different")
        fallback = self.root / "global-metadata.dat"
        fallback.write_bytes(self.metadata)
        profile, found = self.catalog.checked_profile(file, self.source)
        self.assertEqual((profile["version"], found), ("1.2", fallback))
        primary = self.root / "Dofus_Data/il2cpp_data/Metadata/global-metadata.dat"
        primary.parent.mkdir(parents=True)
        primary.write_bytes(b"stale")
        with self.assertRaisesRegex(ValueError, "métadonnées"):
            self.catalog.checked_profile(file, self.source)

    def test_manifest_location_and_local_fallback_are_isolated_from_the_machine(self):
        roaming, local = self.root / "roaming", self.root / "local"
        release = roaming / "zaap/repositories/production/dofus/dofus3/release.json"
        default = local / "Ankama/Dofus-dofus3/GameAssembly.dll"
        alternate = self.root / "répertoire de test/GameAssembly.dll"
        for path in (release, default, alternate):
            path.parent.mkdir(parents=True)
        with patch.dict("os.environ", {"APPDATA": str(roaming), "LOCALAPPDATA": str(local)}):
            with self.assertRaisesRegex(ValueError, "introuvable"):
                self.catalog.installed_assembly()
            default.touch()
            for data in ("{", "{}", json.dumps({"location": str(alternate.parent)})):
                release.write_text(data, encoding="utf-8")
                self.assertEqual(self.catalog.installed_assembly(), default)
            alternate.touch()
            self.assertEqual(self.catalog.installed_assembly(), alternate)

    def test_missing_and_invalid_json_catalogs_are_distinguished(self):
        with self.assertRaises(FileNotFoundError):
            self.catalog.read_symbol_catalog("1.2")
        (self.directory / "symbols-1.2.json").write_text("{", encoding="utf-8")
        with self.assertRaises(json.JSONDecodeError):
            self.catalog.read_symbol_catalog("1.2")

    def test_sequence_bindings_require_a_complete_catalog(self):
        path = self.directory / "symbols-1.2.json"
        keys = self.catalog.SEQUENCE_SYMBOLS
        data = {"symbols": {"OtherClass": "Other"}, "arrays": {}, "zoneRenderers": [], "staticIsolation": []}

        def write(symbols):
            path.write_text(json.dumps({**data, "symbols": symbols}), encoding="utf-8")

        write(data["symbols"])
        self.assertEqual(self.catalog.extract_required_metadata_symbols("1.2"), ["Other"])
        self.assertFalse(self.catalog.read_symbol_catalog("1.2")["symbols"]["Sequence_ServiceClass"])
        for prefix in ("First", "Renamed"):
            bindings = {key: f"{prefix}{i}" for i, key in enumerate(keys)}
            write(bindings)
            self.assertEqual(self.catalog.read_symbol_catalog("1.2")["symbols"], bindings)
            self.assertEqual(self.catalog.extract_required_metadata_symbols("1.2"), sorted(bindings.values()))
        for key in keys:
            with self.subTest(key=key):
                write({k: v for k, v in bindings.items() if k != key})
                with self.assertRaisesRegex(ValueError, key):
                    self.catalog.read_symbol_catalog("1.2")
        write({**bindings, "Sequence_ActorClass": ""})
        with self.assertRaisesRegex(ValueError, "Sequence_ActorClass"):
            self.catalog.read_symbol_catalog("1.2")
        write({**bindings, "Sequence_QueueField": bindings["Sequence_SnapshotField"]})
        with self.assertRaisesRegex(ValueError, "distinctes"):
            self.catalog.read_symbol_catalog("1.2")


class ArtifactMetadataTests(unittest.TestCase):
    def setUp(self):
        self.file = Path(self.enterContext(TemporaryDirectory())) / "sample.bin"
        self.file.write_bytes(b"fixture")
        self.directory = SimpleNamespace(Size=28, VirtualAddress=16)
        self.entry = SimpleNamespace(Type=16, SizeOfData=36, AddressOfRawData=80, PointerToRawData=48,
                                     sizeof=lambda: 28)
        self.marker = (32).to_bytes(4, "little") + bytes(32)
        self.image = SimpleNamespace(
            parse_data_directories=lambda directories: None,
            DIRECTORY_ENTRY_EXPORT=SimpleNamespace(symbols=[
                SimpleNamespace(ordinal=2, name=b"Second"), SimpleNamespace(ordinal=1, name=b"First")]),
            DIRECTORY_ENTRY_DEBUG=[SimpleNamespace(struct=self.entry)],
            OPTIONAL_HEADER=SimpleNamespace(DATA_DIRECTORY={6: self.directory}),
            get_data=lambda address, size: self.marker[:size],
            get_offset_from_rva=lambda address: 48,
        )
        reader = SimpleNamespace(PE=lambda data, fast_load: self.image,
                                 DIRECTORY_ENTRY={"IMAGE_DIRECTORY_ENTRY_DEBUG": 6},
                                 DEBUG_TYPE={"IMAGE_DEBUG_TYPE_REPRO": 16})
        with patch.dict(sys.modules, {"pefile": reader}):
            validation = load_isolated("artifact_validation")
        validation.EXPECTED_VERSION_DLL_EXPORTS = ((1, "First"), (2, "Second"))
        self.verify = validation.verify_standalone_version_dll_exports

    def test_export_order_is_irrelevant_but_missing_or_changed_ordinals_are_rejected(self):
        self.verify(self.file)
        self.image.DIRECTORY_ENTRY_EXPORT.symbols[0].ordinal = 3
        with self.assertRaisesRegex(RuntimeError, "Exports inattendus"):
            self.verify(self.file)
        del self.image.DIRECTORY_ENTRY_EXPORT
        with self.assertRaisesRegex(RuntimeError, "aucune table"):
            self.verify(self.file)

    def test_absent_directory_is_distinct_from_a_truncated_directory(self):
        self.image.DIRECTORY_ENTRY_DEBUG = []
        self.directory.Size = 0
        with self.assertRaisesRegex(RuntimeError, "Répertoire"):
            self.verify(self.file)
        self.directory.VirtualAddress = 0
        self.verify(self.file)

    def test_reproducibility_record_rejects_bad_type_size_and_location(self):
        for field, value, reason in (("Type", 0, "déterministe"), ("SizeOfData", 35, "déterministe"),
                                     ("PointerToRawData", 47, "invalide")):
            with self.subTest(field=field), patch.object(self.entry, field, value):
                with self.assertRaisesRegex(RuntimeError, reason):
                    self.verify(self.file)
        for marker in (self.marker[:-1], bytes(36)):
            with self.subTest(length=len(marker)), patch.object(self, "marker", marker):
                with self.assertRaisesRegex(RuntimeError, "invalide"):
                    self.verify(self.file)


class BuildWorkspaceTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory())) / "sortie éphémère"
        self.root.mkdir()
        profiles = SimpleNamespace(HOT_ATTACH_CLIENT_SOURCE=self.root / "unused.cpp")
        with patch.object(scripts, "patch_profiles", profiles, create=True), patch.dict(sys.modules, {
            "scripts.profile_catalog": SimpleNamespace(checked_profile=None, installed_assembly=None),
            "scripts.artifact_validation": SimpleNamespace(verify_standalone_version_dll_exports=None),
        }):
            self.build = load_isolated("build_standalone")
        self.vcvars = self.root / "VS/VC/Auxiliary/Build/vcvars64.bat"

    def test_missing_private_files_are_named_before_any_import_of_build_dependencies(self):
        entry = self.root / "scripts/build_standalone.py"
        entry.parent.mkdir()
        entry.write_bytes((ROOT / "scripts/build_standalone.py").read_bytes())
        directory = self.root / "core/profiles"
        for added, expected in (
            (None, ("profile-<version>.json", "symbols-<version>.json")),
            ("symbols-1.0.json", ("profile-1.0.json",)),
            ("profile-2.0.json", ("symbols-2.0.json",)),
        ):
            with self.subTest(added=added):
                if added:
                    directory.mkdir(parents=True, exist_ok=True)
                    (directory / added).touch()
                result = subprocess.run(
                    [sys.executable, "-B", "-S", "-X", "utf8", str(entry)],
                    capture_output=True, encoding="utf-8", timeout=10,
                )
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn("Traceback", result.stderr)
                self.assertIn("GitHub", result.stderr)
                for name in expected:
                    self.assertIn(name, result.stderr)

    def test_older_symbol_catalogue_can_coexist_with_a_complete_pair(self):
        for name in ("symbols-1.0.json", "profile-2.0.json", "symbols-2.0.json"):
            (self.root / name).touch()
        self.build._check_private_files(self.root)

    def test_workspace_lock_is_exclusive_and_released_after_exception(self):
        if os.name != "nt":
            import fcntl

            def locking(fd, mode, size):
                self.assertEqual(size, 1)
                fcntl.flock(fd, mode)

            lock_api = SimpleNamespace(locking=locking, LK_NBLCK=fcntl.LOCK_EX | fcntl.LOCK_NB)
            self.enterContext(patch.dict(sys.modules, {"msvcrt": lock_api}))
        lock = self.build._lock_work_directory
        directory = self.root / "first"
        with self.assertRaisesRegex(OSError, "interrupted"):
            with lock(directory), lock(self.root / "second"):
                with self.assertRaisesRegex(RuntimeError, "déjà"):
                    with lock(directory):
                        self.fail("Concurrent access to the same output directory")
                raise OSError("interrupted")
        with lock(directory):
            self.assertTrue(directory.is_dir())

    def test_toolchain_discovery_requires_a_complete_installation(self):
        if os.name != "nt":
            with self.assertRaisesRegex(RuntimeError, "Windows"):
                self.build.vcvars64_path()
            return
        locator = self.root / "Microsoft Visual Studio/Installer/vswhere.exe"
        with patch.dict(os.environ, {"ProgramFiles(x86)": str(self.root)}), patch.object(
            subprocess, "check_output"
        ) as locate:
            with self.assertRaisesRegex(RuntimeError, "vswhere"):
                self.build.vcvars64_path()
            locate.assert_not_called()
            locator.parent.mkdir(parents=True)
            locator.touch()
            for output in ("\r\n", f"{self.root / 'VS'}\r\n"):
                locate.return_value = output
                with self.assertRaisesRegex(RuntimeError, "vcvars64"):
                    self.build.vcvars64_path()
            self.vcvars.parent.mkdir(parents=True)
            self.vcvars.touch()
            self.assertEqual(self.build.vcvars64_path(), self.vcvars)
            self.assertEqual(locate.call_args.args[0][0], str(locator))

    def test_resource_script_preserves_unicode_paths_and_is_not_published_on_timeout(self):
        with patch.object(subprocess, "run") as run:
            run.side_effect = subprocess.TimeoutExpired("msbuild", 120)
            with self.assertRaises(subprocess.TimeoutExpired):
                self.build.build_loading_resource(self.vcvars, self.root)
            self.assertFalse(list(self.root.glob("*.rc")))
            run.side_effect = None
            script, result = self.build.build_loading_resource(self.vcvars, self.root)
        command = run.call_args.args[0]
        self.assertIn(f"/p:OutputPath={self.root / 'loading'}{os.sep}", command)
        self.assertTrue(run.call_args.kwargs["check"])
        self.assertGreater(run.call_args.kwargs["timeout"], 0)
        source = script.read_text(encoding="utf-8")
        self.assertTrue(source.startswith("#pragma code_page(65001)"))
        executable = self.root / "loading/SharedLoading.exe"
        self.assertIn(f'RCDATA "{executable.as_posix()}"', source)
        self.assertEqual(result, script.with_suffix(".res"))


if __name__ == "__main__":
    unittest.main()
