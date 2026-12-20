import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock


TOOL_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOL_DIR))

from plan import derive_plan, select_recipes, validate_plan


def valid_document():
    return {
        "schema_version": 1,
        "fps": 30,
        "duration_ms": 6000,
        "narration": {"source_sha256": "0" * 64, "alignment_status": "measured"},
        "phrases": [
            {"id": "p1", "text": "first", "start_ms": 500, "end_ms": 2000},
            {"id": "p2", "text": "second", "start_ms": 3000, "end_ms": 5000},
        ],
        "scenes": [
            {
                "id": "s1", "start_ms": 0, "end_ms": 2500,
                "phrase_ids": ["p1"], "intent": "compare", "visual_type": "diagram",
                "purpose": "compare choices", "final_state": "both choices visible",
                "hold_reason": "", "recipe_id": None,
                "events": [{"id": "e1", "at_ms": 1000, "phase": "change", "action": "show both", "target": "choices"}],
                "asset_ids": [],
            },
            {
                "id": "s2", "start_ms": 2500, "end_ms": 6000,
                "phrase_ids": ["p2"], "intent": "explain", "visual_type": "diagram",
                "purpose": "explain result", "final_state": "result visible",
                "hold_reason": "", "recipe_id": None,
                "events": [], "asset_ids": [],
            },
        ],
        "assets": [],
        "audio_cues": [],
    }


CATALOG = {
    "schema_version": 1,
    "cards": [
        {"id": "compare-card", "intents": ["compare"], "input_types": ["diagram"], "engine": "remotion", "card_path": "cards/a.md", "implementation_path": "src/a.tsx"},
        {"id": "other", "intents": ["explain"], "input_types": ["text"], "engine": "remotion", "card_path": "cards/b.md", "implementation_path": "src/b.tsx"},
    ],
}


def error_codes(result):
    return {item["code"] for item in result["errors"]}


