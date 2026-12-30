# Work to consider after cleanup3

This is a list of candidates. All checkboxes start open. The [third cleanup
plan](2026-12-29-cleanup3.md) describes the work that produced these leads.
The [original feature and bug notes](../outstanding_bugs.md) remain separate.
Some of those reports are old. Reproduce them on the intended edition and
device before deciding whether a code change is warranted.

## Where to start

| Order | Candidate     | Reason to do it early                                                            |
| ----- | ------------- | -------------------------------------------------------------------------------- |
| 1     | I01, I02      | Protect existing content when replacing a large pack or combining imports        |
| 2     | R01, R02, R03 | Separate remaining raw differences from changes a player can see or collide with |
| 3     | S01, S02      | Confirm the two engine fixes survive a second level and a save boundary          |
| 4     | L01, L02      | Move one responsibility at a time out of the largest launcher files              |
| 5     | T01, T02      | Make the same checks practical in a fresh worktree and on a small disk           |

**P1** covers data preservation, behavior differences and missing evidence
for a recent change. **P2** covers maintainability and broader regression
coverage. **P3** marks product choices and exploratory work. A check can
finish with evidence that no behavior change is necessary. Keep the smallest
reproducer and the relevant negative control when that happens.

Use one game or edition as the control when changing the other. Keep
format-specific behavior in its existing owner. Share logic only after the
tests show which behavior really is common. Keep original game assets,
captured runs and machine-specific paths out of the repository.

## I. Imports, staging and installed content

Start in [SetupFileImport.kt](../app/src/main/java/com/dxxredux/app/SetupFileImport.kt),
[ModManager.kt](../app/src/main/java/com/dxxredux/app/ModManager.kt) and
[MissionZipExtractionStore.kt](../app/src/main/java/com/dxxredux/app/MissionZipExtractionStore.kt).

- [ ] **I01 - Interrupt replacement between filesystem operations (P1).**
      The current batch can undo exceptions while the process is alive. Stop a
      disposable app process after each archive, extraction directory and manifest
      rename, then reopen the launcher. Check that either the old or new pack is
      complete and launchable. Design startup recovery only for observed gaps.
- [ ] **I02 - Exercise a mixed picker selection on a device (P1).**
      Select a DXA, a cacheable mission, a failing archive and a general game-data
      ZIP. Complete the two prompts in both orders. Confirm the successful files
      appear once, errors stay identifiable, the other prompt keeps its files and
      the busy indicator clears. Repeat with the same filename in two directories.
- [ ] **I03 - Cancel at the last byte (P1).** Use a provider that can pause
      before the final read, after close and before publication. Cancel each time.
      Verify the old file, extracted assets and both manifests are still usable
      or reflect one complete new installation. Include a provider with no size.
- [ ] **I04 - Recreate the activity during a pending import (P1).** Cover
      rotation, returning from a picker, backgrounding and a second activity
      opening while the first is staging. Check that open work survives unrelated
      cleanup and that abandoned work is reclaimed at the next launch.
- [ ] **I05 - Account for peak disk usage (P1).** Measure a nested archive
      with the original, selected child, previous cache and replacement all on
      disk. Include a nearly full destination volume and a separate cache volume.
      Check the required-space message against actual peak bytes and verify retry.
- [ ] **I06 - Try one owner from two managers (P1).** Interleave import,
      enable, reorder and removal of the same mission across manager instances.
      Include an unrelated mod. Reopen both managers and compare order, flags,
      archived bytes and cached paths. Bound the test so a blocked lock is visible.
- [ ] **I07 - Audit the second read of large packs (P2).** Count bytes read
      during probing, archive identification, extraction and content verification.
      Reuse a digest only when the exact staged bytes are still owned. Include
      replacement with equal size and time to catch stale identity reuse.
- [ ] **I08 - Explain ambiguous disc selections (P2).** Pick two CUEs,
      multiple ISOs and mismatched GOG/INST pairs. Decide when to ask which image
      to use. Show all ignored names, avoid silently selecting the first item,
      and keep valid single-image selections unchanged.
- [ ] **I09 - Complete disc cancellation coverage (P2).** Use a mixed data
      and audio disc. Cancel during the second data track, while identifying
      audio and immediately before registering the CUE. Check descriptor cleanup,
      retained tracks and a successful retry with the same basename.
- [ ] **I10 - Verify package ownership across file sets (P1).** Reproduce the
      reported D2 demo, Mac, then PC install sequence. Compare active-set inventory
      and source hashes before and after each switch. Make any replacement prompt
      identify exactly which conflicting files would change.
