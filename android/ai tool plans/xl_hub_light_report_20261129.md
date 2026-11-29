# November 29 XL loading qualification

October Pumo Mines ordinal 1 entered Temporal Hub and the pilot survived all 120 updates on both production backends. This is the only newly qualified level. The November 28 evidence tip was [#807](https://github.com/larsonm-personal/dxx-redux/pull/807), above the [#806 production baseline](https://github.com/larsonm-personal/dxx-redux/pull/806). The new runtime is [#808](https://github.com/larsonm-personal/dxx-redux/pull/808), commit `e7e95e57b3568dd89caa028f46f07ada9c7b7890`.

## Entries and live pilots

Each pair gives entries and live pilots at update 120. The #808 collection figures are **calculated** from the two #806 indexes and the measured owner-specific change. The remaining 2,627 cases carry their previous receipts. No full collection sweep was run. [October index](../XL_compat/evidence/format30-october-20261128.jsonl) | [Frozen index](../XL_compat/evidence/format30-frozen-20261128.jsonl) | [Ten original cases](../XL_compat/evidence/format30-case-matrix-20261128.jsonl)

| Inventory | Cases | #806 headless | #808 headless | #806 windowed | #808 windowed |
| --------- | ----: | ------------: | ------------: | ------------: | ------------: |
| October   |   974 |     930 / 928 |     931 / 929 |     930 / 928 |     931 / 929 |
| Pinned    | 1,111 | 1,079 / 1,077 | 1,079 / 1,077 | 1,079 / 1,077 | 1,079 / 1,077 |
| Local     |   543 |     541 / 539 |     541 / 539 |     541 / 539 |     541 / 539 |

Only `missions/single/pmines.mn2`, ordinal 1, qualified for a final rerun. One worker ran the original owner on both executables with idle inputs, Hotshot 2, seed 1 and 120 fixed 60 Hz updates. Both opened `pm-hub.rl2` at SHA-256 `1536453975f1b9f93b9462e23b38b93d8006f51db9139d026e930b6e37a57076`. The headed pilot also rendered 120 frames. Each backend moved from failed entry to entry **and** live survival. The controlled trigger calls and lighting captures are separate experiments. The evidence records archive, descriptor, owner HOG, ordinal, member, executable and receipt hashes. [Experiment evidence](../XL_compat/evidence/format30-hub-light-20261129.json)

## What the hub needs

The October format 30 hub and the supported local format 27 hub share their descriptor and differ in both HOG and level bytes. All 439 room function/property pairs match by slot. They include nine boost rooms and 295 skyboxes. The publisher game read skybox 154 as function 10, mask 60 and ambient bytes `[0,255,255,255]`. Its combined properties are blocked, no damage, outdoors and light fog. Of the 55 wall records, only the cloak byte differed at 13 slots. The 17 sound objects match by name and slot. Format 27 omits the interval field. Every format 30 interval is the fixed selector `[0,150,50]`.

All nine wall actions match by slot, flags, time, value and targets. Slots 0, 3 and 5 are exits with fixed-point values 2, 11 and 29. Slots 1, 2 and 4 are speed boosts with value 10 targeting sides (55,2), (76,2) and (97,2). Those three sides are also the reactor targets. Each of slots 6, 7 and 8 closes sides (44,0), (65,0) and (86,0).

The publisher game operated the actual switches on the loaded October level. The room 49 boost changed pilot velocity from rest to approximately (-230, 0, -398.37). The other two boosts pointed along (-230, 0, 398.37) and (460, 0, 0). The room 50 close switch changed target walls 38, 50 and 47 from types (4,4,5) to (5,5,5). Redux reproduced the first boost direction and magnitude, and the same close-wall transition. The runtime retains validation of same-owner HAM, HXM, VHAM, external model and sound resources. It loaded 78 robot definitions and 178 models. The scoped CTest runs passed layout, inspection and lighting contracts, including the mask and negative boost/reactor target cases.

## Android import

The ordinary launcher rejected the complete 4,821-file Pumo mission ZIP at its 4,096-entry limit. The hub import kept the original descriptor, complete HOG, mission-wide resources and all ordinal 1 overrides. It omitted later-level override directories. All 2,266 file digests in that ZIP match the publisher manifest. Its first import reached the starting-level menu, where the scenario expected the difficulty menu too early.

The corrected scenario selected ordinal 1 in the ordinary menu and passed 27 of 27 steps in 24.861 seconds. The in-game receipt identifies Temporal Hub, Hotshot 2, a live player and `mod/pmines-hub-publisher.zip` as the owner. Seven distinct owned ambient WAVs were loaded. At the sampled instant, 15 voices were active and there were zero unavailable ambient requests. This qualifies the scoped hub import. The complete mission package still exceeds the importer limit.

A separate Android run repeated the ordinary import and launch, then used controlled trigger activation. The game registered boost 1 at speed 10 and close-wall switch 6. Walls 38, 50 and 47 ended at type 5. This feature receipt passed all 34 steps in 24.269 seconds and is outside the idle counts.

## Bot Test lighting

The October original has 151 full-white ambient rooms and 59 robots. The existing control sets the intensity byte to zero in every room and survives 120 updates on both backends. Range Test 1 and Textures Test retain their own passing receipts. Textures Test also advertises a member named `bottest.rl2` with different bytes. [Control receipts](../XL_compat/evidence/format30-witness-20261128.json)

On private copies of both the original and zero-intensity control, the player start was moved to the same viewpoint. The publisher rendered 15 presentations with the simulation held at zero completed updates. Redux rendered before its first simulation step. In room 73, robot 3 was at (80,80,0) and the camera was at (80,80,-15). The mean RGB on its orange panel moved from (50.94,32.33,8.59) to (169.26,107.54,28.58) in the publisher game. Redux gave (7.76,4.36,0.75) at both intensities.

The second view placed robot 0 at (160,120,200) and the camera at (160,120,185) in room 120. Behind it, side 4 uses texture 206 with four zero authored corner lights. The publisher robot model-light return was zero for both endpoints. Redux supplied the same CPU scalar, 6,511/65,536, in both cases. The measured pixels changed later in the publisher's rendering path. All image regions, clock records, content digests and private placement identities are in the evidence.

The two additional controls change only room 120 in the zero-intensity camera copy. The green and quarter-white rows have neutral neighboring rooms. Each cell gives mean RGB at the matched upper panel or clear backdrop. The publisher measurements were stable at presentations 3, 6, 10 and 15.

| Authored room light | Publisher robot     | Redux robot      | Publisher wall         | Redux wall       |
| ------------------- | ------------------- | ---------------- | ---------------------- | ---------------- |
| Zero                | 20.98, 16.49, 10.66 | 5.63, 4.63, 3.40 | 0, 0, 0                | 0, 0, 0          |
| 25% white           | 20.98, 16.49, 10.66 | 5.63, 4.63, 3.40 | 39.71, 40.16, 39.94    | 8.38, 8.38, 8.38 |
| 100% white          | 69.08, 54.53, 35.60 | 5.63, 4.63, 3.40 | 158.61, 160.33, 159.46 | 8.38, 8.38, 8.38 |
| 100% green          | 0, 54.53, 0         | 5.63, 4.63, 3.40 | 0, 160.33, 0           | 0, 8.38, 0       |

On this material the publisher's quarter-white robot response matched zero even as the wall reached quarter brightness. Full green suppressed the robot panel's red and blue channels. Redux's ordinary robot draw missed both the brightness and color changes. These observations apply to Bot Test's room 120 and this material.

A private white floor on ordinary robot faces changed the native robot patch while leaving the wall at (8.38,8.38,8.38). Applying a second floor after wall shading raised the wall to (154,154,154). The robot-only trial over-brightened the robot relative to the publisher and missed the colored response. These trials isolate two rendering paths. Bot Test remains outside production admission. Neither LOR owner received a gain.

## Other owners and independent investigations

- Both original Dan Wentz DFFusion descriptors still advertise an unavailable member. The November 28 logs and load receipts were read and rehashed for October, pinned and local DFFusion. Pinned and October Darkhorse opened `14f8bec7d08e83eddecd2c41389f9fea3c21076adb7305418d735545a50453db`. The local Darkhorse ZIP opened `fb80847ff9b3d299eb82397040a080b89f6e13f6192a426e278476a88347b065`. Both distinct Darkhorse editions survived on both backends.
- October and pinned FFYL retain 27 missing ordinals each. All 27 earlier paired receipts for the separately attributable `archival-FFYL.rar` reached 120 updates. Their own archive, descriptor, HOG and member hashes are recorded separately. [Archival flight evidence](../XL_compat/evidence/level-loading-followthrough-20261127.json)
- The backup LOR and LOR 2.0 owners each have 227 quarter-intensity rooms and 4,703 zero-intensity rooms. Keep their HOG, replacement tables, effects and trigger requirements independent. Tombz trigger 0 previously moved walls 41 and 42 from closed to opening. Its full animation and mid-animation save round trip remain open. After its successful Android launch, the route-metadata header check reported maximum 8 for version 30 and produced no route cache. Playground's two unavailable sound requests are `fire.wav` and `.wav`.
- Subspace remains deferred. Its 20,466 rooms exceed the 9,000-room limit. Its 81 robot and 81 equipment stations also exceed the shared signed-byte assignment range. Reopening it requires widening room storage and traversals, widening station identifiers end to end, and testing cross-limit references, producer assignment, save/restore and invalid targets before measuring entry.
- Midgard's deferred-draw depth observations, the 231 With Flying Colors static-light differences, LOR image orientation and the team-start controls retain their November 27 scope. Wolfpak and the three Pyrotechnica owners retain their distinct first-hit receipts. The publisher and Redux use different blast-center scaling and distance arithmetic. Neither path changed in this runtime.
- The restored-generator Cavern control crossed its isolated exit on update 19 and survived another 120 in Nexus. The uninterrupted boss-and-exit remains open. The best inside-chamber trial removed 424.69 of 2,625 shield units. [November 27 report](xl_level_loading_evening_20261127.md) | [Renderer, weapon and Cavern receipts](../XL_compat/evidence/level-loading-evening-experiments-20261127.json)

## Timing and hosted qualification

Kickoff was 00:38:48 Pacific. The first publisher switch receipt arrived 2.2 minutes later and the first paired desktop gain at 4.6 minutes. The production pair finished at 14.5 minutes and the successful Android launcher receipt at 17.9 minutes. These elapsed times overlap the lighting investigation.

At exactly one hour, the estimate per backend was one additional October entry and one additional live survivor. The estimates for pinned and local were zero additional entries and zero additional survivors. Both October outcomes had already been measured on the original hub.

Two initial hosted jobs stopped while fetching Ubuntu dependencies. The readiness runner lost its signed archive index connections, and the public build received HTTP 525 while fetching libflac-dev. Both were retried on the same commit. Neither failure produced a gameplay result.

Verification of #808's hosted jobs and downloaded artifacts finished 77.9 minutes after the PR opened, 106.7 minutes after kickoff. The eight workflows supplied 25 selected public job logs, 160 suite leaves, 113 trusted original-asset passes, 16 format witnesses and 3 modern original levels. Subzero and Warp lifecycle receipts verified the original inputs. All 4 navigation anchors passed. The original-asset host, suite and both replay artifacts were also checked on #807 before opening #808.

The native and headed replay reports each passed 34 executions, 7,654 frames and three negative controls. The native artifact did not run paired import. The headed required imported D1 flight passed 360 gameplay-state frames, 96 simulation RNG events and terminal-result comparison. The original unscoped comparison exited 1. Overall imported parity remains incomplete. Combat, door, loot and pickup are unqualified scenarios. Door lifecycle, secondary-release-first and secondary-mouse-first are excluded imports. Frame diagnostics, object states and world states are unqualified streams. The evidence records the selected job IDs and downloaded artifact digests for both PRs.

[Next kickoff](xl_hub_light_next_kickoff_20261129.md)