class ValidationTests(unittest.TestCase):
    def test_real_silence_and_phrase_gaps_are_valid(self):
        result = validate_plan(valid_document())
        self.assertTrue(result["valid"], result)
        self.assertFalse(result["planning_ready"])
        self.assertFalse(result["media_verified"])
        self.assertFalse(result["production_ready"])
        self.assertFalse(result["production_validated"])

    def test_malformed_json_shapes_return_structured_errors_without_crashing(self):
        malformed = [None, [], {}, {"schema_version": 1, "fps": True, "duration_ms": "six", "phrases": {}, "scenes": [None], "assets": "x", "audio_cues": [False]}]
        for value in malformed:
            with self.subTest(value=value):
                result = validate_plan(value)
                self.assertFalse(result["valid"])
                self.assertTrue(result["errors"])
                for error in result["errors"]:
                    self.assertEqual(set(error), {"code", "path", "message"})

    def test_nested_unhashable_values_are_structured_errors(self):
        mutations = [
            (lambda d: d["narration"].update(alignment_status=[]), "narration.alignment_status"),
            (lambda d: d["assets"].append({"id": "a", "status": []}), "asset.status"),
            (lambda d: d["scenes"][0].update(phrase_ids=[{}]), "scene.phrase_id"),
            (lambda d: d["scenes"][0].update(asset_ids=[[]]), "scene.asset_id"),
            (lambda d: d["scenes"][0].update(recipe_id={}), "recipe.id"),
            (lambda d: d["scenes"][0]["events"][0].update(phase=[]), "event.phase"),
            (lambda d: d.update(audio_cues=[{"id": "c", "at_ms": 1, "purpose": "hit", "asset_id": {}}]), "audio_cue.asset_id"),
        ]
        for mutate, code in mutations:
            document = valid_document()
            mutate(document)
            with self.subTest(code=code):
                result = validate_plan(document, CATALOG)
                self.assertFalse(result["valid"])
                self.assertIn(code, error_codes(result))

    def test_numeric_contract_rejects_bool_schema_and_float_fps(self):
        document = valid_document()
        document["schema_version"] = True
        document["fps"] = 30.0
        codes = error_codes(validate_plan(document))
        self.assertIn("schema_version.unsupported", codes)
        self.assertIn("fps.unsupported", codes)

    def test_bad_or_duplicate_catalog_cards_are_structured_errors(self):
        malformed = {"schema_version": 1, "cards": [None, {"id": "x", "intents": "compare", "input_types": [], "engine": "remotion"}, {"id": "dup", "intents": ["compare"], "input_types": ["diagram"], "engine": "remotion"}, {"id": "dup", "intents": ["compare"], "input_types": ["diagram"], "engine": "remotion"}]}
        result = validate_plan(valid_document(), malformed)
        self.assertFalse(result["valid"])
        self.assertIn("catalog.card_type", error_codes(result))
        self.assertIn("catalog.card_shape", error_codes(result))
        self.assertIn("catalog.duplicate_id", error_codes(result))

    def test_phrase_cut_duplicate_scene_overlap_and_missing_reference_are_rejected(self):
        cases = []
        cut = valid_document()
        cut["scenes"][0]["end_ms"] = 1000
        cut["scenes"][1]["start_ms"] = 1000
        cases.append((cut, "phrase.not_contained"))
        duplicate = valid_document()
        duplicate["scenes"][1]["id"] = "s1"
        cases.append((duplicate, "scene.duplicate_id"))
        overlap = valid_document()
        overlap["phrases"][1]["start_ms"] = 1900
        cases.append((overlap, "phrase.overlap"))
        missing = valid_document()
        missing["scenes"][0]["phrase_ids"] = ["absent"]
        cases.append((missing, "scene.unknown_phrase"))
        for document, code in cases:
            with self.subTest(code=code):
                self.assertIn(code, error_codes(validate_plan(document)))

    def test_whole_phrase_containment_does_not_require_phrases_to_fill_scenes(self):
        document = valid_document()
        document["phrases"] = [{"id": "p1", "text": "brief", "start_ms": 1000, "end_ms": 1500}]
        document["scenes"][0]["phrase_ids"] = ["p1"]
        document["scenes"][1]["phrase_ids"] = []
        document["scenes"][1]["hold_reason"] = "pause for reading"
        self.assertTrue(validate_plan(document)["valid"])

    def test_long_sparse_scene_is_advisory_not_a_hard_error(self):
        document = valid_document()
        result = validate_plan(document)
        self.assertTrue(result["valid"], result)
        self.assertIn("scene.sparse_long", {item["code"] for item in result["warnings"]})

    def test_recipe_must_exist_and_match_scene_semantics(self):
        unknown = valid_document()
        unknown["scenes"][0]["recipe_id"] = "missing"
        self.assertIn("recipe.unknown", error_codes(validate_plan(unknown, CATALOG)))
        mismatch = valid_document()
        mismatch["scenes"][0]["recipe_id"] = "other"
        self.assertIn("recipe.incompatible", error_codes(validate_plan(mismatch, CATALOG)))

    def test_quantized_zero_scene_and_event_on_excluded_end_frame_are_rejected(self):
        tiny = valid_document()
        tiny["duration_ms"] = 100
        tiny["phrases"] = []
        tiny["scenes"] = [
            {"id": "a", "start_ms": 0, "end_ms": 1, "phrase_ids": [], "intent": "hold", "visual_type": "text", "purpose": "hold", "final_state": "shown", "hold_reason": "deliberate", "recipe_id": None, "events": [], "asset_ids": []},
            {"id": "b", "start_ms": 1, "end_ms": 100, "phrase_ids": [], "intent": "hold", "visual_type": "text", "purpose": "hold", "final_state": "shown", "hold_reason": "deliberate", "recipe_id": None, "events": [], "asset_ids": []},
        ]
        self.assertIn("scene.zero_frames", error_codes(validate_plan(tiny)))
        event = valid_document()
        event["scenes"][0]["events"][0]["at_ms"] = 2499
        self.assertIn("event.outside_scene_frames", error_codes(validate_plan(event)))

    def test_event_must_be_inside_raw_half_open_millisecond_interval(self):
        document = valid_document()
        document["scenes"][0]["start_ms"] = 1000
        document["scenes"][0]["events"][0]["at_ms"] = 999
        document["scenes"].insert(0, {"id": "lead", "start_ms": 0, "end_ms": 1000, "phrase_ids": [], "intent": "hold", "visual_type": "text", "purpose": "lead", "final_state": "ready", "hold_reason": "deliberate", "recipe_id": None, "events": [], "asset_ids": []})
        self.assertIn("event.outside_scene_ms", error_codes(validate_plan(document)))

    def test_audio_cue_is_checked_after_rounding(self):
        document = valid_document()
        document["audio_cues"] = [{"id": "c1", "at_ms": 5999, "purpose": "end hit", "asset_id": "a1"}]
        document["assets"] = [{"id": "a1", "status": "missing"}]
        self.assertIn("audio_cue.outside_duration_frames", error_codes(validate_plan(document)))

    def test_estimated_alignment_is_valid_draft_but_not_derivable(self):
        document = valid_document()
        document["narration"]["alignment_status"] = "estimated"
        result = validate_plan(document)
        self.assertTrue(result["valid"], result)
        self.assertFalse(result["planning_ready"])
        with self.assertRaisesRegex(ValueError, "alignment"):
            derive_plan(document)

    def test_missing_materials_remain_valid_but_unready(self):
        document = valid_document()
        document["assets"] = [{"id": "a1", "status": "missing"}]
        document["scenes"][0]["asset_ids"] = ["a1"]
        result = validate_plan(document)
        self.assertTrue(result["valid"], result)
        self.assertFalse(result["planning_ready"])
        derived = derive_plan(document)
        self.assertFalse(derived["planning_ready"])
        self.assertEqual(derived["missing_assets"], ["a1"])