- [ ] **I11 - Extend the mission isolation matrix (P2).** Give two packages
      identical HOG, music and replacement texture filenames. Launch A, B and a
      built-in mission in the same process, then repeat after previewing B.
      Follow the [asset isolation study](../MISSION_ASSET_ISOLATION_STUDY.md) and
      assert actual asset provenance at each step.

## R. Native D1 and imported D1

The five compact scenes on this working tree agreed on frame, object,
simulation RNG and terminal comparisons. Each strict world comparison still
reported differences in `effects[].sidenum` and `effects[].wall_bitmap`.
These are local measurements for combat, door, flight, loot and pickup.
The scoped flight gate and full world qualification are separate.
See [fault probes](../tests/public_d1_fault_probes.md) and
[asset verification](../tests/INPUT_DEMO_ASSETS.md).

- [ ] **R01 - Classify every remaining effect difference (P1).** Group the
      world trace by effect slot, active segment, animation source and boundary.
      Native D1 can retain side 0 for an inactive effect while D2 clears it to
      -1. Prove the inactive case is never used as a live wall. Include an active
      one-shot as a control and keep the raw comparison exact.
- [ ] **R02 - Check excluded shareware animations (P1).** D1 registers a
      placeholder bitmap for a skipped animated brush. The imported reader can
      use index 0. Trace each differing slot to the source definition and any
      reachable surface, including a destroyed monitor. Compare visible pixels
      and collision samples before changing either asset table.
- [ ] **R03 - Replay the moving fan with the repaired timer (P1).** Capture
      the ordinary flare path, no-flare control and a delayed shot with a matched
      pilot. Compare frame, timer, selected bitmap, sampled pixel, flare lifetime
      and crossing. Preserve the old failure matcher for its historical captures.
- [ ] **R04 - Recheck concussion force on proximity mines (P1).** Start with
      the level-three trainee route and its independent no-shot control. Inspect
      mine velocity across boundaries 409 and 410 and bind the parent to the
      actual player in each run. If a difference survives, isolate the D1 rule in
      the existing explosion owner and verify native D2 still behaves as before.
- [ ] **R05 - Make the repaired checks repeatable in CI (P1).** Run the public
      monitor comparison on both profiles. Require the unchanged native oracle,
      camera and input sequence. Add a control that offsets only the initial timer
      and another that changes only the player signature. Each must fail for its
      own reason.
- [ ] **R06 - Separate new evidence from historical fault matching (P2).**
      Give the fan and mine checkers a current comparison mode with exact identity,
      parent and event checks. Preserve the modes that require the old 1-to-0
      signature change. Feed each mode the opposite evidence and require rejection.
- [ ] **R07 - Broaden compact gating one scene at a time (P2).** Establish
      repeatable results for door, loot, combat and pickup on Windows and Linux.
      Add each independently to the appropriate gate. A changed terminal result,
      missing frame or RNG context must still fail even when the summary agrees.
- [ ] **R08 - Compare native and imported retail cases again (P2).** Revisit
      the recorded level 14 to 18 work in the [implementation ledger](asset%20management/d1-in-d2-implementation-ledger.md).
      Pin asset set, pilot, difficulty and executable. Run native twice before
      comparing imported D1. Report the first differing field and the preceding
      input in each case.
- [ ] **R09 - Check signatures after slot reuse (P1).** Exercise a player
      shot, object deletion, slot reuse, death and respawn. Verify live projectile
      parents and RNG context against the actual actor. Include a level whose
      first allocated object differs from the shareware level-one fixture.
- [ ] **R10 - Investigate MacPlay compatibility by dependency (P3).** For
      each available edition, record which exact data or model blocks D1 gameplay
      in D2 or the optional GuideBot. Cover missing, supported and mixed sources.
      Improve the launcher explanation before proposing new edition support.

## S. Saves, transitions and recovery

Use the [ordinary save checks](../tests/PUBLIC_SAVE_CONTINUATION.md) and
[D1 translation checks](../tests/D1_SAVE_TRANSLATION_RUNTIME.md) as different
contracts. A readable save alone says little about the next few seconds.

- [ ] **S01 - Check effect phase through transitions (P1).** Observe monitors
      and a running one-shot before save, after restore, on a second level and
      after returning to the first. Fresh assets need initial timers. Restored
      assets need their saved phase. Catch any second initialization after restore.
