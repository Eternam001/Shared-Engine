"""Charge les profils et les catalogues du moteur partagé."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re

from .core_build import ENGINE_ROOT

PROFILE_DIR = ENGINE_ROOT / "core/profiles"

PROFILES: dict[str, dict] = {}


def register_file_profiles() -> None:
    for path in sorted(PROFILE_DIR.glob("profile-*.json")):
        data = json.loads(path.read_text(encoding="utf-8"))
        version = data["version"]
        if not re.fullmatch(r"\d+(?:\.\d+){1,4}", version) or path.name != f"profile-{version}.json":
            raise ValueError(f"Nom de profil partagé invalide : {path.name}")
        digest = data["assembly_sha256"]
        if not re.fullmatch(r"[a-f0-9]{64}", digest) or digest in PROFILES:
            raise ValueError(f"Empreinte de profil invalide ou dupliquée : {path.name}")
        if any(not re.fullmatch(r"[a-f0-9]{64}", data[key]) for key in ("metadata_sha256", "unity_player_sha256")):
            raise ValueError(f"Empreinte de fichier client invalide : {path.name}")
        catalog = json.loads((PROFILE_DIR / f"symbols-{version}.json").read_text(encoding="utf-8"))
        if catalog["version"] != version or catalog.get("metadata_sha256") != data["metadata_sha256"]:
            raise ValueError(f"Catalogue de symboles incompatible avec {path.name}")
        PROFILES[digest] = {
            "version": version,
            "update_rva": int(data["update_rva"], 16),
            "metadata_sha256": data["metadata_sha256"],
            "unity_player_sha256": data["unity_player_sha256"],
            "champ_registre_services": data["registry_field"],
            "patch_file": path.name,
        }


def installed_assembly() -> Path:
    """Résout GameAssembly.dll depuis le manifeste Ankama Launcher ou %LOCALAPPDATA%."""
    appdata = os.environ.get("APPDATA")
    if appdata:
        release = Path(appdata) / "zaap/repositories/production/dofus/dofus3/release.json"
        if release.is_file():
            try:
                data = json.loads(release.read_text(encoding="utf-8"))
                loc = data.get("location")
                if isinstance(loc, str) and loc:
                    cand = Path(loc) / "GameAssembly.dll"
                    if cand.is_file():
                        return cand
            except (OSError, ValueError):
                pass
    local_app = os.environ.get("LOCALAPPDATA")
    if local_app:
        cand = Path(local_app) / "Ankama/Dofus-dofus3/GameAssembly.dll"
        if cand.is_file():
            return cand
    raise ValueError("GameAssembly.dll est introuvable dans l'installation Dofus. Préciser --assembly.")


def checked_profile(assembly: Path, source: bytes) -> tuple[dict, Path]:
    if not PROFILES:
        raise ValueError(
            f"Aucun profil client chargé dans {PROFILE_DIR}. "
            "Placer profile-<version>.json et symbols-<version>.json dans ce dossier avant la compilation."
        )
    profile = PROFILES.get(hashlib.sha256(source).hexdigest())
    if profile is None:
        raise ValueError("Le binaire fourni correspond à un build non vérifié.")
    metadata = assembly.parent / "Dofus_Data/il2cpp_data/Metadata/global-metadata.dat"
    if not metadata.is_file():
        metadata = assembly.parent / "global-metadata.dat"
    with metadata.open("rb") as stream:
        metadata_hash = hashlib.file_digest(stream, "sha256").hexdigest()
    if metadata_hash != profile["metadata_sha256"]:
        raise ValueError("Les métadonnées ne correspondent pas au binaire fourni.")
    return profile, metadata


# A sequence must be identified by a complete set of bindings from one client.
# Earlier catalogs can still build, but must never trigger sequence removal.
SEQUENCE_SYMBOLS = (
    "Sequence_ServiceClass",
    "Sequence_Class",
    "Sequence_QueueField",
    "Sequence_SnapshotField",
    "Sequence_IdField",
    "Sequence_RunningField",
    "Sequence_FinishedField",
    "Sequence_StepsField",
    "Sequence_IndexField",
    "Sequence_CurrentStepField",
    "Sequence_StartBlockedField",
    "Sequence_PendingField",
    "Sequence_EndEventField",
    "Sequence_StepStartEventField",
    "Sequence_StepFinishEventField",
    "Sequence_StepEventClass",
    "Sequence_StepInterface",
    "Sequence_StepCompletedEventField",
    "Sequence_StepRunningField",
    "Sequence_StepFinishedField",
    "Sequence_StepWaitingField",
    "Sequence_AnimationStepClass",
    "Sequence_AnimationActorField",
    "Sequence_AnimationContextField",
    "Sequence_ContextClass",
    "Sequence_ActorClass",
    "Sequence_EntityClass",
    "Sequence_ActorContextField",
    "Sequence_ActorAnimatorField",
    "Sequence_AnimatorClass",
    "Sequence_NextStepClass",
    "Sequence_NextActorField",
    "Sequence_NextContextField",
    "Sequence_CallbackStepClass",
    "Sequence_CallbackField",
    "Sequence_ClosureClass",
    "Sequence_ClosureSequenceField",
    "Sequence_ClosureActorField",
)


def read_symbol_catalog(version: str) -> dict:
    catalog_path = PROFILE_DIR / f"symbols-{version}.json"
    if not catalog_path.is_file():
        raise FileNotFoundError(
            f"Catalogue de symboles absent : {catalog_path}. "
            "Placer symbols-<version>.json dans core/profiles/ avant la compilation."
        )
    data = json.loads(catalog_path.read_text(encoding="utf-8"))
    symbols = data["symbols"]
    if not any(key in symbols for key in SEQUENCE_SYMBOLS):
        symbols.update(dict.fromkeys(SEQUENCE_SYMBOLS, ""))
    else:
        for key in SEQUENCE_SYMBOLS:
            value = symbols.get(key)
            if not isinstance(value, str) or not value.strip():
                raise ValueError(f"{catalog_path.name} — symbole de séquence absent ou vide {key}")
        if symbols["Sequence_QueueField"] == symbols["Sequence_SnapshotField"]:
            raise ValueError(f"{catalog_path.name} — les deux listes de séquences doivent être distinctes")
    return data


def extract_required_metadata_symbols(version: str) -> list[str]:
    """Lit les identifiants IL2CPP obfusqués directement depuis le catalogue déclaratif symbols-<version>.json."""
    data = read_symbol_catalog(version)
    syms: set[str] = set()
    for key, val in data["symbols"].items():
        if key in ("Session_PrimaryUiTagNamespace", "Session_PrimaryUiTagClass"):
            continue
        if key in SEQUENCE_SYMBOLS and not val:
            continue
        syms.add(val)
    for vals in data["arrays"].values():
        syms.update(vals)
    for entry in data["zoneRenderers"]:
        syms.add(entry["class"])
        syms.add(entry["mapField"])
    for entry in data["staticIsolation"]:
        if not entry["namespace"]:
            syms.add(entry["name"])
    return sorted(syms)


register_file_profiles()
