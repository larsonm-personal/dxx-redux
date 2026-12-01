# Next GuideBot coverage window

Keep the frozen November 30 sample and the eight held-out results as references. Record subsequent attempts on a new run, with the same owner, starting inventory, seed, rate and request when comparing changes. The current case ledger identifies the exact first difference for each attempted member. [November 30 outcome and ownership](xl_guidebot_coverage_report_20261130.md) · [Machine-readable ledger](../XL_compat/evidence/guidebot-coverage-20261130.json)

## Ranked experiments

1. Diagnose the no-target group, starting with Boiling Point XL ordinal 1. The pinned and final candidates loaded the correct Watery Works member from room 2906 with the normal pilot. Both exit and progression requests returned no actionable step. The verifier located exit trigger 35 at 2233:4 but reported the target unreachable at frame zero. Decoded geometry places the authored start and exit in separate components. Trigger 31 at 2319:5 is an authored four-target teleport. Its possible landings, 845, 933, 840 and 842, all enter the exit component. A local ordinary-input diagnostic took the teleport at frame 659 and landed in room 840. It stopped at the next route search. Model the eligible landing set in shared planning and replan from the native landing. The pass condition is a live recommended transport, matching physical contact and a useful next step after the landing. Use another multi-target original for transfer. A geometric scan of 99 eligible originals found two cases with an exit in a separate component and an authored teleport from the start component. Watery Works is the multi-target case. Pumo Mines ordinal 13, pmlev3.rl2, has four separate single-target triggers leading to room 4177. An out-of-sample replay from room 1619 returned no target at frame zero on both builds when asked for ordinal 14. Keep it as the single-target comparison alongside the connected geometry of Boiling Point XL 2 and 4.
2. Resolve the remote unlock approach on Kruel Konflict 2 and Sphere 3. Kruel Konflict 2 advises shooting trigger 0 on 317:2 from the approach near 253, linked to the door at 315:2. The executor selects trigger 11 at 231:0 instead. Sphere 3 advises trigger 4 at 1419:0 with approach 1413 and retains the requested branch to ordinal 4. Compare the authored firing approach with the player-radius search and the native activation mode before changing the shared switch adapter. Check the opened wall and the slope or occlusion at the first invalid shot. An isolated trial admitted existing remote firing search. The Sphere pilot selected trigger 4 but died in room 117 at frame 1266. Kruel Konflict 2 continued selecting trigger 11. The held-out Konflict variant was examined only after its scored run and died at room 168 before operating the newly selected trigger 1. Reproduce the reachability or survival break before changing the firing search again.
3. Reproduce the first unplanned portal on Warp 6 and Boiling Point XL 6. Both are held-out failures. Keep their first-round evidence frozen and use a new diagnosis cohort. Confirm whether a wrong-side crossing, native doorway state or steering target caused the divergence. Verify one other family before keeping a shared steering change.
4. Exercise the signed Warp Shock branch after the destination CLI covers signed ordinals. Warp 4 advertises Weaptest as secret ordinal -1. Validate the origin, contact, loaded member and native return provenance. Use the Sphere 3 sibling negative with exact loaded member checks while developing branch handling.

## First replay

Use Boiling Point XL archive BoilingPoint-XL.zip, descriptor missions/boilpnt.mn2, HOG missions/boilpnt.hog and ordinal 1. The original member is watrwrks.rl2 with SHA-256 c60ed421f6147e95939e38d07d92d00ed1467397991cc35e933a02675c444205. Use the authored start, Trainee, seed 1 and 60 Hz. The current route receipt reaches frame zero with no target. Set the run and data paths from the local workspace handoff. It identifies the archived final executable, authenticated stages and private retail runtime. The command accepts a new output directory.

```powershell
$run = $env:DXX_GUIDEBOT_LOCAL_RUN
$data = $env:DXX_GUIDEBOT_DATA
$engine = "$run/fork-native-ending-engine/dxx-redux-d2-headless-route.exe"
python android/tests/xl_guidebot_flights.py --manifest "$run/frozen-cached.json" --assets $run --data $data --engine $engine --output "$run/next-boiling-1" --case boiling-1 --observe-advice
```

## Paste-ready kickoff

```text
/goal Continue the original XL GuideBot coverage work in C:/local/dxx-redux. Read AGENTS.md, .github/copilot-instructions.md, android/ai tool plans/xl_guidebot_coverage_report_20261130.md and the ranked replay in xl_guidebot_coverage_next_kickoff_20261130.md. Preserve the accumulated checkout, frozen owner sample, held-out evidence and pinned Pumo, Mercury and Counterstrike controls. Resolve the current fork stack and immediate parent before writing.

Begin with the authored Boiling Point XL ordinal 1 start. Check the shared exit and progression requests around the four-target teleport from 2319 side 5. The earlier ordinary-input diagnostic landed in room 840 at frame 659 and stopped at the next search. Pair any change with the same owner, request, starting inventory, seed and time limit. Record the native crossing and progression effect, repeat a conversion in another mission family and verify a representative windowed and passive control. Keep fresh campaign ancestry as a separate result.

This run authorizes commits, pushes and open non-draft immediate-parent PRs only in larsonm-personal/dxx-redux. Leave merging and queueing to the maintainer. Verify each parent's selected replay, suite and separate trusted XL results before opening a child. Keep private originals, saves and raw receipts local. Publish the measured changes, durable evidence and exact next replay.
```