- [ ] **S02 - Test translated projectile ownership (P1).** Save native D1 with
      a live laser, flare and mine. Translate into D2, advance one frame and compare
      parent slots, signatures, lifetime and first damage attribution. Include a
      removed parent and a byte-swapped save.
- [ ] **S03 - Find the earliest active-door continuation difference (P1).**
      Compare uninterrupted play, save without reload and save with reload.
      Record health, wall animation, collision time, object link order and the
      next RNG draw. Identify the first causal field before changing clock rebasing.
- [ ] **S04 - Verify interrupted autosaves (P1).** Stop the app while
      backgrounding, rotating autosaves and writing the thumbnail. On relaunch,
      offer only a complete save with a matching pilot, level and screenshot.
      Preserve the previous successful slot on failure.
- [ ] **S05 - Check rewind across linked state (P2).** Rewind across a
      trigger, weapon pickup, GuideBot goal change and death. Compare the second
      playthrough with the first and check that future rewind entries are discarded
      when the player takes a different path.
- [ ] **S06 - Measure autosave stalls where they occur (P2).** Separate
      gameplay pause, serialization, image capture and storage time on one
      slower device. Use ordinary play and co-op separately. Change only a measured
      bottleneck and keep restore and power-loss checks in the comparison.
- [ ] **S07 - Scope shareware-to-retail save transfer (P3).** Compare mission
      identities, level layouts and object definitions for each edition. Produce
      a small compatibility table and clear refusal reasons. Any conversion
      prototype should create a separate slot and leave the source playable.

## L. Launcher structure and interaction

The useful boundaries in [SetupActivity.kt](../app/src/main/java/com/dxxredux/app/SetupActivity.kt)
are decisions, storage, long-running work and UI. Extract one boundary at
a time and remove the superseded path in the same change.

- [ ] **L01 - Make picker routing a testable decision (P2).** Separate cheap
      classification from provider probing in `processPickedUris`. Pass the
      discovered facts into one routing function. Table-test demo installers,
      DXA, general ZIP, mission ZIP, resource pack, music, configuration and
      ambiguous disc combinations while retaining the current processing order.
- [ ] **L02 - Separate mod inventory from launch preparation (P2).** Start
      with the operations in `ModManager` that read and reorder manifest entries.
      Move one coherent group behind its existing API. Check persisted order,
      unknown optional fields, enabled sets and identical launch output. Avoid a
      class for each file type.
- [ ] **L03 - Consolidate copy progress for confirmed results (P2).** Review
      loose-file and extracted-file confirmation in the launcher. Share the copy,
      hash, cancellation and result accounting where the behavior matches.
      Delay the final progress callback deliberately and verify that a later
      import never inherits the previous filename or percentage.
- [ ] **L04 - Keep mixed results readable (P2).** Prototype a short count of
      installed and failed files with a per-file details view. Preserve filenames,
      the cached-pack hint and actionable free-space failures. Check ten failures,
      one success, long names and controller-only dismissal.
- [ ] **L05 - Separate metadata request preparation from response handling
      (P2).** Android logged a compiler instruction-limit warning for
      `LevelMetadataAnalyzer.analyze`. Extract request preparation and decoding
      first. Compare output and cancellation cleanup for loose, HOG, ZIP and
      provider-backed inputs. Measure the warning and elapsed time independently.
- [ ] **L06 - Verify the preview return path (P2).** Recheck the reported
      Back-key problem in `LevelPreviewActivity` with system Back, controller
      Back and the explicit close button. Require a single return, preserved
      scroll position and no second preview launch after rotation.
- [ ] **L07 - Cover controller focus without touch (P2).** Walk through setup,
      sliders, import errors, preview, settings and game launch on a TV layout.
      Give each selected control a visible focus indication. Check that closing
      a modal restores focus to a present, enabled control.
- [ ] **L08 - Clarify reset scopes (P2).** Inventory what the two graphics
      default actions change. Record before and after values for touch,
      controller, renderer and pilot settings. Align the label and confirmation
      with the behavior, then test persistence across relaunch.
- [ ] **L09 - Reduce the launcher settings file by feature (P2).** In
      `SetupSections.kt`, find the smallest self-contained settings group with
      duplicated summaries or switches. Give it one formatter and one change
      callback. Compare controller order and visible labels before and after.

## G. Rendering, gameplay view and input

Start with [merged wall diagnostics](../app/src/main/cpp/shared/merged_wall_debug.c)
and the [gameplay view fixture](../tests/gameplay_view_lifecycle_fixture.hpp).

