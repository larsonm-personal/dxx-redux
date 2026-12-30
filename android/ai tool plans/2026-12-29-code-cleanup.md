# First code cleanup pass

Work in a linked checkout of `cleanup/readability` based on `cmake` at
`fd2d79e85`. Leave commits and publication to the maintainer. The maintainer
later requested a clean original checkout. Preserve a verified recovery
copy of the 50 pending files before transferring or discarding edits.

1. Read the repository guidance and review the uncommitted changes in
   `cmake`, including the files its new code imports. Separate the useful
   changes from unrelated machine maintenance and run records.
2. Survey the tracked code, including both engines, shared Android code,
   XL compatibility, launcher, and tooling. Check repeated implementations
   and inspect static diagnostics for concrete behavior bugs. Prefer one
   clear owner for each rule, keeping engine hooks narrow.
3. Fix confirmed problems in small groups. Reproduce failures with existing
   test targets or focused regression cases. Avoid changing gameplay,
   introducing new dependencies or rewriting upstream files for style.
4. Run the scoped quality tools, both host builds and relevant integration
   tests. Record what was tested and what remains for a later pass.

## Decisions

- Transfer the scoped temporary-file selector and tests. Keep the existing
  traversal, lock checks, Git protection and explicit exclusions. Omit the
  machine-specific disk tools, age-based worktree removal and expired run
  prompts. Carry the D2X-XL skill and its guidance together.
- Keep the GuideBot normal-exit criteria, survey, catalog and simulation
  records together. Preserve results for excluded levels. Check the
  registry in each checkout and verify the selected archive if present.
  See the [fixture notes](../tests/fixtures/guidebot_routing/README.md).
- Share CMake target setup where the two games use the same sources and
  link rules. Keep engine-specific sources and settings visible at the
  call sites. Compare effective build commands and exercise both games.
  Check that installing a game-only build does not require a metadata
  worker build or package TagLib and utf8cpp development files.
- Use one place to evaluate route shot geometry and required keys. An
  unavailable incidence estimate cannot confirm a shot. Share validation
  between co-op travel preflight and commit so a rejected transition does
  not consume a live world. Use a common event writer for RNG traces.
- Keep the D1 and D2 menu, collision and multiplayer hooks in their
  existing owners. Validate dimensions before packing them, check that a
  projectile still refers to its original owner, and defer team selection
  until the actual slot is known. Test both engines for slot reuse, team
  and observer behavior, connection resets and status-list updates.
- Match the console and viewer callbacks to the window event signature in
  both games. Accept read-only source filenames in the D2 segment helpers
  as D1 already does, removing the casts from the shared C++ callers.
- Honor the first display-mode failure in both startup functions. On the
  ES 2 test image, startup continued into drawing with no ES 3 context
  after EGL rejected the configuration. Report the failed mode through
  the existing engine error path. Leave live mode rollback intact.
- Share scroll indicators, touch binding selection and diagnostic file
  actions. Resolve named controls before using the normal layout reader.
  An exported layout already includes axis inversion and gyro references,
  so importing it should preserve them. Test both presets on Android.
- Scroll the controller editor to its highlighted action. In landscape
  the D-pad reached Cancel while the screen still showed only the first
  row. Check Save and Cancel after moving. Follow the current Settings
  menu in the controller, diagnostics, demo, preference and graphics tests.

## Verification

Run the two Windows CTest suites, the Android debug build, JVM tests,
on-device layout and launcher tests, GuideBot catalog and runner tests,
and the workspace fixture. Leave the original game data, save files and
other running emulators alone. Keep previous GuideBot results separate
from new test runs. Record platform gaps and skip counts in the review.