class MediaAndDerivationTests(unittest.TestCase):
    def test_no_asset_root_never_reads_media_and_ready_is_unverified(self):
        document = valid_document()
        document["assets"] = [{"id": "a1", "status": "ready", "source": "does-not-exist.bin", "sha256": "0" * 64}]
        result = validate_plan(document)
        self.assertTrue(result["valid"], result)
        self.assertFalse(result["media_verified"])
        self.assertFalse(result["planning_ready"])

    def test_plan_without_assets_is_not_ready_until_media_check_is_explicit(self):
        result = validate_plan(valid_document())
        self.assertTrue(result["valid"], result)
        self.assertFalse(result["media_verified"])
        self.assertFalse(result["planning_ready"])
        with tempfile.TemporaryDirectory() as root:
            verified = validate_plan(valid_document(), asset_root=root)
            self.assertTrue(verified["media_verified"])
            self.assertTrue(verified["planning_ready"])

    def test_asset_root_checks_exact_hash(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root, "asset.bin")
            path.write_bytes(b"real media")
            document = valid_document()
            document["assets"] = [{"id": "a1", "status": "ready", "source": "asset.bin", "sha256": hashlib.sha256(b"wrong").hexdigest()}]
            result = validate_plan(document, asset_root=root)
            self.assertIn("asset.hash_mismatch", error_codes(result))
            document["assets"][0]["sha256"] = hashlib.sha256(b"real media").hexdigest()
            verified = validate_plan(document, asset_root=root)
            self.assertTrue(verified["valid"], verified)
            self.assertTrue(verified["media_verified"])
            self.assertTrue(verified["planning_ready"])

    def test_asset_root_rejects_escape(self):
        with tempfile.TemporaryDirectory() as root, tempfile.TemporaryDirectory() as outside:
            outside_file = Path(outside, "outside.bin")
            outside_file.write_bytes(b"x")
            document = valid_document()
            document["assets"] = [{"id": "a1", "status": "ready", "source": str(outside_file), "sha256": hashlib.sha256(b"x").hexdigest()}]
            self.assertIn("asset.path_escape", error_codes(validate_plan(document, asset_root=root)))

    def test_asset_root_rejects_links_when_platform_allows_them(self):
        with tempfile.TemporaryDirectory() as root, tempfile.TemporaryDirectory() as outside:
            outside_file = Path(outside, "outside.bin")
            outside_file.write_bytes(b"x")
            link = Path(root, "linked.bin")
            try:
                os.symlink(outside_file, link)
            except (OSError, NotImplementedError):
                self.skipTest("symlinks unavailable")
            document = valid_document()
            document["assets"] = [{"id": "a1", "status": "ready", "source": "linked.bin", "sha256": hashlib.sha256(b"x").hexdigest()}]
            document["assets"][0]["source"] = "linked.bin"
            self.assertIn("asset.link_forbidden", error_codes(validate_plan(document, asset_root=root)))

    @unittest.skipUnless(os.name == "nt", "junction behavior is Windows-specific")
    def test_asset_root_and_source_directory_reject_windows_junctions(self):
        with tempfile.TemporaryDirectory() as base, tempfile.TemporaryDirectory() as real:
            Path(real, "asset.bin").write_bytes(b"x")
            junction = Path(base, "junction")
            command = f"New-Item -ItemType Junction -Path '{junction}' -Target '{real}' | Out-Null"
            made = subprocess.run(["powershell", "-NoProfile", "-Command", command], capture_output=True, text=True)
            if made.returncode != 0:
                self.skipTest(f"junction unavailable: {made.stderr.strip()}")
            try:
                document = valid_document()
                document["assets"] = [{"id": "a1", "status": "ready", "source": "asset.bin", "sha256": hashlib.sha256(b"x").hexdigest()}]
                self.assertIn("asset_root.invalid", error_codes(validate_plan(document, asset_root=str(junction))))
                document["assets"][0]["source"] = "junction/asset.bin"
                self.assertIn("asset.link_forbidden", error_codes(validate_plan(document, asset_root=base)))
            finally:
                os.rmdir(junction)

    def test_media_read_permission_error_is_structured(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root, "asset.bin")
            path.write_bytes(b"x")
            document = valid_document()
            document["assets"] = [{"id": "a1", "status": "ready", "source": "asset.bin", "sha256": hashlib.sha256(b"x").hexdigest()}]
            with mock.patch.object(Path, "open", side_effect=PermissionError("denied")):
                result = validate_plan(document, asset_root=root)
            self.assertFalse(result["valid"])
            self.assertIn("asset.read_error", error_codes(result))

    def test_malformed_asset_source_returns_error_instead_of_crashing(self):
        with tempfile.TemporaryDirectory() as root:
            document = valid_document()
            document["assets"] = [{"id": "a1", "status": "ready", "source": "bad\u0000path", "sha256": "0" * 64}]
            result = validate_plan(document, asset_root=root)
            self.assertFalse(result["valid"])
            self.assertIn("asset.path_invalid", error_codes(result))

    def test_derive_has_hand_checked_frame_totals_and_separate_outputs(self):
        result = derive_plan(valid_document())
        self.assertEqual([scene["duration_frames"] for scene in result["scenes"]], [75, 105])
        self.assertEqual(sum(scene["duration_frames"] for scene in result["scenes"]), 180)
        self.assertEqual(result["cut_points"], [0, 75, 180])
        self.assertEqual(result["motion_events"][0]["frame"], 30)
        self.assertEqual(result["audio_cues"], [])
        self.assertIn("s1", result["readable_plan"])
        self.assertFalse(result["production_ready"])
        self.assertFalse(result["production_validated"])

    def test_derived_plan_has_stable_source_identity_and_traceability(self):
        document = valid_document()
        baseline = derive_plan(document)
        reordered = dict(reversed(list(document.items())))
        self.assertEqual(derive_plan(reordered)["source_plan_sha256"], baseline["source_plan_sha256"])
        different_audio = valid_document()
        different_audio["narration"]["source_sha256"] = "1" * 64
        self.assertNotEqual(derive_plan(different_audio)["source_plan_sha256"], baseline["source_plan_sha256"])
        different_scene = valid_document()
        different_scene["scenes"][0]["purpose"] = "a materially different comparison"
        self.assertNotEqual(derive_plan(different_scene)["source_plan_sha256"], baseline["source_plan_sha256"])
        self.assertEqual(baseline["narration"], document["narration"])
        self.assertIsNot(baseline["narration"], document["narration"])
        self.assertEqual(baseline["scenes"][0]["phrase_ids"], ["p1"])