- [ ] **G01 - Make face selection checks permanent (P2).** Carry a small
      explicit selection table into the normal host tests. Include a complete
      face beating a larger partial face, center hits, overlap ties, exactly
      half a pixel, equal draw order, no candidates and a full result buffer.
      Assert the exact selected sequence without retaining two implementations.
- [ ] **G02 - Check both wall render paths on hardware (P2).** Repeat the
      merged-wall snapshot and forced two-pass scripts on a physical GPU with
      normal and high-resolution textures. Compare selected faces and captured
      pixels at the same pose. Keep emulator and physical evidence separate.
- [ ] **G03 - Exercise headless-to-window transitions (P1).** Start each
      engine without a window, open and resize the game view, toggle automap,
      close the window and reopen. Check projection, canvas dimensions and input
      coordinates on native D1, native D2 and imported D1.
- [ ] **G04 - Isolate the first frame after co-op scores (P2).** Capture the
      last score frame, first loading frame and first playable frame. Trace
      viewport, clear and texture ownership through the transition. Include a
      normal single-player level change before deciding where a fix belongs.
- [ ] **G05 - Test touch controls sharing a drag zone (P2).** Start a drag
      on a button and on empty space, slide across the boundary and release
      two pointers in either order. Verify one action per press and no stuck
      turn, thrust or firing state after interruption.
- [ ] **G06 - Offer marker placement without a keyboard (P3).** Prototype
      controller and touch entry with cancel, confirm and a full marker list.
      Verify placement, later editing and focus return without stealing normal
      gameplay bindings.
- [ ] **G07 - Explore scalable gameplay text (P3).** Try two sizes for score
      lines, chat, GuideBot prompts and briefing text. Check long translations,
      split HUD layouts and the smallest supported display. Preserve the original
      setting as the comparison case.
- [ ] **G08 - Try an optional edge-to-edge automap (P3).** Check map extent,
      overlays and touch insets on wide and narrow displays. Keep the original
      layout selectable and restore the precise gameplay viewport on exit.

## A. Audio, music and media lifetime

Use [sound trace guidance](../SOUND_TRACE.md), the
[soundfont checks](../tests/soundfont-downloads.md) and the measured mixer
output in `test_audio_mix.ps1`. Separate the requested source, the opened
resource and the audio that reached the mixer.

- [ ] **A01 - Verify cancellation across audio downloads (P1).** Use a local
      test server to pause before headers, midway through a body and during file
      validation. Cancel at each point. Check call termination, response closure,
      temporary files, the prior installed font and the first successful retry.
- [ ] **A02 - Check lookup pacing across retries (P2).** Run concurrent
      identifying requests with an injected clock and scripted service failures.
      Record request start times across retry and cancellation. Verify that one
      caller's backoff does not delay an unrelated lookup past the shared limit.
- [ ] **A03 - Diagnose reported FM unavailability (P2).** Use D1 v1.4 demo
      assets to trace song identification, selected backend, instrument bank
      availability and the fallback reason. Compare title and in-level tracks
      before changing a message or an audio rule.
- [ ] **A04 - Exercise disc preview ownership (P1).** Preview music, launch
      from the same CUE, return to setup, then switch file sets. Check descriptors
      and playback position after natural completion, interruption and provider
      loss. Include a provider that only supports sequential reads.
- [ ] **A05 - Compare actual audio across transitions (P2).** Run native
      and imported levels with a custom music source and a sound replacement.
      Record playback windows around pause, load and exit. Distinguish silence,
      a duplicate source and an old sample leaking into the next level.
- [ ] **A06 - Clarify music and equalizer descriptions (P3).** Review the
      current backend descriptions against actual supported controls. Replace
      unclear claims with a short explanation of what the setting changes,
      how to preview it and why a choice might be unavailable.

## N. Co-op and multiplayer state

Use isolated local players, pinned content and scripted transitions.
Start in [the launcher multiplayer package](../app/src/main/java/com/dxxredux/app/multiplayer)
and [co-op transition tests](../tests/test_coop_transition_policy.ps1).

- [ ] **N01 - Time co-op level changes (P2).** Record host and client phases
      for exit, score review, next-level loading, readiness and the first playable
      frame. Separate time spent waiting for input from loading or synchronization.
      Repeat with a cold and a warm cache before optimizing.
- [ ] **N02 - Reproduce joining a migrated host (P1).** Start three players,
      let the host leave during ordinary play and join again using the elected
      host. Check the roster, shared level, scores and next transition. Repeat
      with host departure during a score screen.
