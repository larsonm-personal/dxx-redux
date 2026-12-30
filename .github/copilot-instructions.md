# Project

Cross-platform Descent 1/2 in C/C++ with SDL; current focus is the Android port

## Architecture

- Minimize changes in `d1/` and `d2/` to ease upstream merges; put shared new code in `android/`. Check both games when adding hooks or fixing duplicated behavior, without broadly deduplicating upstream code
- Keep D2X-XL format knowledge, admission/resource policy, runtime behavior, renderer helpers and developer-only configuration in `android/XL_compat/`. Native `d2/` changes should be narrow integration hooks or necessary changes to the existing native codec/state owner. Do not move or duplicate native save formats, expose private globals, or include large implementation fragments merely to make the native diff smaller. Explain any substantial native edit in the plan/review
- Preserve Windows/Linux/macOS builds. Guard Android-only changes with `__ANDROID__` or separate files; identify Android-related diagnostic additions
- Core edits are appropriate for introspection/automation, touch support, Android filesystem integration, and maintaining a single source of truth. Keep game-format knowledge in the engine (e.g. player-file access through `playsave.c`), not duplicated in Kotlin
- Document constants or interface definitions duplicated across native and JVM code so both copies stay synchronized
- Android launcher/save/config/data formats are currently pre-release and disposable: replace directly without compatibility readers, migrations, or compatibility tests unless requested. Preserve compatibility in `d1/` and `d2/` for upstreaming
- Keep launcher services separate from game-specific code so the launcher can eventually support other games
- Keep dependencies lightweight and cross-platform; pin dependencies and build tools to exact versions or commits

## Code and workflow

- Do not create Git commits, push branches, do merges, etc. unless the user specifically asks for this
- Every D2X-XL tranche handoff must name `$d2xxl-tranche` and link to its [repository skill](../.agents/skills/d2xxl-tranche/SKILL.md). Include the skill name and repository path in any accompanying kickoff prompt so the next run can find it from a fresh worktree
- When the user authorizes a PR-based work run, publication and passing applicable CI are part of the work. Use non-draft, immediate-parent stacked PRs in the authorized fork, publish coherent locally tested checkpoints early, monitor CI while continuing independent work, and fix failures before acceptance. Record final-candidate checks and meaningful skip/blocker reasons in the handoff and next kickoff prompt. This does not authorize merges or upstream publication
- Match existing style, especially in `d1/` and `d2/`, including header-defined string constants. The engine is largely C-style C++; simple RAII and standard containers are welcome in `android/` when they improve safety
- Avoid unnecessary wrappers, abstractions, and duplication. Preserve handmade comments
- Prefer printable ASCII and UTF-8 without BOM. No emoji or em dashes. Omit terminal periods in standalone log messages and comments
- For significant multi-step work, write a plan in `android/ai tool plans/`; skip this for one-step fixes or questions
- Verify code changes with the relevant CMake build and tests; fix new compiler warnings
- For major changes, add or extend a high-level integration test and run it to completion, fixing failures. Prefer meaningful integration coverage over tests for every small function; provide reusable runners for new Android tests
- When adding Android automation tests, register each top-level test in `android/helpers/test_suite_coverage.ps1`. JSON scripts invoked by a PowerShell integration runner must declare `_standalone: false` and `_owner` naming that runner. Add a master timeout in `android/run_all_tests.ps1` when the integration can exceed the default 120s. Before committing test additions, run `pwsh -NoProfile -File android/tests/test_validate_automation_catalog.ps1` and `pwsh -NoProfile -File android/tests/test_run_all_tests_catalog.ps1`
- Format/lint changed code with one scoped, mixed-language invocation:
  `.\android\run-code-quality.ps1 -Fix -Paths path\to\changed-file path\to\changed-dir`
- Reserve unscoped formatting for broad cleanup, formatter/config changes, or release validation. The formatter mutates files: wait for it to exit before editing or rerunning. After interruption or a stale lock, inspect `android/helpers/stop-stale-formatters.ps1` and use `-Kill` if needed