class SelectionAndCliTests(unittest.TestCase):
    def test_selector_requires_all_three_attributes_and_handles_bad_catalog(self):
        self.assertEqual([card["id"] for card in select_recipes(CATALOG, "compare", "diagram", "remotion")], ["compare-card"])
        self.assertEqual(select_recipes(CATALOG, "compare", "unsupported", "remotion"), [])
        self.assertEqual(select_recipes({"cards": [None, {"id": "bad", "intents": "compare"}]}, "compare", "diagram", "remotion"), [])

    def test_cli_validate_reports_structured_json_and_nonzero_on_hard_error(self):
        with tempfile.TemporaryDirectory() as root:
            input_path = Path(root, "bad.json")
            input_path.write_text(json.dumps({}), encoding="utf-8")
            run = subprocess.run([sys.executable, str(TOOL_DIR / "plan.py"), "validate", str(input_path)], capture_output=True, text=True, encoding="utf-8")
            self.assertNotEqual(run.returncode, 0)
            self.assertFalse(json.loads(run.stdout)["valid"])

    def test_cli_derive_writes_atomically_only_to_new_external_directory(self):
        candidate = TOOL_DIR.resolve()
        with tempfile.TemporaryDirectory() as root:
            input_path = Path(root, "plan.json")
            input_path.write_text(json.dumps(valid_document()), encoding="utf-8")
            output = Path(root, "new-output")
            run = subprocess.run([sys.executable, str(TOOL_DIR / "plan.py"), "derive", str(input_path), "--output-dir", str(output)], capture_output=True, text=True, encoding="utf-8")
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertTrue((output / "derived-plan.json").is_file())
            before = (output / "derived-plan.json").read_bytes()
            again = subprocess.run([sys.executable, str(TOOL_DIR / "plan.py"), "derive", str(input_path), "--output-dir", str(output)], capture_output=True, text=True, encoding="utf-8")
            self.assertNotEqual(again.returncode, 0)
            self.assertEqual((output / "derived-plan.json").read_bytes(), before)
            inside = candidate / "forbidden-output"
            refused = subprocess.run([sys.executable, str(TOOL_DIR / "plan.py"), "derive", str(input_path), "--output-dir", str(inside)], capture_output=True, text=True, encoding="utf-8")
            self.assertNotEqual(refused.returncode, 0)
            self.assertFalse(inside.exists())

    def test_cli_derive_rejects_explicit_protected_root(self):
        with tempfile.TemporaryDirectory() as root:
            input_path = Path(root, "plan.json")
            input_path.write_text(json.dumps(valid_document()), encoding="utf-8")
            protected = Path(root, "protected")
            protected.mkdir()
            destination = protected / "derived"
            run = subprocess.run([sys.executable, str(TOOL_DIR / "plan.py"), "derive", str(input_path), "--asset-root", root, "--output-dir", str(destination), "--protected-root", str(protected)], capture_output=True, text=True, encoding="utf-8")
            self.assertNotEqual(run.returncode, 0)
            self.assertFalse(destination.exists())
            error = json.loads(run.stderr)["error"]
            self.assertEqual(error["code"], "cli.failed")
            self.assertIn("protected", error["message"])

    @unittest.skipUnless(os.name == "nt", "junction behavior is Windows-specific")
    def test_cli_derive_rejects_parent_junction_that_resolves_into_tool_repository(self):
        with tempfile.TemporaryDirectory() as root:
            link = Path(root, "candidate-link")
            command = f"New-Item -ItemType Junction -Path '{link}' -Target '{TOOL_DIR}' | Out-Null"
            made = subprocess.run(["powershell", "-NoProfile", "-Command", command], capture_output=True, text=True)
            if made.returncode != 0:
                self.skipTest(f"junction unavailable: {made.stderr.strip()}")
            input_path = Path(root, "plan.json")
            input_path.write_text(json.dumps(valid_document()), encoding="utf-8")
            destination = link / "derived-through-link"
            try:
                run = subprocess.run([sys.executable, str(TOOL_DIR / "plan.py"), "derive", str(input_path), "--output-dir", str(destination)], capture_output=True, text=True, encoding="utf-8")
                self.assertNotEqual(run.returncode, 0)
                self.assertFalse((TOOL_DIR / "derived-through-link").exists())
            finally:
                os.rmdir(link)


if __name__ == "__main__":
    unittest.main()
