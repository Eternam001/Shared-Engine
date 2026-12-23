"""Sources communes et empreinte de révision des builds natifs."""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import re
import sys

ENGINE_ROOT = Path(__file__).resolve().parents[1]
CORE_DIR = ENGINE_ROOT / "core"
CORE_SOURCES = tuple(CORE_DIR / source for source in (
    "runtime/core_il2cpp.cpp",
    "runtime/file_check.cpp",
    "runtime/log_files.cpp",
    "runtime/journal.cpp",
    "runtime/native_exception.cpp",
    "runtime/view_diagnostics.cpp",
    "runtime/presentation_bindings.cpp",
    "presentation/renderers/d3d11_presenter.cpp",
    "presentation/renderers/d3d12_presenter.cpp",
    "presentation/renderers/gdi_presenter.cpp",
    "presentation/win32_view.cpp",
    "presentation/view_api.cpp",
    "presentation/view_composition.cpp",
    "presentation/view_target.cpp",
    "presentation/render_target.cpp",
    "presentation/canvas_layout.cpp",
    "presentation/frame_update.cpp",
    "presentation/frame_rate.cpp",
    "presentation/window_visibility.cpp",
    "presentation/window_reveal.cpp",
    "input/input_devices.cpp",
    "input/device_bindings.cpp",
    "input/ui_event_bindings.cpp",
    "input/window_keyboard.cpp",
    "input/window_pointer.cpp",
    "sessions/static_isolation.cpp",
    "sessions/detached_ui.cpp",
    "sessions/sequence_cleanup.cpp",
    "sessions/session_context.cpp",
    "sessions/session_network.cpp",
    "sessions/session_options.cpp",
    "sessions/session_view_callbacks.cpp",
    "world/assets_purge.cpp",
    "world/animator_pool.cpp",
    "world/skin_deferral.cpp",
    "world/memory_diagnostics.cpp",
    "audio/audio_fmod.cpp",
    "audio/audio_playback.cpp",
    "world/world_entities.cpp",
    "world/camera_rendering.cpp",
    "world/scene_layers.cpp",
    "world/entity_population.cpp",
    "world/map_frustum.cpp",
    "sessions/ui_bootstrap.cpp",
    "sessions/ui_layers.cpp",
    "runtime/perf_telemetry.cpp",
    "dispatch.cpp",
))

CORE_BUILD_FIELD = "core_source_sha256"
_MARKER = CORE_BUILD_FIELD.encode("ascii") + b"="
_RECORD = re.compile(_MARKER + rb"([0-9a-f]{64})\x00")
_INPUT_SUFFIXES = {".cpp", ".h", ".hpp", ".inl", ".inc", ".json"}


def core_source_sha256(core_dir: Path = CORE_DIR) -> str:
    digest = hashlib.sha256(b"shared-engine-core-v1\x00")
    for source in CORE_SOURCES:
        relative = source.relative_to(CORE_DIR)
        if not (core_dir / relative).is_file():
            raise ValueError(f"Source du cœur introuvable : {relative.as_posix()}")
        digest.update(relative.as_posix().encode("utf-8") + b"\x00")
    digest.update(b"\x00")
    for path in sorted(core_dir.rglob("*")):
        if path.suffix not in _INPUT_SUFFIXES or not path.is_file():
            continue
        # A checkout's line-ending policy does not change the source revision.
        content = path.read_bytes().replace(b"\r\n", b"\n")
        digest.update(path.relative_to(core_dir).as_posix().encode("utf-8") + b"\x00")
        digest.update(hashlib.sha256(content).digest())
    return digest.hexdigest()


def write_core_build_header(directory: Path) -> str:
    revision = core_source_sha256()
    directory.mkdir(parents=True, exist_ok=True)
    (directory / "shared_core_build_generated.h").write_text(
        "#pragma once\n"
        "namespace shared_engine {\n"
        f'inline constexpr char CoreBuildLogLine[] = "{CORE_BUILD_FIELD}={revision}";\n'
        "}\n",
        encoding="utf-8",
        newline="\n",
    )
    return revision


def read_core_build_sha256(binary: Path) -> str | None:
    revisions = set(_RECORD.findall(binary.read_bytes()))
    if len(revisions) > 1:
        raise ValueError(f"{binary} contient plusieurs empreintes du cœur.")
    return next(iter(revisions)).decode("ascii") if revisions else None


def verify_core_build(binary: Path, expected: str) -> None:
    revision = read_core_build_sha256(binary)
    if revision is None:
        raise ValueError(f"{binary} ne contient pas d’empreinte du cœur.")
    if revision != expected:
        raise ValueError(f"{binary} a été compilé avec le cœur {revision}, attendu {expected}.")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", nargs="*", type=Path, help="DLL à comparer avec la révision des sources.")
    args = parser.parse_args()
    expected = core_source_sha256()
    print(f"{CORE_BUILD_FIELD}={expected}", flush=True)
    failed = False
    for binary in args.dll:
        try:
            verify_core_build(binary, expected)
        except (OSError, ValueError) as error:
            print(error, file=sys.stderr)
            failed = True
        else:
            print(f"{binary} correspond au cœur courant.")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
