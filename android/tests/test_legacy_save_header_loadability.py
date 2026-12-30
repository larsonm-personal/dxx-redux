#!/usr/bin/env python3
"""Guard legacy Save Explorer loadability against unvalidated headers."""

from pathlib import Path

from native_source import function_body


SOURCE = Path(__file__).parents[1] / "app/src/main/cpp/shared/save_catalog.cpp"


def main() -> None:
    text = function_body(SOURCE.read_text(encoding="utf-8"), "save_explorer_slot_json")
    required = (
        "have_preview = !meta_valid && read_save_header_preview(",
        "!is_sentinel_callsign(file.pilot)",
        "const bool loadable = !error || legacy_loadable",
        'legacy_loadable = !meta_valid && have_preview && file.scope == "single" && !file.coop',
        'have_preview ? meta_error : "legacy_save_header_invalid"',
    )
    missing = [fragment for fragment in required if fragment not in text]
    if missing:
        raise SystemExit(f"Legacy save header loadability guards missing: {missing}")
    print("Legacy save header loadability guards passed")


if __name__ == "__main__":
    main()