- [ ] **N03 - Exercise progression under ordinary departures (P1).** Cover
      reactor destruction, countdown, secret exit, one participant returning
      late and a second device sleeping. Require one agreed next level, one
      transition per player and a usable way back to the lobby on timeout.
- [ ] **N04 - Check interrupted mission transfer (P1).** Pause and resume a
      large campaign transfer, then switch missions while an earlier request is
      finishing. Check displayed progress, selected mission and local cache
      ownership. A cancelled transfer must leave the installed version playable.
- [ ] **N05 - Keep co-op restore explanations consistent (P2).** Compare
      `CoopSaveCompatibility`, the launcher selection and native restore results
      for a missing player, changed mission and reordered participants. Display
      the reason for each refusal and retain the previous valid selection.
- [ ] **N06 - Clarify QR joining (P3).** Say who should scan the displayed
      code and what happens next. Exercise display, scan, dismiss, return and a
      changed lobby while the code is visible. Include a controller-only host.
- [ ] **N07 - Establish competitive mode controls (P3).** Pick one ordinary
      map and verify spawn, scoring, respawn, player departure and match end on
      two clients. Add team scoring only after individual scores agree across
      clients and the final screen.

## B. GuideBot, routing and level metadata

Keep scoring policy, route feasibility and presentation as separate decisions.
Use the [route decision code](../app/src/main/cpp/shared/guidebot_route_decision.c)
and the existing [reference fixtures](../tests/guidebot_redux_reference.c)
to make behavior changes reviewable.

- [ ] **B01 - Evaluate the deferred GuideBot scoring changes (P2).** Compare
      current ranking with the earlier proposal on levels with keys, hostages,
      optional loot, blocked goals and ties. Log the selected goal, competing
      scores, actual travel and route completion. Review changed decisions before
      adopting any new weights or changing reference results.
- [ ] **B02 - Reproduce a moving return target (P2).** Have the player change
      rooms twice while the bot comes back. Observe search target, replan count,
      distance and eventual rendezvous. Verify the earlier return-to-player fix
      before considering additional route updates.
- [ ] **B03 - Replan on meaningful world changes (P2).** Start a route that
      needs a trigger, a key or a destructible wall. Change only that prerequisite,
      verify the new reachable set and check that unrelated animation updates
      leave the route alone. Include save and restore mid-route.
- [ ] **B04 - Compare planning with actual flight (P1).** Select a narrow
      passage and a moving door from the route regressions. Preserve the first
      rejected segment and collision reason when the live flight disagrees with
      a successful plan. Keep simulation and in-game evidence distinct.
- [ ] **B05 - Check cache invalidation when content changes (P1).** Warm the
      route cache, replace an archive with the same filename and different
      geometry, switch file sets and return. Compare the reopened preview and
      live goal order to a cold calculation for the new content.
- [ ] **B06 - Prove foreground work wins (P2).** Start background route
      precomputation, select another mission and enter the game. Measure time to
      the requested metadata and trace cancellation of obsolete requests. Include
      a failed worker and verify a subsequent request can finish.

## T. Tests, build tools and duplication

See the [catalog guidance](../tests/README.md), [host suites](../tests/HOST_TEST_SUITES.md),
[workspace cleanup rules](../CLEANUP.md) and [quality checks](../CODE_QUALITY.md).
Keep test discovery, fixture preparation and execution independently usable.

- [ ] **T01 - Test external data roots systematically (P1).** Run the demo
      and Enemy Within owners from a linked worktree with no local payloads.
      Audit other fixture owners for direct references to the checkout. Use the
      configured root for payloads, retain tracked manifests in the checkout and
      verify that a missing external file reports its actual expected path.
- [ ] **T02 - Make disk reserve failures explicit in host tests (P1).** The
      frozen runner test can report a missing diagnostic archive when a 4 GiB
      reserve actually stopped it earlier. Distinguish preflight failure from
      publication failure. Exercise both with a controlled space provider without
      filling a real disk or weakening the default production reserve.
- [ ] **T03 - Run the platform-specific controls where they apply (P2).**
      Run the advisory lock test and case-only filename ambiguity test on a
      case-sensitive POSIX filesystem. Keep a Windows run for drive letters,
      spaces, Unicode paths and rename behavior. Publish skip reasons by test.
- [ ] **T04 - Remove dependence on untracked historical captures (P2).**
      The optional phase test looks for two local exploration directories.
      Provide an explicit fixture path or a small trusted capture manifest.
      Verify missing, wrong-revision and correctly paired recordings separately.
