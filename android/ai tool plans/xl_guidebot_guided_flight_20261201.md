# Verify guided switch advice with ordinary flight input

Use the current live exit selector to select a native switch before steering. If its step requires a guided missile, preserve the authored trigger and source face. Search for reachable authored ammunition when the pilot carries none. Replan the projectile route from the live world after pickup. Use the existing radius-checked guided route search and native control input for weapon selection, launch and steering.

Use both wall links and the operating missile receipt to verify the result. Keep classic trigger handling within the existing native projectile collision path. Preserve XL attribution through the native trigger state. A missed shot, stale projectile, passive pilot or unchanged target wall supplies no positive result.

Use original Encounter at Farpoint level 2 as the first transfer. Its stock advice names switch 0 at room 497, side 0. On the original start the pilot earns four Guided Missiles in room 512. The missile hits at 6415 and both linked walls become passable at 6477. The next live exit request selects trigger 1 at 489:0. The next missile hits at 8034 and all four linked walls become passable at 8097. The pilot dies on its way to trigger 2 at 9889. Compare both verified effects against equal input from the native earned save, passive input and the prior 40 frozen receipts. Keep Watery's isolated checkpoint evidence separate from its unsupported live follow-up. [Expected native effects](../XL_compat/evidence/guidebot-guided-switch-flight-20261201.json)

Run the existing flight runner with the verified owner archive under `game_data/mission_files/EAF.zip` relative to the asset root. It exits unsuccessfully if the pinned guide and wall effects are absent. Repeat with the windowed executable, `--windowed` and `--wall-timeout 215`. Run a passive control with `--zero --seconds 45` and a fresh output path.

```text
python android/tests/xl_guidebot_flights.py --manifest android/XL_compat/evidence/guidebot-guided-switch-flight-20261201.json --assets <owner-root> --data <runtime-data> --engine <headless-executable> --output <new-directory> --observe-advice --seconds 170
```
