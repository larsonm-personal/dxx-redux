# Follow the advised Guided Missile launch room

The shortest projectile path can pick a firing room that leaves the pilot exposed. When live advice names a different reachable launch room, check that room with the existing ship clearance and projectile search. Use the protected approach only when that search supplies a physical projectile path. Keep the existing launch and flight plan as a fallback when the marked room fails verification.

Original Encounter at Farpoint ordinal 2 still verifies trigger 0 at frame 6477 and trigger 1 at 8097. It then follows the advertised launch in room 295 to operate trigger 2 at 511:2 and make its four linked walls flyable at 12593. The pilot earns another Guided Missile pack at 13277, then follows room 253 to operate trigger 3 at 510:2 and make its two linked walls flyable at 16383. It dies in room 325 at 17638 while pursuing trigger 4. [Exact owner and four switch effects](../XL_compat/evidence/guidebot-advised-guided-launch-20261201.json)

Run the same exact-owner manifest with the headless and windowed route targets. The four switch effects, final pilot and simulation RNG must agree. Use the same case and add `--zero` for the passive comparison.

```text
python android/tests/xl_guidebot_flights.py --manifest android/XL_compat/evidence/guidebot-advised-guided-launch-20261201.json --assets <owner-root> --data <runtime-data> --engine <headless-executable> --output <new-directory> --observe-advice --seconds 310
```