## Build and test entry points

Run commands from the repository root

- Windows host build: `.\run-windows-build.ps1` handles MSVC and CMake/Ninja setup; see `.github/workflows/package-msvc.yml` for CI options
- Before Android Gradle tasks on Windows, set JDK 21:
  `$env:JAVA_HOME='C:\local\jdk-21'; $env:Path="$env:JAVA_HOME\bin;$env:Path"`
- Check devices with `adb devices`; Windows fallback: `C:\local\android-sdk\platform-tools\adb.exe`
- Start/provision an emulator with `.\android\Run-Emulator.ps1` (`-NoBuild` if the APK is current), or `pwsh android/Run-Emulator.ps1` on Linux hosts. Start one when needed for testing; the PowerShell helper may keep tailing logcat after setup
- Run emulator tests serially because they share device state. Clear logcat first, capture output to a file, and check the exit code. Keep temporary artifacts under repo-local `temp/` or `android/temp/`

```powershell
adb logcat -c
.\android\helpers\run_test.ps1 -ScriptName test_launch_to_automap.jsonc -Game d2 2>&1 | Out-File temp\test_output.txt -Encoding utf8
$testExitCode = $LASTEXITCODE
Get-Content temp\test_output.txt -Tail 30
Write-Output "EXIT: $testExitCode"
```

## Debugging and automation

- For on-device problems, add targeted logging to test hypotheses before attempting speculative fixes
- Android logs use `debug_log()` from `android/app/src/main/cpp/shared/android_log.h`, with categories in `debug_log_categories.h`. `con_printf` routes to `DLOG_GAME`; Android does not write `gamelog.txt`. Read debug files via adb or export them from the launcher's Advanced tab
- Inspect game/setup state through the introspection API instead of screenshot/OCR analysis; extend the API when necessary. Implementation: `android/app/src/main/cpp/shared/game_introspect.cpp`
- Use `android/helpers/introspect.sh` for state dumps; useful modes include `menu`, `player`, `position`, `console`, `setup`, `autolog`, and `autoresult`
- Drive tests through the automation API; save reusable scripts in `android/game_scripts/*.jsonc`. Existing scripts demonstrate player/mission/level selection and skipping briefings. Base missions are named "first strike" (D1) and "counterstrike!" (D2)
- The test runner uses durable `files/automation_result.json` for pass/fail and `files/automation_log.jsonl` for step diagnostics; inspect these on failure
- Generate regression text/JSON in a stable, normalized, pretty-printed form at the source, not through a post-run formatter. Compare normalized content excluding generated timestamps before publishing; if unchanged, preserve the existing file bytes, modification time, and generated timestamp so regeneration produces no diff
- Before producing a new timestamped report, package, or scratch run, call `android/helpers/retain-recent-artifacts.ps1` with its planned output path to retain three prior generations; see `android/CLEANUP.md` for native build retention

## Simulation determinism

- Input replays in `android/regression_demos/*.dximdemo` start from a level or save and compare final game state. Per-frame state and `.rngtrace.jsonl` traces help locate divergence; see `android/regression_demos/README.md`
- A replay mismatch may be a regression or remaining engine nondeterminism. Investigate only far enough to test causes and fix the engine; avoid replay-specific compensation
- Existing desyncing demos are evidence, not compatibility targets. New demos can be recorded after the engine is fixed

## Mission metadata regeneration

- Default full regeneration: `.\android\helpers\regenerate_all_mission_metadata.ps1` uses the native host on Windows/Linux. Pass `-Engine Emulator` to build/install the APK and run the emulator ZIP batch
- Fast host-only refresh: `.\android\helpers\regenerate_all_mission_metadata_host.ps1`. This does not validate Android import, storage, staging, or automation behavior
- For custom filters or options, use `android/helpers/run_mission_zip_batch.ps1`; omit `-NoRegressionJson` when regenerating checked-in metadata. Use the emulator path for Android behavior/parity checks
