"""Validate and derive deterministic editing plans without rendering media."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat as stat_module
import sys
import tempfile
from typing import Any


FPS = 30
HEX = frozenset("0123456789abcdef")
PHASES = frozenset({"setup", "change", "hold", "exit"})
ASSET_STATUSES = frozenset({"ready", "missing", "planned"})
HERE = Path(__file__).resolve().parent
CANDIDATE_ROOT = HERE.parents[4]


def _containing_repository(path: Path) -> Path:
    for directory in (path, *path.parents):
        if (directory / ".git").exists():
            return directory.resolve()
    return CANDIDATE_ROOT


TOOL_REPOSITORY = _containing_repository(HERE)


def _issue(code: str, path: str, message: str) -> dict[str, str]:
    return {"code": code, "path": path, "message": message}


def _integer(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool) and value >= 0


def _text(value: Any) -> bool:
    return isinstance(value, str) and bool(value.strip())


def _sha256(value: Any) -> bool:
    return isinstance(value, str) and len(value) == 64 and all(char in HEX for char in value.lower())


def _frame(ms: int, fps: int = FPS) -> int:
    return (ms * fps + 500) // 1000


def _is_within(path: Path, root: Path) -> bool:
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False


def _is_link_or_reparse(path: Path) -> bool:
    try:
        stat = path.lstat()
    except (OSError, ValueError):
        return False
    reparse = getattr(stat, "st_file_attributes", 0) & getattr(stat_module, "FILE_ATTRIBUTE_REPARSE_POINT", 0)
    is_junction = getattr(path, "is_junction", lambda: False)()
    return path.is_symlink() or is_junction or bool(reparse)


def _ancestor_has_link(path: Path) -> bool:
    for current in (path, *path.parents):
        if _is_link_or_reparse(current):
            return True
    return False


def _path_has_link(path: Path, root: Path) -> bool:
    current = path
    while _is_within(current, root):
        if _is_link_or_reparse(current):
            return True
        if current == root:
            break
        current = current.parent
    return False


def _inspect_catalog(catalog: Any) -> tuple[dict[str, dict[str, Any]], list[dict[str, str]]]:
    issues: list[dict[str, str]] = []
    if not isinstance(catalog, dict):
        return {}, [_issue("catalog.type", "catalog", "catalog must be an object")]
    if type(catalog.get("schema_version")) is not int or catalog.get("schema_version") != 1:
        issues.append(_issue("catalog.schema_version", "catalog.schema_version", "catalog schema_version must be integer 1"))
    if not isinstance(catalog.get("cards"), list):
        issues.append(_issue("catalog.cards", "catalog.cards", "catalog cards must be an array"))
        return {}, issues
    cards = {}
    for index, card in enumerate(catalog["cards"]):
        path = f"catalog.cards[{index}]"
        if not isinstance(card, dict):
            issues.append(_issue("catalog.card_type", path, "catalog card must be an object"))
            continue
        card_id = card.get("id")
        valid_shape = _text(card_id)
        valid_shape = valid_shape and isinstance(card.get("intents"), list) and all(_text(x) for x in card["intents"])
        valid_shape = valid_shape and isinstance(card.get("input_types"), list) and all(_text(x) for x in card["input_types"])
        valid_shape = valid_shape and _text(card.get("engine"))
        if not valid_shape:
            issues.append(_issue("catalog.card_shape", path, "card needs string id, string arrays intents/input_types, and string engine"))
            continue
        if card_id in cards:
            issues.append(_issue("catalog.duplicate_id", f"{path}.id", "catalog card id must be unique"))
            continue
        cards[card_id] = card
    return cards, issues


def _catalog_cards(catalog: Any) -> dict[str, dict[str, Any]]:
    return _inspect_catalog(catalog)[0]


def select_recipes(catalog: dict, intent: str, input_type: str, engine: str) -> list[dict]:
    """Return cards that match all three v1 selection attributes."""
    return [
        card for card in _catalog_cards(catalog).values()
        if intent in card["intents"] and input_type in card["input_types"] and engine == card["engine"]
    ]


def validate_plan(document: dict, catalog: dict | None = None, *, asset_root: str | None = None) -> dict:
    """Validate a JSON-shaped plan and return stable structured diagnostics."""
    errors: list[dict[str, str]] = []
    warnings: list[dict[str, str]] = []
    if not isinstance(document, dict):
        errors.append(_issue("document.type", "$", "document must be an object"))
        return _result(errors, warnings, False, False)

    if type(document.get("schema_version")) is not int or document.get("schema_version") != 1:
        errors.append(_issue("schema_version.unsupported", "schema_version", "schema_version must be 1"))
    fps = document.get("fps")
    if type(fps) is not int or fps != FPS:
        errors.append(_issue("fps.unsupported", "fps", "fps must be integer 30"))
        fps = FPS
    duration = document.get("duration_ms")
    duration_ok = _integer(duration) and duration > 0
    if not duration_ok:
        errors.append(_issue("duration.invalid", "duration_ms", "duration_ms must be a positive integer"))
        duration = 0

    narration = document.get("narration")
    alignment = None
    if not isinstance(narration, dict):
        errors.append(_issue("narration.type", "narration", "narration must be an object"))
    else:
        if not _sha256(narration.get("source_sha256")):
            errors.append(_issue("narration.sha256", "narration.source_sha256", "source_sha256 must be 64 hexadecimal characters"))
        alignment = narration.get("alignment_status")
        if not isinstance(alignment, str) or alignment not in {"measured", "estimated"}:
            errors.append(_issue("narration.alignment_status", "narration.alignment_status", "alignment_status must be measured or estimated"))
        elif alignment == "estimated":
            warnings.append(_issue("narration.estimated", "narration.alignment_status", "estimated alignment is draft-only and cannot be derived"))

    phrases_raw = document.get("phrases")
    if not isinstance(phrases_raw, list):
        errors.append(_issue("phrases.type", "phrases", "phrases must be an array"))
        phrases_raw = []
    phrases: dict[str, dict[str, Any]] = {}
    previous_end = -1
    for index, phrase in enumerate(phrases_raw):
        path = f"phrases[{index}]"
        if not isinstance(phrase, dict):
            errors.append(_issue("phrase.type", path, "phrase must be an object"))
            continue
        phrase_id = phrase.get("id")
        if not _text(phrase_id):
            errors.append(_issue("phrase.id", f"{path}.id", "phrase id must be non-empty"))
        elif phrase_id in phrases:
            errors.append(_issue("phrase.duplicate_id", f"{path}.id", "phrase id must be unique"))
        else:
            phrases[phrase_id] = phrase
        if not _text(phrase.get("text")):
            errors.append(_issue("phrase.text", f"{path}.text", "phrase text must be non-empty"))
        start, end = phrase.get("start_ms"), phrase.get("end_ms")
        if not _integer(start) or not _integer(end) or end <= start:
            errors.append(_issue("phrase.interval", path, "phrase interval must have non-negative integer bounds and positive length"))
            continue
        if start < previous_end:
            errors.append(_issue("phrase.overlap", path, "phrases must be ordered and non-overlapping"))
        previous_end = end
        if duration_ok and end > duration:
            errors.append(_issue("phrase.outside_duration", path, "phrase must be within duration_ms"))

    assets_raw = document.get("assets")
    if not isinstance(assets_raw, list):
        errors.append(_issue("assets.type", "assets", "assets must be an array"))
        assets_raw = []
    assets: dict[str, dict[str, Any]] = {}
    ready_assets: list[tuple[int, dict[str, Any]]] = []
    unavailable = False
    for index, asset in enumerate(assets_raw):
        path = f"assets[{index}]"
        if not isinstance(asset, dict):
            errors.append(_issue("asset.type", path, "asset must be an object"))
            continue
        asset_id = asset.get("id")
        if not _text(asset_id):
            errors.append(_issue("asset.id", f"{path}.id", "asset id must be non-empty"))
        elif asset_id in assets:
            errors.append(_issue("asset.duplicate_id", f"{path}.id", "asset id must be unique"))
        else:
            assets[asset_id] = asset
        status = asset.get("status")
        if not isinstance(status, str) or status not in ASSET_STATUSES:
            errors.append(_issue("asset.status", f"{path}.status", "asset status must be ready, missing, or planned"))
        elif status == "ready":
            if not _text(asset.get("source")):
                errors.append(_issue("asset.source", f"{path}.source", "ready asset needs a source"))
            if not _sha256(asset.get("sha256")):
                errors.append(_issue("asset.sha256", f"{path}.sha256", "ready asset needs a SHA256 hash"))
            ready_assets.append((index, asset))
        else:
            unavailable = True

    scenes_raw = document.get("scenes")
    if not isinstance(scenes_raw, list):
        errors.append(_issue("scenes.type", "scenes", "scenes must be an array"))
        scenes_raw = []
    scene_ids: set[str] = set()
    event_ids: set[str] = set()
    assigned: dict[str, int] = {}
    previous_scene_end = None
    for index, scene in enumerate(scenes_raw):
        path = f"scenes[{index}]"
        if not isinstance(scene, dict):
            errors.append(_issue("scene.type", path, "scene must be an object"))
            continue
        scene_id = scene.get("id")
        if not _text(scene_id):
            errors.append(_issue("scene.id", f"{path}.id", "scene id must be non-empty"))
        elif scene_id in scene_ids:
            errors.append(_issue("scene.duplicate_id", f"{path}.id", "scene id must be unique"))
        else:
            scene_ids.add(scene_id)
        start, end = scene.get("start_ms"), scene.get("end_ms")
        interval_ok = _integer(start) and _integer(end) and end > start
        if not interval_ok:
            errors.append(_issue("scene.interval", path, "scene interval must have non-negative integer bounds and positive length"))
        else:
            if index == 0 and start != 0:
                errors.append(_issue("scene.start_gap", f"{path}.start_ms", "first scene must start at zero"))
            if previous_scene_end is not None and start != previous_scene_end:
                errors.append(_issue("scene.not_contiguous", f"{path}.start_ms", "scenes must meet without gaps or overlaps"))
            previous_scene_end = end
            if _frame(end, fps) <= _frame(start, fps):
                errors.append(_issue("scene.zero_frames", path, "scene has zero frames after rounding"))
        for field in ("intent", "visual_type", "purpose", "final_state"):
            if not _text(scene.get(field)):
                errors.append(_issue(f"scene.{field}", f"{path}.{field}", f"{field} must be non-empty"))
        phrase_ids = scene.get("phrase_ids")
        if not isinstance(phrase_ids, list):
            errors.append(_issue("scene.phrase_ids", f"{path}.phrase_ids", "phrase_ids must be an array"))
            phrase_ids = []
        if not phrase_ids and not _text(scene.get("hold_reason")):
            errors.append(_issue("scene.hold_reason", f"{path}.hold_reason", "a scene without narration needs a hold reason"))
        for phrase_id in phrase_ids:
            if not _text(phrase_id):
                errors.append(_issue("scene.phrase_id", f"{path}.phrase_ids", "each phrase reference must be a non-empty string"))
                continue
            if phrase_id not in phrases:
                errors.append(_issue("scene.unknown_phrase", f"{path}.phrase_ids", "referenced phrase does not exist"))
                continue
            assigned[phrase_id] = assigned.get(phrase_id, 0) + 1
            phrase = phrases[phrase_id]
            if interval_ok and _integer(phrase.get("start_ms")) and _integer(phrase.get("end_ms")):
                if not (start <= phrase["start_ms"] and phrase["end_ms"] <= end):
                    errors.append(_issue("phrase.not_contained", f"{path}.phrase_ids", "v1 scenes must contain each referenced whole phrase"))
        asset_ids = scene.get("asset_ids")
        if not isinstance(asset_ids, list):
            errors.append(_issue("scene.asset_ids", f"{path}.asset_ids", "asset_ids must be an array"))
        else:
            for asset_id in asset_ids:
                if not _text(asset_id):
                    errors.append(_issue("scene.asset_id", f"{path}.asset_ids", "each asset reference must be a non-empty string"))
                    continue
                if asset_id not in assets:
                    errors.append(_issue("scene.unknown_asset", f"{path}.asset_ids", "referenced asset does not exist"))
        recipe_id = scene.get("recipe_id")
        if recipe_id is not None:
            if not _text(recipe_id):
                errors.append(_issue("recipe.id", f"{path}.recipe_id", "recipe_id must be null or a non-empty string"))
                recipe_id = None
            cards = _catalog_cards(catalog)
            if recipe_id is not None and recipe_id not in cards:
                errors.append(_issue("recipe.unknown", f"{path}.recipe_id", "recipe is not present in the catalog"))
            elif recipe_id is not None:
                card = cards[recipe_id]
                if scene.get("intent") not in card["intents"] or scene.get("visual_type") not in card["input_types"]:
                    errors.append(_issue("recipe.incompatible", f"{path}.recipe_id", "recipe does not match scene intent and input type"))
        events = scene.get("events")
        if not isinstance(events, list):
            errors.append(_issue("scene.events", f"{path}.events", "events must be an array"))
            events = []
        if interval_ok:
            duration_frames = _frame(end, fps) - _frame(start, fps)
            if 0 < duration_frames < 10:
                warnings.append(_issue("scene.short", path, "scene is shorter than 10 frames after rounding"))
            if duration_frames >= 90 and not events:
                warnings.append(_issue("scene.sparse_long", path, "scene is at least three seconds long and has no motion events"))
        for event_index, event in enumerate(events):
            event_path = f"{path}.events[{event_index}]"
            if not isinstance(event, dict):
                errors.append(_issue("event.type", event_path, "event must be an object"))
                continue
            event_id = event.get("id")
            if not _text(event_id):
                errors.append(_issue("event.id", f"{event_path}.id", "event id must be non-empty"))
            elif event_id in event_ids:
                errors.append(_issue("event.duplicate_id", f"{event_path}.id", "event id must be unique across the plan"))
            else:
                event_ids.add(event_id)
            at = event.get("at_ms")
            if not _integer(at):
                errors.append(_issue("event.time", f"{event_path}.at_ms", "event time must be a non-negative integer"))
            elif interval_ok:
                if not (start <= at < end):
                    errors.append(_issue("event.outside_scene_ms", f"{event_path}.at_ms", "event is outside the raw half-open scene interval"))
                if not (_frame(start, fps) <= _frame(at, fps) < _frame(end, fps)):
                    errors.append(_issue("event.outside_scene_frames", f"{event_path}.at_ms", "event is outside the half-open scene after frame rounding"))
            phase = event.get("phase")
            if not isinstance(phase, str) or phase not in PHASES:
                errors.append(_issue("event.phase", f"{event_path}.phase", "event phase is invalid"))
            for field in ("action", "target"):
                if not _text(event.get(field)):
                    errors.append(_issue(f"event.{field}", f"{event_path}.{field}", f"event {field} must be non-empty"))
    if not scenes_raw:
        errors.append(_issue("scenes.empty", "scenes", "at least one scene is required"))
    elif duration_ok and previous_scene_end != duration:
        errors.append(_issue("scene.end_gap", "scenes", "last scene must end at duration_ms"))
    for phrase_id in phrases:
        count = assigned.get(phrase_id, 0)
        if count == 0:
            errors.append(_issue("phrase.unassigned", "scenes", f"phrase {phrase_id} is not assigned"))
        elif count > 1:
            errors.append(_issue("phrase.assigned_multiple", "scenes", f"phrase {phrase_id} is assigned more than once"))

    cues_raw = document.get("audio_cues")
    if not isinstance(cues_raw, list):
        errors.append(_issue("audio_cues.type", "audio_cues", "audio_cues must be an array"))
        cues_raw = []
    cue_ids: set[str] = set()
    for index, cue in enumerate(cues_raw):
        path = f"audio_cues[{index}]"
        if not isinstance(cue, dict):
            errors.append(_issue("audio_cue.type", path, "audio cue must be an object"))
            continue
        cue_id = cue.get("id")
        if not _text(cue_id):
            errors.append(_issue("audio_cue.id", f"{path}.id", "audio cue id must be non-empty"))
        elif cue_id in cue_ids:
            errors.append(_issue("audio_cue.duplicate_id", f"{path}.id", "audio cue id must be unique"))
        else:
            cue_ids.add(cue_id)
        at = cue.get("at_ms")
        if not _integer(at):
            errors.append(_issue("audio_cue.time", f"{path}.at_ms", "audio cue time must be a non-negative integer"))
        elif duration_ok and not (0 <= _frame(at, fps) < _frame(duration, fps)):
            errors.append(_issue("audio_cue.outside_duration_frames", f"{path}.at_ms", "audio cue is outside duration after frame rounding"))
        if not _text(cue.get("purpose")):
            errors.append(_issue("audio_cue.purpose", f"{path}.purpose", "audio cue purpose must be non-empty"))
        cue_asset_id = cue.get("asset_id")
        if not _text(cue_asset_id):
            errors.append(_issue("audio_cue.asset_id", f"{path}.asset_id", "audio cue asset_id must be a non-empty string"))
        elif cue_asset_id not in assets:
            errors.append(_issue("audio_cue.unknown_asset", f"{path}.asset_id", "audio cue asset does not exist"))

    if catalog is not None:
        _, catalog_issues = _inspect_catalog(catalog)
        errors.extend(catalog_issues)

    media_verified = False
    if asset_root is not None:
        media_verified = _verify_media(asset_root, ready_assets, errors)
    elif ready_assets:
        warnings.append(_issue("asset.unverified", "assets", "ready assets were not read because asset_root was not supplied"))
    planning_ready = not errors and alignment == "measured" and not unavailable and media_verified
    return _result(errors, warnings, media_verified, planning_ready)


def _verify_media(asset_root: str, ready_assets: list[tuple[int, dict[str, Any]]], errors: list[dict[str, str]]) -> bool:
    root = Path(asset_root)
    if not root.exists() or not root.is_dir() or _ancestor_has_link(root):
        errors.append(_issue("asset_root.invalid", "asset_root", "asset_root must be an existing real directory"))
        return False
    root = root.resolve()
    all_verified = True
    for index, asset in ready_assets:
        if not _text(asset.get("source")) or not _sha256(asset.get("sha256")):
            all_verified = False
            continue
        if "\x00" in asset["source"]:
            errors.append(_issue("asset.path_invalid", f"assets[{index}].source", "asset source is not a valid filesystem path"))
            all_verified = False
            continue
        lexical = root / Path(asset["source"])
        try:
            absolute = lexical.absolute()
        except (OSError, ValueError):
            errors.append(_issue("asset.path_invalid", f"assets[{index}].source", "asset source is not a valid filesystem path"))
            all_verified = False
            continue
        if not _is_within(absolute, root):
            errors.append(_issue("asset.path_escape", f"assets[{index}].source", "asset source escapes asset_root"))
            all_verified = False
            continue
        try:
            linked = _path_has_link(absolute, root)
        except (OSError, ValueError):
            errors.append(_issue("asset.path_invalid", f"assets[{index}].source", "asset source is not a valid filesystem path"))
            all_verified = False
            continue
        if linked:
            errors.append(_issue("asset.link_forbidden", f"assets[{index}].source", "asset source traverses a symlink or junction"))
            all_verified = False
            continue
        try:
            resolved = absolute.resolve(strict=True)
        except ValueError:
            errors.append(_issue("asset.path_invalid", f"assets[{index}].source", "asset source is not a valid filesystem path"))
            all_verified = False
            continue
        except OSError:
            errors.append(_issue("asset.missing", f"assets[{index}].source", "ready asset file does not exist"))
            all_verified = False
            continue
        if not _is_within(resolved, root):
            errors.append(_issue("asset.path_escape", f"assets[{index}].source", "asset source resolves outside asset_root"))
            all_verified = False
            continue
        if not resolved.is_file():
            errors.append(_issue("asset.not_file", f"assets[{index}].source", "ready asset source must be a file"))
            all_verified = False
            continue
        digest = hashlib.sha256()
        try:
            with resolved.open("rb") as handle:
                for chunk in iter(lambda: handle.read(1024 * 1024), b""):
                    digest.update(chunk)
        except OSError as exc:
            errors.append(_issue("asset.read_error", f"assets[{index}].source", f"asset could not be read: {exc.__class__.__name__}"))
            all_verified = False
            continue
        if digest.hexdigest().lower() != asset["sha256"].lower():
            errors.append(_issue("asset.hash_mismatch", f"assets[{index}].sha256", "asset content does not match SHA256"))
            all_verified = False
    return all_verified


def _result(errors, warnings, media_verified, planning_ready):
    return {
        "valid": not errors,
        "errors": errors,
        "warnings": warnings,
        "media_verified": bool(media_verified),
        "planning_ready": bool(planning_ready),
        "production_ready": False,
        "production_validated": False,
    }


def derive_plan(document: dict, catalog: dict | None = None, *, asset_root: str | None = None) -> dict:
    """Derive frame-based planning data; never claim production validation."""
    validation = validate_plan(document, catalog, asset_root=asset_root)
    if not validation["valid"]:
        codes = ", ".join(item["code"] for item in validation["errors"])
        raise ValueError(f"invalid plan: {codes}")
    if document["narration"]["alignment_status"] != "measured":
        raise ValueError("measured alignment is required to derive exact frames")
    canonical_source = json.dumps(
        document,
        sort_keys=True,
        ensure_ascii=False,
        separators=(",", ":"),
        allow_nan=False,
    ).encode("utf-8")
    source_plan_sha256 = hashlib.sha256(canonical_source).hexdigest()
    scenes = []
    cut_points = []
    motion_events = []
    readable = []
    for scene in document["scenes"]:
        start_frame = _frame(scene["start_ms"])
        end_frame = _frame(scene["end_ms"])
        if not cut_points:
            cut_points.append(start_frame)
        cut_points.append(end_frame)
        item = {
            "id": scene["id"], "start_frame": start_frame, "end_frame": end_frame,
            "duration_frames": end_frame - start_frame, "intent": scene["intent"],
            "purpose": scene["purpose"], "final_state": scene["final_state"],
            "recipe_id": scene.get("recipe_id"), "phrase_ids": list(scene["phrase_ids"]),
            "asset_ids": list(scene["asset_ids"]),
        }
        scenes.append(item)
        readable.append(f'{scene["id"]}: frames {start_frame}-{end_frame} | {scene["purpose"]} | final: {scene["final_state"]}')
        for event in scene["events"]:
            motion_events.append({**event, "scene_id": scene["id"], "frame": _frame(event["at_ms"])})
    audio_cues = [{**cue, "frame": _frame(cue["at_ms"])} for cue in document["audio_cues"]]
    missing = [asset["id"] for asset in document["assets"] if asset["status"] in {"missing", "planned"}]
    return {
        "schema_version": 1,
        "source_plan_schema_version": document["schema_version"],
        "source_plan_sha256": source_plan_sha256,
        "narration": {key: document["narration"][key] for key in ("source_sha256", "alignment_status")},
        "fps": FPS,
        "duration_frames": _frame(document["duration_ms"]),
        "cut_points": cut_points,
        "scenes": scenes,
        "motion_events": motion_events,
        "audio_cues": audio_cues,
        "missing_assets": missing,
        "readable_plan": "\n".join(readable),
        "quantization": {"formula": "(ms*fps+500)//1000", "boundary_errors_ms": [_frame(ms) * 1000 / FPS - ms for ms in [scene["start_ms"] for scene in document["scenes"]] + [document["duration_ms"]]]},
        "media_verified": validation["media_verified"],
        "planning_ready": validation["planning_ready"],
        "production_ready": False,
        "production_validated": False,
    }


def _read_json(path: str) -> Any:
    with Path(path).open("r", encoding="utf-8") as handle:
        return json.load(handle)


def _write_new_directory(output_dir: str, payload: dict, protected_roots: list[str] | None = None) -> None:
    destination = Path(output_dir)
    if not destination.is_absolute():
        raise ValueError("output directory must be an explicit absolute path")
    destination = destination.absolute()
    protected = [TOOL_REPOSITORY]
    for item in protected_roots or []:
        root = Path(item)
        if not root.is_absolute() or not root.exists() or not root.is_dir():
            raise ValueError("each protected root must be an existing absolute directory")
        protected.append(root.resolve(strict=True))
    if any(_is_within(destination, root) for root in protected):
        raise ValueError("output directory must be outside protected repositories and roots")
    if destination.exists():
        raise FileExistsError("output directory already exists")
    parent = destination.parent
    if not parent.exists() or not parent.is_dir():
        raise ValueError("output parent directory must already exist")
    resolved_parent = parent.resolve(strict=True)
    resolved_destination = resolved_parent / destination.name
    if any(_is_within(resolved_destination, root) for root in protected):
        raise ValueError("resolved output directory must be outside protected repositories and roots")
    temporary = Path(tempfile.mkdtemp(prefix=f".{destination.name}.", dir=parent))
    try:
        output = temporary / "derived-plan.json"
        with output.open("x", encoding="utf-8", newline="\n") as handle:
            json.dump(payload, handle, ensure_ascii=False, indent=2)
            handle.write("\n")
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temporary, destination)
    except Exception:
        shutil.rmtree(temporary, ignore_errors=True)
        raise


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    validate = sub.add_parser("validate")
    validate.add_argument("document")
    validate.add_argument("--catalog")
    validate.add_argument("--asset-root")
    derive = sub.add_parser("derive")
    derive.add_argument("document")
    derive.add_argument("--catalog")
    derive.add_argument("--asset-root")
    derive.add_argument("--output-dir", required=True)
    derive.add_argument("--protected-root", action="append", default=[])
    select = sub.add_parser("select")
    select.add_argument("catalog")
    select.add_argument("--intent", required=True)
    select.add_argument("--input-type", required=True)
    select.add_argument("--engine", required=True)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = _parser().parse_args(argv)
    try:
        if args.command == "select":
            result = select_recipes(_read_json(args.catalog), args.intent, args.input_type, args.engine)
            print(json.dumps(result, ensure_ascii=False, indent=2))
            return 0
        document = _read_json(args.document)
        catalog = _read_json(args.catalog) if args.catalog else None
        if args.command == "validate":
            result = validate_plan(document, catalog, asset_root=args.asset_root)
            print(json.dumps(result, ensure_ascii=False, indent=2))
            return 0 if result["valid"] else 1
        result = derive_plan(document, catalog, asset_root=args.asset_root)
        _write_new_directory(args.output_dir, result, args.protected_root)
        print(json.dumps({"written": str(Path(args.output_dir) / "derived-plan.json")}, ensure_ascii=False))
        return 0
    except (OSError, ValueError, TypeError, json.JSONDecodeError) as exc:
        print(json.dumps({"error": {"code": "cli.failed", "path": "$", "message": str(exc)}}, ensure_ascii=False), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