- [ ] **T05 - Cover the compatibility command interface (P2).** Exercise
      each dispatch table in `test_upstream_compat.cpp` with supported arguments,
      omitted arguments, wrong engine and extra arguments. Document current
      fallback behavior first. Require the requested fixture's own pass marker.
- [ ] **T06 - Split the largest native fixture by behavior (P2).** Start with
      one group that already has a common setup and teardown, such as save
      runtime checks. Move its helpers next to the related fixture headers.
      Compare the registered test list, CLI names, diagnostics and exit codes
      on both engines, including builds without optional audio support.
- [ ] **T07 - Consolidate host process completion checks (P2).** Inventory
      repeated process and log polling in the test harness. Share a helper only
      where ownership, timeout and success evidence agree. Cover stale results,
      incomplete JSON, child failure, successful exit and timeout cleanup.
- [ ] **T08 - Track cold versus warm emulator startup (P2).** Record boot,
      package readiness, launcher readiness and first gameplay separately.
      Exercise a software-rendered cold boot and a warm repeat. Keep game
      assertions unchanged and report the exact phase that times out.
- [ ] **T09 - Make large optional JVM fixtures easy to find (P2).** Summarize
      which local archive and extracted fixtures each skipped test needs. Include
      the XL distribution, texture adapter, original Pumo package and Anniversary
      disc. Verify a source-free run and a fully provisioned run independently.
- [ ] **T10 - Keep replay diagnostics small and useful (P2).** Measure the
      size of compressed state, RNG and screenshot artifacts on long campaigns.
      Compare analysis time and exact decoded content before changing defaults.
      Check that a live producer retains its files during another run's cleanup.
- [ ] **T11 - Exercise build variants before moving shared code (P2).**
      Configure independent D1 and D2 builds on Windows, Linux and macOS. Include
      headless, graphics and an Android ABI build. Compare test discovery and
      check which shared files really require game-specific defines.
- [ ] **T12 - Identify Gradle deprecations by owner (P2).** Run the same
      offline debug and JVM tasks with warning detail enabled. Separate build
      script changes from plugin changes. Make the smallest compatible correction
      first and verify APK contents, instrumentation discovery and offline reuse.

## X. Optional content and longer-term ideas

These are options for a later decision. Use the existing
[extension catalog](../XL_compat/EXTENSIONS.md) and
[Pumo playtest notes](../XL_compat/PUMO_PLAYTEST.md) for current support.
For an actual D2X-XL implementation tranche, follow
[$d2xxl-tranche](../../.agents/skills/d2xxl-tranche/SKILL.md).

- [ ] **X01 - Make extension support understandable in the browser (P3).**
      Choose a known supported level, a partial case and an unsupported case.
      Map the catalog's evidence to concise, accurate player-facing reasons.
      Check that a successful preview alone cannot mark a level fully playable.
- [ ] **X02 - Audit add-on resource precedence (P2).** Compare base game,
      selected package, global add-on and a conflicting disabled package. Trace
      sound, model and texture sources through preview, play, save, restore and
      return to the built-in game. Preserve existing catalog classifications.
- [ ] **X03 - Recheck the original Pumo package beyond extraction (P2).**
      Use the owned archive for ordinary play. Verify a level transition, custom
      resource selection, soundtrack choice and restore after process restart.
      Record the first unsupported behavior separately from successful parsing.
- [ ] **X04 - Prototype a demo spectator view (P3).** Decide which camera
      changes can be presentation-only. Compare input, object state and RNG
      with the unmodified playback at several checkpoints. Keep it opt-in until
      the simulation traces agree.
- [ ] **X05 - Explore a shared desktop launcher (P3).** Pick one read-only
      feature such as mission inventory. List dependencies on Android context,
      storage providers and native metadata. Prototype the smallest portable
      model, compare the same input on desktop and Android and estimate migration
      cost before committing to a UI framework.
- [ ] **X06 - Offer a useful sideload update link (P3).** Check existing
      distribution identifiers and About-screen behavior first. Open the project's
      official release page only for the intended channel. Verify offline handling,
      controller focus and unchanged store-build behavior.

## How to close an item

Record the game, edition, relevant settings, build type and smallest fixture.
State what was observed, what changed and how the original failure is caught.
Name the control that should remain unchanged. For an exploratory item, record
a decision and the evidence behind it before expanding its scope. Keep partial
and skipped checks visible alongside passing ones.
