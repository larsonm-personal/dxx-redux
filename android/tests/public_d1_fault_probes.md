# Public D1 fault probes

These test-only recipes exercise native D1 and D1 imported into D2 with the pinned
Descent 1 v1.4 shareware assets. They start at the authored level spawn and use
ordinary player controls. They do not move objects directly, alter inventory,
install saves, or use cheats. Existing public and retail gates remain separate.

## Capture and evidence

For qualifying candidates, use `capture_public_d1_fault_probes.py` with the exact
clean source revision, an independently configured native D1 build directory,
pinned assets, and a new output directory. It reconfigures recorder metadata,
requires a successful fixture build, verifies source and executable identity,
and only then starts capture. Build failure must never fall through to an older
executable. A successful capture is still only a candidate for admission.

```sh
python3 android/tests/capture_public_d1_fault_probes.py \
  --repo "$PWD" --build "$PWD/temp/native-d1-build" \
  --assets /path/to/pinned/d1 --output "$PWD/temp/new-fault-capture" \
  --revision FULL_PUBLISHED_SOURCE_COMMIT --scenario effect-phase \
  --pack --screenshots
```

The helper retains a manifest, configure/build/capture logs, source and binary
hashes, and full raw evidence. `--no-missile` creates the independent causal
control for missile scenarios. Optional `--gzip-raw` creates lossless archival
copies only after successful packing and retains the originals. The separate
effect and mine checkers must still examine their detailed observations.

The native `test_upstream_compat` executable accepts:

- `--public-level-replay <d1-data> missile-self-splash`: fly toward a nearby solid
  wall, aim, and fire one of the ordinary starting concussions
- `--public-effect-phase <d1-data>`: fly to the early level-one monitor at segment
  11, hold position, and face side 0
- `--public-level-replay <d1-data> mine-blast`: start level three on the ordinary
  trainee difficulty, collect an authored proximity pickup, clear nearby threats
  with lasers, drop a mine, strafe, and fire a concussion at solid geometry

`DXX_PUBLIC_CAPTURE_NO_MISSILE=1` records the same missile scenario without its
concussion firing input. This is a live causal control with its own carried RNG,
not a positive recording with mismatching RNG fields edited afterward.
`DXX_PUBLIC_CAPTURE_SCREENSHOTS=1` saves uncropped renderer screenshots. A new
capture directory and isolated HOME are required on each run. Use Xvfb for the
headed capture path on a display-free Linux host.

Full live recordings, RNG traces, observation traces, capture reports and image
files are evidence. Preserve them even if the candidate fails. The ordinary
compact packer may remove approved telemetry and live state from the input file,
but its oracle must come from the independent native live capture. Every admitted
input and oracle file is limited to 100000 uncompressed bytes. Do not replace a
native oracle with the imported result to make a known fault pass.

Only a clean published source checkpoint and matching rebuilt executable qualify
for final admission. A separately compiled fixture linked against existing engine
objects is useful for exploration, but an inherited version string does not make
it a clean-source capture. Record source and executable hashes explicitly.

## Explicit imported-D1 presentation profile

Native D1 has no missile-camera preference and records that field as disabled.
Normal D2 defaults to enabled. A strict projection guard correctly rejects this
combination before gameplay. Do not remove the recorded field or disable the
guard.

The D2 fixture command `--public-d1-comparison-profile`, run in a new empty
directory, uses `new_player_config`, `write_player_file` and `read_player_file` to
create the explicit `d1match` pilot. It changes only `MissileViewEnabled` to zero,
checks native readback, requires the text profile to stay unchanged, and reports
the one changed binary byte. It also preserves the original default profile for
comparison. The helper does not change production defaults.

The independent imported monitor capture uses this same native-written and
native-read comparison pilot before starting the level. Its actual recording
header therefore declares the matched camera preference, rather than relying on
the camera being inactive during the route.

