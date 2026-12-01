# Follow a remote switch firing position

When an existing shoot-switch approach is unreachable, use the live advice's marked firing room and position if native collision checks can certify the standing pose and shot against the authored wall. Preserve the original trigger, side and linked target. Reuse the pilot's route search and choose cover on that approach. Require a matching ordinary shot and native wall effect.

Compare the original levels against the guided verifier parent. Sphere ordinal 3 advertises switch 4 on 1419:0 and a firing stance in room 1413. The default exit request follows that position and clears the linked lock on 409:4 at frame 1727. The separate progression request leaves the switch unchanged.

The `konflict-2` case is Kryllidian Krusade (XL) ordinal 2. It advertises switch 0 on 317:2 with a firing stance in room 253. Its linked lock clears at 1974. The pilot follows the next advised switch and makes its linked wall passable at 2432, then collects the advised blue key at 3802. Both pilots start from the descriptor's original member with authored equipment. [Exact owners and effects](../XL_compat/evidence/guidebot-remote-stance-flight-20261201.json)

Run the same manifest on the headless and windowed builds. For the passive comparison add `--zero` and use a fresh output directory. Preserve other qualifying objectives in the frozen comparison, including the guided Encounter at Farpoint controls run separately.

```text
python android/tests/xl_guidebot_flights.py --manifest android/XL_compat/evidence/guidebot-remote-stance-flight-20261201.json --assets <owner-root> --data <runtime-data> --engine <headless-executable> --output <new-directory> --observe-advice --seven-zip <7z-executable>
```
