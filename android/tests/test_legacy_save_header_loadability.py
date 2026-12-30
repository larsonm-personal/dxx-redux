#!/usr/bin/env python3
"""Guard legacy Save Explorer loadability against unvalidated headers."""

from pathlib import Path
import unittest

from native_source import function_body, require_order


SOURCE = Path(__file__).parents[1] / "app/src/main/cpp/shared/save_catalog.cpp"


class SaveHeaderTests(unittest.TestCase):
    def test_preview_checks_engine_version_and_scope(self):
        source = SOURCE.read_text(encoding="utf-8")
        require_order(
            self,
            function_body(source, "read_save"),
            "android_save_read_version(",
            "android_save_engine_version_supported(",
            "read_save_header_preview(",
        )
        slot = function_body(source, "save_explorer_slot_json")
        for guard in (
            "read_save(file, meta, games, &preview)",
            "!is_sentinel_callsign(file.pilot)",
            "const bool loadable = meta_valid ? !error : legacy_loadable",
            'legacy_loadable = !meta_valid && !error && file.scope == "single" && !file.coop',
        ):
            self.assertIn(guard, slot)


if __name__ == "__main__":
    unittest.main()
