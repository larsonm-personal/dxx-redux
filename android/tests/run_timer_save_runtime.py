#!/usr/bin/env python3
"""Run real ordinary-save timer boundaries using pinned public game data.

Seismic cases seed synthetic events on public levels, not retail weapon content.
The caller supplies the normal native runtime environment (SDL and libraries).
"""

import argparse
import json
from pathlib import Path
import subprocess


def has_memory_warning(log):
    markers = (b"Warning: MEM:", b"MEM_FREE_NULL", b"MEM_LEAKAGE")
    with log.open("rb") as stream:
        return any(marker in line for line in stream for marker in markers)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("d1-exe", "d2-exe", "d1-assets", "d2-assets", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    cases = [("d1", "cooldowns", False)]
    cases += [("d2", scenario, False) for scenario in ("pickup", "cooldowns", "seismic", "ambient", "seismic-level")]
    cases += [("d2", scenario, True) for scenario in ("pickup", "cooldowns")]
    results = []
    for game, scenario, imported in cases:
        name = ("imported-d1" if imported else game) + "-" + scenario
        directory = output / name
        directory.mkdir(exist_ok=True)
        executable = getattr(args, game + "_exe").resolve()
        assets = (args.d1_assets if game == "d1" or imported else args.d2_assets).resolve()
        command = [str(executable), "--timer-save-runtime", str(assets), scenario]
        if imported:
            command.append("--imported-d1")
        log_path = directory / "stdout.log"
        with log_path.open("w", encoding="utf-8") as log:
            try:
                result = subprocess.run(
                    command, cwd=directory, stdout=log, stderr=subprocess.STDOUT, timeout=180, check=False
                )
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 124
        warning = has_memory_warning(log_path)
        results.append({"case": name, "exit": code, "command": command, "memory_warning": warning})
        status = "FAIL (memory warning)" if warning else "FAIL" if code else "PASS"
        print(f"{name}: {status}", flush=True)
    (output / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    return int(any(result["exit"] != 0 or result["memory_warning"] for result in results))


if __name__ == "__main__":
    raise SystemExit(main())