On Unix, put that named `.plr` and `.plx` in the inherited HOME's `.d2x-redux`
directory and pass `-Pilot d1match` to `run_input_demo_replay.ps1`. That wrapper
copies only the selected pilot into its fresh child HOME. Pilot loading requires
the full headed runtime; the native console backend deliberately does not load
pilots. If an Xvfb wrapper itself establishes HOME, set HOME after that wrapper.

## Animation startup phase regression

The level-one monitors use texture 349 with eclip 24 (`misc066.abm`) and
texture 352 with eclip 26 (`misc068.abm`). Native D1 starts each timer at
its clip's frame time. Publishing the D1 asset table in D2 can replace the
table that game initialization already warmed up. The publication path in
`d2/main/d1_in_d2/d1_in_d2_assets.c` now calls `init_special_effects` on the
replacement table, after adding any GuideBot clips.

Before the fix, eclip 24 started at 4369 in D1 and zero in imported D1.
The first update selected bitmap 881 in D1 and 882 in imported D1.
`reset_special_effects` clears flags and reapplies bitmaps. It leaves the
timer and frame index alone, so the offset survived that reset.

Use `DXX_PUBLIC_CAPTURE_SCREENSHOTS=1` to capture both profiles in separate
directories. For each capture, compare the raw timers, frames, selected
bitmaps, camera and controls against the unchanged native reference from
the repository root.

```sh
python3 android/tests/check_public_effect_phase.py compare \
  --oracle android/tests/fixtures/public_d1_fault_probes/d1-monitor-phase.detail.oracle.json \
  --capture "$CAPTURE_DIR/capture.json" --demo "$CAPTURE_DIR/capture.dximdemo" \
  --report "$CAPTURE_DIR/comparison.json"
```

Both profiles should pass. Reserve `--expect-known-imported-fault` for
older captures with the exact startup-zero and one-frame-offset pattern.
The monitor comparison covers the two observed animations. Continue to
check fan collisions, transparency and the complete world traces separately.
Inactive side numbers and bitmap IDs for excluded shareware animations
still differ in the compact public scenes.

## Known fault: concussion force moves a live proximity mine

The ordinary level-three trainee route collects proximity ammunition, drops a
mine, strafes away, and fires a concussion into solid geometry. Native D1 excludes
weapon objects from radial explosion force (`d1/main/fireball.c:95-105`). D2
explicitly includes proximity mines and applies force without an imported-D1
guard (`d2/main/fireball.c:125-148`).

The exploratory matched-profile pair has 424 frames. The pickup occurs at 377,
the mine is created at 399, and the concussion is fired at 407. Mine slot 130 /
signature 323 agrees physically through raw pre-frame boundary 409. At boundary
410, after the blast during simulation frame 409, its velocity is
`[79237, -44531, 89760]` in D1 but `[-353071, 99215, -21970]` in imported D1. Both
mines remain alive. Raw positions diverge at the same boundary.

All 424 summary gameplay/RNG frames and terminal results still match. This is a
deliberate regression against a false-positive summary-only parity result: the
live object trajectory must be checked separately. A separately captured
no-concussion input retains the ordinary route and mine drop. Its paired mine
positions and velocities agree across all 25 raw samples. Both inputs remain
under 100000 bytes and carry their actual RNG histories.

The original pair recorded player and mine-parent signatures of 1 in native
D1 and 0 in imported D1. The original SIM event contexts also differed only
in the bound player's `ctx_sig`. Event order, algorithm values, object slots
and frame-boundary RNG matched in those recordings.

Current imported gameplay keeps the loader-assigned player signature in
`d2/main/gamesave.c`. The historical mine and fan fault matchers deliberately
require the old signature pattern. Keep them for that evidence. For new
captures, bind parent references to each engine's actual player, compare
the full SIM event stream, and measure the live mine trajectory independently.
Recheck the blast and the control together before drawing a conclusion about
current mine physics.
