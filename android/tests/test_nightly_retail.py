"""Synthetic private-fixture boundary checks; no token, network or game data."""

import copy
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import nightly_retail as retail
import nightly_tooling_sweep as sweep

ROOT = Path(__file__).resolve().parents[2]
SHA = "a" * 40
ENV = {
    "GITHUB_REPOSITORY": retail.REPOSITORY,
    "GITHUB_REF": "refs/heads/cmake",
    "GITHUB_WORKFLOW_REF": retail.WORKFLOW,
    "GITHUB_EVENT_NAME": "schedule",
    "RETAIL_ASSETS_COMMIT": "b" * 40,
}


class RetailBoundaryTests(unittest.TestCase):
    def assert_linked_log_ignored(self, row, root, log, target):
        with self.subTest(log="symbolic link"):
            try:
                log.symlink_to(target)
            except OSError as error:
                if getattr(error, "winerror", None) == 1314:
                    self.skipTest("Windows account cannot create symbolic links")
                raise
            self.assertFalse(retail.master_failure_diagnostics(row, root)["log_available"])

    def test_json_owner_failure_diagnostics_are_bounded_and_source_verified(self):
        owners = (
            "test_vertigo_level_metadata",
            "test_obsidian_level1_objective_markers",
            "test_obsidian_level4_post_reactor_keys",
            "test_idle_screen_saver",
            "test_mp_coop_d2_initial_fallback",
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log = root / "owner.log"
            log.write_text("FAIL at step 7/19: SECRET_ASSET_PATH\nFAIL: Test timed out after 120s\n")
            for name in owners:
                source = retail.MASTER_DIAGNOSTIC_SOURCES[name]
                row = dict(
                    name=name,
                    status="FAIL",
                    log=str(log),
                    source=source,
                    source_sha256=hashlib.sha256((ROOT / source).read_bytes()).hexdigest(),
                )
                details = retail.master_failure_diagnostics(row, root)
                clean = retail.public_diagnostics({"master_diagnostics": details})["master_diagnostics"]
                self.assertEqual(clean["failure_categories"], ["automation-step-failed", "automation-timeout"])
                self.assertEqual(clean["failed_step"], {"completed": 7, "total": 19})
                self.assertNotIn("SECRET", str(clean))
                self.assertNotIn(str(root), str(clean))
                rejected = retail.master_failure_diagnostics({**row, "source_sha256": "0" * 64}, root)
                self.assertFalse(rejected["source_verified"])
                self.assertNotIn("failure_categories", rejected)
            log.write_text("X" * 40000 + "\nFAIL at step 7/19: SECRET\n" + "X" * 40000)
            self.assertEqual(retail.master_failure_diagnostics(row, root)["failure_categories"], [])
            log.write_text("FAIL at step 20/19: SECRET")
            self.assertNotIn("failed_step", retail.master_failure_diagnostics(row, root))
            log.unlink()
            self.assertFalse(retail.master_failure_diagnostics(row, root)["log_available"])
            with tempfile.TemporaryDirectory() as other:
                outside = Path(other) / "outside.log"
                outside.write_text("FAIL at step 7/19: SECRET")
                self.assertFalse(retail.master_failure_diagnostics(dict(row, log=str(outside)), root)["log_available"])
                self.assert_linked_log_ignored(row, root, log, outside)
        clean = retail.public_diagnostics(
            {
                "master_diagnostics": {
                    "source_verified": True,
                    "failure_categories": ["SECRET", "automation-timeout"],
                    "failed_step": {"completed": True, "total": 19, "secret": "SECRET"},
                }
            }
        )
        self.assertNotIn("SECRET", str(clean))
        self.assertNotIn("failed_step", clean["master_diagnostics"])

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell unavailable")
    def test_sound_trace_completion_requires_assertions_and_cleanup(self):
        # Run the unchanged owner with synthetic Android transport and trace fixtures
        trace = "\n".join(
            (
                "[SFX] bank=1 file='descent2.s22' loaded_from=SECRET",
                "[SFX] trace_v=1 context=1 mission='d2' level=1",
                "[SFX] context=1 robot=37 see=1:1",
                "[SFX] context=1 sample=SECRET bank_match=1 cache_input_match=1 cache_output_match=1",
                "channel_volume=20 sound_volume=65536 distance=0",
                "channel_volume=20 sound_volume=32768 distance=127",
            )
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            tests, helpers = root / "android/tests", root / "android/helpers"
            tests.mkdir(parents=True)
            helpers.mkdir()
            shutil.copyfile(ROOT / "android/tests/test_sound_trace.ps1", tests / "test_sound_trace.ps1")
            for name in ("test_execution_evidence.ps1", "atomic_text_file.ps1", "powershell_compat.ps1"):
                shutil.copyfile(ROOT / "android/helpers" / name, helpers / name)
            (helpers / "run_test.ps1").write_text("$global:LASTEXITCODE = [int]$env:OWNER_EXIT\n")
            (helpers / "test_helpers.ps1").write_text("""
function Initialize-AndroidTestTarget {}
function Assert-IsolatedPhysicalTestApp {}
function Start-AndroidTestDebugLogSession { return 'fixture' }
function Stop-AndroidTestDebugLogSession { param($Session); if ($env:CLEANUP_FAIL -eq '1') { throw 'cleanup failed' } }
function Fixture-Adb {
    $global:LASTEXITCODE = 0
    if ($args -contains '-d') { Get-Content -LiteralPath $env:TRACE_FIXTURE }
}
$ADB = 'Fixture-Adb'
""")
            fixture = root / "trace.txt"
            scenarios = [(trace, "0", "0", True), (trace, "1", "0", False), (trace, "0", "1", False)]
            scenarios += [
                ("\n".join(line for i, line in enumerate(trace.splitlines()) if i != missing), "0", "0", False)
                for missing in range(6)
            ]
            scenarios.append((trace.replace("distance=127", "distance=126"), "0", "0", False))
            for payload, owner_exit, cleanup, success in scenarios:
                fixture.write_text(payload)
                result = subprocess.run(
                    [shutil.which("pwsh"), "-NoProfile", "-File", str(tests / "test_sound_trace.ps1")],
                    capture_output=True,
                    text=True,
                    timeout=30,
                    env={
                        **os.environ,
                        "TRACE_FIXTURE": str(fixture),
                        "OWNER_EXIT": owner_exit,
                        "CLEANUP_FAIL": cleanup,
                    },
                )
                markers = [line for line in result.stdout.splitlines() if line.startswith("DXX_TEST_COMPLETION: ")]
                self.assertEqual(result.returncode == 0, success, result.stderr)
                self.assertEqual(len(markers), int(success))
                if success:
                    proof = json.loads(markers[0].split(": ", 1)[1])
                    self.assertEqual(proof["name"], "test_sound_trace")
                    self.assertEqual(len(proof["cases"]), 3)
                    self.assertTrue(all(case["status"] == "PASS" for case in proof["cases"]))
                    self.assertNotIn("SECRET", markers[0])

    def test_online_public_assertion_location_retains_no_log_contents(self):
        source = "android/tests/test_mp.ps1"
        data = (ROOT / source).read_bytes()
        literal = "Public online roster, mission or level differs from pinned native fixture"
        number = next(i for i, line in enumerate(data.decode().splitlines(), 1) if "throw '" + literal + "'" in line)
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            log = root / "owner.log"
            log.write_text("EXCEPTION: " + literal + " PRIVATE-CANARY\n")
            for name in ("test_mp_public_shareware", "test_mp_public_shareware_d2"):
                row = {
                    "name": name,
                    "status": "FAIL",
                    "source": source,
                    "source_sha256": hashlib.sha256(data).hexdigest(),
                    "log": str(log),
                }
                details = retail.master_failure_diagnostics(row, root)
                self.assertEqual(details["source_matches"], [{"path": source, "line": number}])
                safe = retail.public_diagnostics({"id": "master:" + name, "master_diagnostics": details})
                self.assertNotIn("PRIVATE-CANARY", json.dumps(safe))
                self.assertNotIn(literal, json.dumps(safe))
                rejected = retail.master_failure_diagnostics({**row, "source_sha256": "0" * 64}, root)
                self.assertFalse(rejected["source_verified"])
                self.assertEqual(rejected["source_matches"], [])

    def test_route_process_diagnostics_resanitize_and_drop_private_values(self):
        details = {
            "route_infrastructure": ["engine-start", "PRIVATE"],
            "expected_runtime_outcome": "timeout",
            "route_workers": [
                {
                    "worker": "route",
                    "exit_code": -11,
                    "timed_out": False,
                    "start_error": True,
                    "output_present": False,
                    "categories": ["segmentation-fault", "SECRET"],
                    "raw": "PRIVATE",
                }
            ],
        }
        clean = retail.public_diagnostics(details)
        self.assertEqual(clean["route_infrastructure"], ["engine-start"])
        self.assertEqual(clean["expected_runtime_outcome"], "timeout")
        self.assertEqual(clean["route_workers"][0]["exit_code"], -11)
        self.assertNotIn("PRIVATE", str(clean))
        self.assertNotIn("SECRET", str(clean))
        self.assertEqual(clean, retail.public_diagnostics(clean))
        details["route_workers"][0].update(exit_code=True, start_error="PRIVATE", output_present=3)
        details["expected_runtime_outcome"] = "PRIVATE"
        clean = retail.public_diagnostics(details)
        self.assertNotIn("exit_code", clean["route_workers"][0])
        self.assertNotIn("start_error", clean["route_workers"][0])
        self.assertNotIn("output_present", clean["route_workers"][0])
        self.assertNotIn("expected_runtime_outcome", clean)

    def test_corpus_diagnostics_are_bounded_resanitized_and_private(self):
        details = {
            "geometry_failures": [
                {"mission_index": 0, "level_index": 2, "category": "missing-level", "raw": "PRIVATE"}
            ],
            "mismatches": [
                {
                    "kind": "value",
                    "path": [0, "levels", 0, "data_warnings", 0],
                    "expected_warning": {"normalized_joint_offsets": 30, "ignored_trailer_bytes": 4, "raw": "PRIVATE"},
                    "actual_warning": {"normalized_joint_offsets": 5, "ignored_trailer_bytes": 4},
                }
            ],
        }
        clean = retail.public_diagnostics(details)
        self.assertNotIn("PRIVATE", str(clean))
        self.assertEqual(clean["geometry_failures"][0]["level_index"], 2)
        self.assertEqual(clean["mismatches"][0]["expected_warning"]["normalized_joint_offsets"], 30)
        self.assertEqual(clean, retail.public_diagnostics(clean))
        for invalid in (True, -1, "PRIVATE", float("nan")):
            details["geometry_failures"][0]["level_index"] = invalid
            details["mismatches"][0]["expected_warning"]["normalized_joint_offsets"] = invalid
            clean = retail.public_diagnostics(details)
            self.assertEqual(clean["geometry_failures"], [])
            self.assertNotIn("expected_warning", clean["mismatches"][0])

    def test_route_failure_reasons_survive_public_receipt(self):
        for reason in (
            "Route owner reported infrastructure failures",
            "Owner executed a different route work item",
            "Canonical route header differs: seed",
            "Selected route state differs from committed baseline",
            "Committed unavailable geometry reproduced unchanged",
        ):
            row = {"id": "corpus:route:example", "status": "FAIL", "phase": "tests", "reason": reason}
            receipt = {
                "schema": 1,
                "target_sha": SHA,
                "catalog_hash": SHA,
                "batch_id": SHA,
                "lane": "host",
                "results": [row],
            }
            self.assertEqual(retail.public_receipt(receipt)["results"][0]["reason"], reason)
            row["reason"] += " PRIVATE"
            self.assertEqual(retail.public_receipt(receipt)["results"][0]["reason"], "tests: FAIL")

    def test_xl_native_progress_is_resanitized_and_never_qualifies_coverage(self):
        progress = {
            "last_started_test": "xl_preview_lifecycle",
            "last_finished_test": "xl_pilot_archive",
            "last_finished_status": "passed",
            "log_truncated": True,
        }
        row = {
            "id": "host-profile:retail-xl-originals",
            "status": "FAIL",
            "phase": "tests",
            "xl_stage": "native-tests",
            "xl_stage_entered_after_milliseconds": 650123,
            "xl_native_progress": {**progress, "PRIVATE_KEY": "PRIVATE_CONTENT"},
        }
        receipt = {
            "schema": 1,
            "target_sha": SHA,
            "catalog_hash": SHA,
            "batch_id": SHA,
            "lane": "host",
            "results": [row],
        }
        published = retail.public_receipt(receipt)
        clean = published["results"][0]
        self.assertEqual(clean["xl_native_progress"], progress)
        self.assertEqual(clean["xl_stage_entered_after_milliseconds"], 650123)
        self.assertEqual(clean["status"], "FAIL")
        self.assertFalse(clean["coverage_complete"])
        self.assertNotIn("xl_checks", clean)
        self.assertNotIn("PRIVATE", json.dumps(clean))
        self.assertEqual(published, retail.public_receipt(published))
        for invalid in (-1, 86400001, True, 1.5, float("nan"), float("inf"), "PRIVATE", None):
            self.assertNotIn(
                "xl_stage_entered_after_milliseconds",
                retail.public_diagnostics({**row, "xl_stage_entered_after_milliseconds": invalid}),
            )
        for changed in ({"id": "other"}, {"xl_stage": "PRIVATE"}):
            clean = retail.public_diagnostics({**row, **changed})
            self.assertNotIn("xl_native_progress", clean)
            self.assertNotIn("xl_stage_entered_after_milliseconds", clean)
        for invalid in (None, [], "PRIVATE", {"last_started_test": []}, {"last_finished_status": "passed"}):
            self.assertEqual(retail.safe_xl_native_progress(invalid), {})
        for key in ("last_started_test", "last_finished_test", "last_finished_status", "log_truncated"):
            clean = retail.safe_xl_native_progress({**progress, key: "PRIVATE"})
            self.assertNotIn(key, clean)
            self.assertNotIn("PRIVATE", json.dumps(clean))
        # A last-observed passing leaf cannot substitute for the exact positive receipt
        from nightly_pr_candidate import positive_receipt

        published["results"][0].update(id="host-profile:retail-xl-fast", status="PASS")
        with self.assertRaises(ValueError):
            positive_receipt(published, SHA)

    def test_xl_android_diagnostics_are_source_verified_and_fixed(self):
        source = retail.MASTER_DIAGNOSTIC_SOURCES["test_xl_original_assets"]
        data = (ROOT / source).read_bytes()
        markers = re.findall(r"'XL_ANDROID_STAGE: ([a-z-]+)'", data.decode())
        self.assertEqual(set(markers), retail.XL_ANDROID_STAGES)
        self.assertEqual(len(markers), len(retail.XL_ANDROID_STAGES))
        message = "Required original XL Android runtime test failed"
        expected_line = next(i for i, line in enumerate(data.decode().splitlines(), 1) if message in line)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log = root / "test.log"
            row = {
                "name": "test_xl_original_assets",
                "status": "FAIL",
                "log": str(log),
                "source": source,
                "source_sha256": hashlib.sha256(data).hexdigest(),
            }
            for stage in markers:
                with self.subTest(stage=stage):
                    log.write_text(
                        "XL_ANDROID_STAGE: initialize-target\nSECRET_ASSET_TEXT\n"
                        f"\x1b[32mXL_ANDROID_STAGE: {stage}\x1b[0m\nException: {message}\n"
                    )
                    details = retail.master_failure_diagnostics(row, root)
                    self.assertEqual(details["last_observed_stage"], stage)
                    self.assertEqual(details["source_matches"], [{"path": source, "line": expected_line}])
                    clean = retail.public_receipt(
                        {
                            "schema": 1,
                            "target_sha": SHA,
                            "catalog_hash": SHA,
                            "batch_id": SHA,
                            "lane": "android-single",
                            "results": [
                                {
                                    "id": "master:test_xl_original_assets",
                                    "status": "FAIL",
                                    "phase": "tests",
                                    "master_diagnostics": details,
                                }
                            ],
                        }
                    )["results"][0]
                    self.assertEqual(clean["master_diagnostics"]["last_observed_stage"], stage)
                    self.assertIn("last observed XL Android stage: " + stage, clean["reason"])
                    self.assertEqual(clean["status"], "FAIL")
                    self.assertFalse(clean["coverage_complete"])
                    for private in ("SECRET", str(root), message):
                        self.assertNotIn(private, str(clean))
            for change in ({"source_sha256": "0" * 64}, {"source": "private.ps1"}, {"status": "PASS"}):
                self.assertNotIn("last_observed_stage", retail.master_failure_diagnostics({**row, **change}, root))
            marker = "XL_ANDROID_STAGE: jvm-tests\n"
            for text in (
                "XL_ANDROID_STAGE: private\n",
                "prefix XL_ANDROID_STAGE: jvm-tests\n",
                "XL_ANDROID_STAGE: jvm-tests private\n",
                "Write-Host 'XL_ANDROID_STAGE: jvm-tests'\n",
                "X" * 40000 + "\nXL_ANDROID_STAGE: jvm-tests\n" + "X" * 40000,
                "X" * 40000 + marker + "X" * (32768 - len(marker)),
            ):
                log.write_text(text)
                self.assertNotIn("last_observed_stage", retail.master_failure_diagnostics(row, root))
            log.write_text("X" * 70000 + "\nXL_ANDROID_STAGE: texture-witness\n")
            self.assertEqual(retail.master_failure_diagnostics(row, root)["last_observed_stage"], "texture-witness")
            log.unlink()
            self.assertNotIn("last_observed_stage", retail.master_failure_diagnostics(row, root))
            outside = root / "other.log"
            outside.write_text("XL_ANDROID_STAGE: jvm-tests\n")
            self.assert_linked_log_ignored(row, root, log, outside)

    def test_xl_android_public_stage_rejects_untrusted_values(self):
        row = {"id": "master:test_xl_original_assets"}
        for stage in ("private", ["jvm-tests"], None, True):
            clean = retail.public_diagnostics(
                {**row, "master_diagnostics": {"source_verified": True, "last_observed_stage": stage}}
            )
            self.assertNotIn("last_observed_stage", clean["master_diagnostics"])
        for owner, verified in ((row["id"], False), (row["id"], "true"), ("master:test_lan", True)):
            clean = retail.public_diagnostics(
                {"id": owner, "master_diagnostics": {"source_verified": verified, "last_observed_stage": "jvm-tests"}}
            )
            self.assertNotIn("last_observed_stage", clean["master_diagnostics"])

    def test_lan_failure_source_sites_retain_no_private_log_text(self):
        source = "android/tests/test_lan_lobby_discovery.ps1"
        data = (ROOT / source).read_bytes()
        expected_line = next(
            i
            for i, line in enumerate(data.decode().splitlines(), 1)
            if "FAIL: Host chat did not reach the joiner" in line
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log = root / "test.log"
            log.write_text("\x1b[31mFAIL: Host chat did not reach the joiner\x1b[0m\nSECRET_ASSET_TEXT")
            row = {
                "name": "test_lan_lobby_discovery",
                "status": "FAIL",
                "log": str(log),
                "source": source,
                "source_sha256": hashlib.sha256(data).hexdigest(),
                "elapsed": "02:03",
            }
            details = retail.master_failure_diagnostics(row, root)
            self.assertEqual(details["source_matches"], [{"path": source, "line": expected_line}])
            self.assertTrue(details["source_verified"])
            self.assertEqual(details["duration_seconds"], 123)
            clean = retail.public_receipt(
                {
                    "schema": 1,
                    "target_sha": SHA,
                    "catalog_hash": SHA,
                    "batch_id": SHA,
                    "lane": "android-dual",
                    "results": [
                        {
                            "id": "master:test_lan_lobby_discovery",
                            "status": "FAIL",
                            "phase": "tests",
                            "reason": "SECRET",
                            "master_diagnostics": details,
                        }
                    ],
                }
            )
            self.assertIn(source + ":" + str(expected_line), clean["results"][0]["reason"])
            self.assertNotIn("SECRET", str(clean))
            self.assertNotIn("Host chat", str(clean))
            self.assertNotIn(str(root), str(clean))
            self.assertFalse(
                retail.master_failure_diagnostics({**row, "source_sha256": "0" * 64}, root)["source_verified"]
            )
            self.assertFalse(
                retail.master_failure_diagnostics({**row, "log": str(root / "../outside")}, root)["log_available"]
            )
            log.write_text("X" * 40000 + "FAIL: Host chat did not reach the joiner" + "X" * 40000)
            self.assertEqual(retail.master_failure_diagnostics(row, root)["source_matches"], [])
            log.unlink()
            self.assertFalse(retail.master_failure_diagnostics(row, root)["log_available"])

    def setUp(self):
        self.policy = {
            "schema": 1,
            "suites": [
                {
                    "id": "master:retail",
                    "owner": "master",
                    "lane": "android-single",
                    "args": {"suite": "retail"},
                    "fixture": "retail-base",
                    "estimated_seconds": 100,
                }
            ],
            "exclusions": [],
        }
        self.catalog = {"schema": 1, "tests": [{"name": "retail"}]}
        self.identity = retail.configured_identity(ENV)

    def plan(self, identity=None, state=None):
        return sweep.plan_batch(SHA, self.catalog, self.policy, state, retail_assets=identity)

    def test_only_exact_trusted_cmake_entry_can_enable_assets(self):
        self.assertTrue(retail.trusted_context(ENV))
        self.assertTrue(retail.trusted_context({**ENV, "GITHUB_EVENT_NAME": "workflow_dispatch"}))
        for key, value in [
            ("GITHUB_REPOSITORY", "other/repo"),
            ("GITHUB_REF", "refs/pull/1/merge"),
            ("GITHUB_REF", "refs/heads/feature"),
            ("GITHUB_REF", "refs/tags/cmake"),
            ("GITHUB_EVENT_NAME", "pull_request"),
            ("GITHUB_EVENT_NAME", "pull_request_target"),
            ("GITHUB_EVENT_NAME", "workflow_call"),
            ("GITHUB_WORKFLOW_REF", retail.WORKFLOW.replace("nightly-tooling-sweep", "other")),
        ]:
            with self.subTest(key=key, value=value):
                self.assertIsNone(retail.configured_identity({**ENV, key: value}))

    def test_missing_config_pending_not_excluded_or_completed(self):
        self.assertIsNone(retail.configured_identity({**ENV, "RETAIL_ASSETS_COMMIT": ""}))
        plan, state = self.plan()
        self.assertEqual(plan["tests"], [])
        self.assertEqual(plan["unavailable"][0]["id"], "master:retail")
        self.assertNotIn("master:retail", {row["id"] for row in plan["exclusions"]})
        self.assertEqual(state["records"], {})
        available, _ = self.plan(self.identity, state)
        self.assertEqual(len(available["tests"]), 1)

    def test_mission_owners_require_the_same_private_boundary(self):
        self.policy["suites"][0]["fixture"] = "retail-missions"
        missing, _ = self.plan()
        self.assertEqual(missing["tests"], [])
        self.assertEqual(len(missing["unavailable"]), 1)
        plan, _ = self.plan(self.identity)
        self.assertTrue(retail.lane_requires_retail(plan, "android-single"))
        self.assertFalse(retail.lane_requires_retail(plan, "host"))
        sweep.validate_plan(plan, self.policy)
        workflow = (ROOT / ".github/workflows/nightly-tooling-sweep.yml").read_text()
        self.assertIn("from nightly_retail import lane_requires_retail", workflow)
        self.assertIn("sorted(lane for lane in p['lanes'] if lane_requires_retail(p, lane))", workflow)
        del plan["retail_assets"]
        with self.assertRaises(ValueError):
            sweep.validate_plan(plan, self.policy)

    def test_configuration_requires_immutable_commit(self):
        for commit in ("main", "b" * 39, "B" * 40, "../secret"):
            with self.subTest(commit=commit), self.assertRaises(ValueError):
                retail.configured_identity({**ENV, "RETAIL_ASSETS_COMMIT": commit})

    def test_identity_binds_manifest_repository_commit_and_batch(self):
        plan, _ = self.plan(self.identity)
        for key, value in [("repository", "other/repo"), ("manifest_sha256", "0" * 64), ("commit", "c" * 40)]:
            altered = copy.deepcopy(plan)
            altered["retail_assets"][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                sweep.validate_plan(altered, self.policy)
        del plan["retail_assets"]
        with self.assertRaises(ValueError):
            sweep.validate_plan(plan, self.policy)

    def test_changed_data_commit_cannot_reuse_pass(self):
        plan, state = self.plan(self.identity)
        state["records"]["master:retail"] = {"status": "PASS", "run_url": "https://github.com/o/r/actions/runs/1"}
        changed = {**self.identity, "commit": "c" * 40}
        other, reset = self.plan(changed, state)
        self.assertNotEqual(plan["catalog_hash"], other["catalog_hash"])
        self.assertEqual(reset["records"], {})

    def test_typed_failure_evidence_survives_projection_without_raw_output(self):
        row = {
            "id": "corpus:metadata:abc",
            "status": "FAIL",
            "phase": "tests",
            "reason": "Full projected metadata differs from committed baseline",
            "exit_code": 7,
            "elapsed_seconds": 1.25,
            "commands": [
                {
                    "command": "pwsh",
                    "outcome": "timeout",
                    "phase": "tests",
                    "duration_seconds": 1.25,
                    "stdout_bytes": 20,
                    "stderr_bytes": 9,
                    "argv": ["PRIVATE_MARKER"],
                    "stderr": "PRIVATE_MARKER",
                }
            ],
            "assets": {"archive": True, "retail_stage_verified": True, "private_path": "PRIVATE_MARKER"},
        }
        receipt = dict(schema=1, target_sha=SHA, catalog_hash="c", batch_id="b", lane="host", results=[row])
        clean = retail.public_receipt(receipt)
        self.assertEqual(clean["results"][0]["reason"], row["reason"])
        self.assertEqual(clean["results"][0]["exit_code"], 7)
        self.assertEqual(clean["results"][0]["commands"][0]["outcome"], "timeout")
        self.assertEqual(clean, retail.public_receipt(clean))
        self.assertNotIn("PRIVATE_MARKER", json.dumps(clean))
        row["reason"] += " PRIVATE_MARKER"
        self.assertEqual(retail.public_receipt(receipt)["results"][0]["reason"], "tests: FAIL")

    def test_projection_removes_all_arbitrary_test_strings(self):
        marker = "ASSET_BYTES_MUST_NOT_ESCAPE"
        plan, state = self.plan(self.identity)
        row = {
            "id": "master:retail",
            "status": "FAIL",
            "phase": "tests",
            "attempted_tests": True,
            "reason": marker,
            "run_url": marker,
            "exclusions": [marker],
            "traceback": marker,
            "private_error": marker,
            "workers": [{"categories": [marker], "executable": marker}],
            "owner_failure": {"categories": [marker], "reason": marker},
            "cases": [{"id": marker, "status": "FAIL", "reason": marker}],
            "blocker_kind": marker,
            "exit_code": 1,
            "coverage_complete": False,
        }
        receipt = {key: plan[key] for key in ("schema", "target_sha", "catalog_hash", "batch_id", "retail_assets")}
        receipt.update(lane="android-single", results=[row])
        with patch.dict(os.environ, {"GITHUB_RUN_ID": "123"}):
            clean = retail.public_receipt(receipt)
            ledger = sweep.reconcile(plan, self.policy, state, [receipt])
        self.assertNotIn(marker, json.dumps(clean))
        self.assertNotIn(marker, json.dumps(ledger))
        self.assertEqual(ledger["records"]["master:retail"]["status"], "FAIL")
        self.assertEqual(ledger["records"]["master:retail"]["case_counts"]["FAIL"], 1)

    def test_failed_setup_remains_pending_after_projection(self):
        plan, state = self.plan(self.identity)
        with tempfile.TemporaryDirectory() as directory:
            result = sweep.collect(plan, self.policy, "android-single", directory, "secret raw setup detail")
            self.assertNotIn("secret raw", json.dumps(result))
            self.assertEqual(result["results"][0]["status"], "BLOCKED")
            self.assertFalse(result["results"][0]["attempted_tests"])
            self.assertEqual(sweep.reconcile(plan, self.policy, state, [result])["records"], {})

    def test_corpus_setup_stages_survive_projection_without_raw_diagnostics(self):
        plan, state = self.plan(self.identity)
        for kind in ("metadata-cli-setup", "corpus-worker-configure", "corpus-worker-build"):
            with self.subTest(kind=kind):
                receipt = {
                    key: plan[key] for key in ("schema", "target_sha", "catalog_hash", "batch_id", "retail_assets")
                }
                receipt.update(
                    lane="android-single",
                    results=[
                        {
                            "id": "master:retail",
                            "status": "BLOCKED",
                            "phase": "setup",
                            "reason": "PRIVATE_COMPILER_OUTPUT",
                            "blocker_kind": kind,
                            "exit_code": 9,
                            "retryable": True,
                            "attempted_tests": False,
                        }
                    ],
                )
                clean = retail.public_receipt(receipt)
                self.assertEqual(clean["results"][0]["blocker_kind"], kind)
                self.assertEqual(clean["results"][0]["exit_code"], 9)
                self.assertNotIn("PRIVATE_COMPILER_OUTPUT", json.dumps(clean))
                with patch.dict(os.environ, {"GITHUB_RUN_ID": "123"}):
                    ledger = sweep.reconcile(plan, self.policy, state, [receipt])
                self.assertEqual(ledger["records"], {})
                self.assertIn("master:retail", ledger["retryable"])

    def test_checkout_cli_rejects_untrusted_or_changed_configuration(self):
        plan, _ = self.plan(self.identity)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            sweep.write(root / "plan", plan)
            sweep.write(root / "policy", self.policy)
            argv = [
                "sweep",
                "retail-check",
                "--plan",
                str(root / "plan"),
                "--policy",
                str(root / "policy"),
                "--lane",
                "android-single",
            ]
            for changes in (
                {"GITHUB_EVENT_NAME": "pull_request"},
                {"RETAIL_ASSETS_COMMIT": "c" * 40},
                {"RETAIL_ASSETS_COMMIT": ""},
            ):
                with (
                    patch.dict(os.environ, {**ENV, **changes}, clear=True),
                    patch("sys.argv", argv),
                    self.assertRaises(ValueError),
                ):
                    sweep.main()
            with patch.dict(os.environ, ENV, clear=True), patch("sys.argv", argv), patch("builtins.print"):
                self.assertEqual(sweep.main(), 0)

    def test_reusable_workflow_passes_only_named_retail_secret(self):
        caller = (ROOT / ".github/workflows/nightly-tooling-sweep.yml").read_text()
        callee = (ROOT / ".github/workflows/android-nightly-tooling.yml").read_text()
        android_job = caller.split("\n  android:\n", 1)[1].split("\n  finish:\n", 1)[0]
        # A selected environment alone does not expose its secrets to a reusable job
        self.assertIn(
            "    secrets:\n      RETAIL_ASSETS_READ_TOKEN: ${{ secrets.RETAIL_ASSETS_READ_TOKEN }}\n", android_job
        )
        named_secrets = android_job.split("    secrets:\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(
            named_secrets.splitlines(), ["      RETAIL_ASSETS_READ_TOKEN: ${{ secrets.RETAIL_ASSETS_READ_TOKEN }}"]
        )
        declaration = callee.split("    secrets:\n", 1)[1].split("\n\n", 1)[0]
        self.assertEqual(declaration.splitlines(), ["      RETAIL_ASSETS_READ_TOKEN:", "        required: false"])
        # Public/JVM calls need no credential; the existing retail-only runtime gate does
        self.assertNotIn("    environment:", android_job)
        self.assertIn(
            "        if: (inputs.recheck_stack != true || steps.stack.outputs.run == 'true') && (inputs.retail_assets)\n",
            callee,
        )
        self.assertIn('[[ -n "$RETAIL_READ_TOKEN" ]]', callee)

    def test_xl_reusable_secret_contract_and_empty_token_diagnostic(self):
        caller = (ROOT / ".github/workflows/xl-pr-assets.yml").read_text()
        callee = (ROOT / ".github/workflows/nightly-tooling-sweep.yml").read_text()
        smoke = caller.split("\n  smoke:\n", 1)[1].split("\n  report:\n", 1)[0]
        secrets = smoke.split("    secrets:\n", 1)[1].split("    with:\n", 1)[0]
        self.assertEqual(secrets, "      RETAIL_ASSETS_READ_TOKEN: ${{ secrets.RETAIL_ASSETS_READ_TOKEN }}\n")
        declaration = callee.split("  workflow_call:\n", 1)[1].split("    inputs:\n", 1)[0]
        self.assertEqual(declaration, "    secrets:\n      RETAIL_ASSETS_READ_TOKEN:\n        required: true\n")
        check = callee.split("      - name: Check admitted retail credential availability\n", 1)[1].split(
            "      - name: Check out immutable private retail inputs", 1
        )[0]
        self.assertIn("if: matrix.retail", check)
        self.assertNotIn("secrets: inherit", caller)

    @unittest.skipUnless(sys.platform == "linux", "The retail host shell guard runs on Linux")
    def test_xl_empty_token_shell_diagnostic(self):
        callee = (ROOT / ".github/workflows/nightly-tooling-sweep.yml").read_text()
        check = callee.split("      - name: Check admitted retail credential availability\n", 1)[1].split(
            "      - name: Check out immutable private retail inputs", 1
        )[0]
        script = "\n".join(line[10:] for line in check.split("        run: |\n", 1)[1].splitlines())
        # Exercise the exact static shell guard with booleans only, never a real token
        for available, code in (("true", 0), ("false", 1), ("", 1)):
            result = subprocess.run(
                ["bash", "-c", script],
                env={**os.environ, "RETAIL_TOKEN_AVAILABLE": available},
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(result.returncode, code, result.stderr)
            self.assertEqual(bool(result.stdout), code != 0)
            if code:
                self.assertIn("Private retail checkout token unavailable", result.stdout)

    def test_workflow_secret_and_artifact_boundary_is_explicit(self):
        for name in ("nightly-tooling-sweep.yml", "android-nightly-tooling.yml"):
            source = (ROOT / ".github/workflows" / name).read_text()
            requested = "matrix.retail" if name == "nightly-tooling-sweep.yml" else "inputs.retail_assets"
            trusted_retail = (
                requested + " && github.repository == 'larsonm-personal/dxx-redux'"
                " && github.ref == 'refs/heads/cmake'"
                " && github.workflow_ref == 'larsonm-personal/dxx-redux/.github/workflows/nightly-tooling-sweep.yml@refs/heads/cmake'"
                " && (github.event_name == 'schedule' || github.event_name == 'workflow_dispatch')"
            )
            if name == "nightly-tooling-sweep.yml":
                trusted_retail = (
                    requested + " && github.repository == 'larsonm-personal/dxx-redux'"
                    " && github.ref == 'refs/heads/cmake' && ((github.workflow_ref == "
                    "'larsonm-personal/dxx-redux/.github/workflows/nightly-tooling-sweep.yml@refs/heads/cmake'"
                    " && (github.event_name == 'schedule' || github.event_name == 'workflow_dispatch'))"
                    " || (github.workflow_ref == 'larsonm-personal/dxx-redux/.github/workflows/xl-pr-assets.yml@refs/heads/cmake'"
                    " && github.event_name == 'workflow_run'))"
                )
            # Environment access and deployment creation must share the full trust gate
            self.assertIn(
                "    environment:\n"
                "      name: ${{ " + trusted_retail + " && 'retail-ci' || 'asset-free' }}\n"
                "      deployment: ${{ " + trusted_retail + " }}\n",
                source,
            )
            self.assertNotIn("secrets: inherit", source)
            self.assertIn("repository: larsonm-personal/dxx-redux-test-assets", source)
            self.assertIn("token: ${{ secrets.RETAIL_ASSETS_READ_TOKEN }}", source)
            if name == "nightly-tooling-sweep.yml":
                before_checkout = source.split("      - name: Check out immutable private retail inputs", 1)[0]
                availability = before_checkout.split("      - name: Check admitted retail credential availability", 1)
                self.assertNotIn("secrets.RETAIL_ASSETS_READ_TOKEN", availability[0])
                self.assertIn("RETAIL_TOKEN_AVAILABLE: ${{ secrets.RETAIL_ASSETS_READ_TOKEN != '' }}", availability[1])
                self.assertIn("nightly_tooling_sweep.py retail-check", before_checkout)
            else:
                self.assertIn("unset RETAIL_READ_TOKEN", source)
            self.assertIn("--stage target/game_data/retail-ci --include-missions", source)
            self.assertIn("results/retail-verification.json", source)
            self.assertIn("rm -rf retail-input", source)
        android = (ROOT / ".github/workflows/android-nightly-tooling.yml").read_text()
        first_step = android.split("      - name: Check out trusted sweep controller")[0]
        self.assertIn("$GITHUB_WORKFLOW_REF", first_step)
        self.assertIn("$GITHUB_EVENT_NAME", first_step)
        self.assertIn("github.workflow_ref ==", first_step)
        self.assertIn("github.repository ==", first_step)
        for step in android.split("      - name: "):
            if "uses: actions/cache/save@" in step:
                self.assertIn("!inputs.retail_assets", step)
            if "uses: actions/upload-artifact@" in step and "retail-safe" not in step:
                self.assertIn("!inputs.retail_assets", step)


if __name__ == "__main__":
    unittest.main()
