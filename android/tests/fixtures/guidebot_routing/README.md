# GuideBot normal-exit regression data

Use the same reviewed archive editions and levels on both sides of a routing
comparison. A complete route ends with an exit and has no uncalculated step.
An engine simulation is a separate check of whether the pilot can fly it.

## What counts

`exclusions.json` gives reasons and edition fingerprints. Each level is keyed
by the relative archive, target index, mission descriptor, signed level
number and member name. A missing exit or missing member needs evidence from
the original package. A failed flight or an incomplete route alone stays in
the score.

The runner checks the selected archive when present. Without that archive,
it can match a recorded metadata digest after normalizing CRLF to LF. A
different edition gets no exclusion from the old one. A read error stops
the lookup. The metadata regression still covers the whole mission.

Simulation records keep earlier outcomes under `excluded_levels` with an
`exclusion_reason`. Only `levels` contributes to status and counts. A mission
with only excluded levels has status `excluded`. A mission with no levels at
all still reports a failure. Readmitting a level requires a fresh simulation.

## Frozen comparison

The `provisional-21` data records 1,170 complete routes among 1,219 eligible
levels. The XL subset has 209 of 225 complete. A further 131 observations are
listed separately in `excluded.jsonl`. The [December survey](../../../XL_compat/evidence/guidebot-routing-survey-20261207.json)
covers the 49 remaining routes, seven completed controls and three reviewed
sealed exits. These numbers describe that capture only.

The checked-in simulation files cover a different set of missions. Some
packages have no checked-in metadata and some missing members have no row
to move. Compare identities within each dataset.

## Check the data

Run these from the repository root with Python 3 and PowerShell 7.

```powershell
python -B android/tests/test_nightly_regression_catalog.py
python -B android/tests/test_corpus_comparison.py
pwsh -NoProfile -File android/tests/test_guidebot_simulation_schema.ps1
pwsh -NoProfile -File android/tests/test_guidebot_simulation_runner.ps1
```

For a new capture, use the same `catalog-qualification-levelpack`,
`catalog-qualification-other` and `pumo` directories as the original run.
The recorded archive and staged Pumo paths must still resolve locally.
Pass a new directory to `--output` if the comparison should be saved.

```powershell
python -B android/helpers/guidebot_routing_catalog.py catalog $capture --baseline android/tests/fixtures/guidebot_routing/provisional-21
```

Review gains, losses, changed records and shorter partial routes together.
If an edition or a reviewed exclusion changes, rescore both captures with
the same inputs before claiming a gain.
