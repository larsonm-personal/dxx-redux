#!/usr/bin/env python3

import pathlib
import re
import unittest

from native_source import function_body, require_order


REPO_ROOT = pathlib.Path(__file__).parents[2]
EXTRACT_DIR = REPO_ROOT / "android" / "app" / "src" / "main" / "cpp" / "extract"


class InnoCapabilityDocumentationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = (EXTRACT_DIR / "inno_reader.c").read_text(encoding="utf-8")
        cls.header = (EXTRACT_DIR / "inno_reader.h").read_text(encoding="utf-8")
        cls.docs = (EXTRACT_DIR / "INNO_READER_CAPABILITIES.md").read_text(encoding="utf-8")
        cls.docs = re.sub(r"[ \t]+", " ", cls.docs)

    def test_reader_files_link_the_capability_matrix(self):
        for text in (self.source, self.header):
            self.assertIn("INNO_READER_CAPABILITIES.md", text)
            self.assertIn("this is a single file AI-slop implementation", text)
            self.assertIn("the historical preamble above is preserved verbatim", text)

    def test_documented_version_gate_matches_the_parser(self):
        self.assertIn("version->major == 5", self.source)
        self.assertIn("version->minor >= 3", self.source)
        self.assertIn("version->minor <= 6", self.source)
        self.assertIn("version->patch <= 99", self.source)
        self.assertIsNone(re.search(r"#define\s+INNO_VER\s*\(", self.source))
        self.assertIn("5.3.0 through 5.6.99", self.docs)
        self.assertIn("5.3.8 MD5 and 5.3.9 SHA-1", self.docs)
        self.assertIn("5.5.7 and 5.6.2 Unicode", self.docs)
        self.assertIn("MD5 before 5.3.9 and SHA-1 from 5.3.9 onward", self.docs)

    def test_documented_data_methods_match_decoder_switches(self):
        implemented = ("STORED", "ZLIB", "LZMA1", "LZMA2")
        for method in implemented:
            self.assertIn(f"INNO_COMPRESS_{method}", self.header)
            self.assertIn(f"actual_method == INNO_COMPRESS_{method}", self.source)
        self.assertIn("BZip2 data chunks | Unsupported and rejected", self.docs)
        self.assertIn("BZip2 decompression not implemented", self.source)

    def test_encryption_and_callback_limitations_remain_explicit(self):
        self.assertIn("chunk_encrypted", self.header)
        self.assertIn("de->chunk_encrypted", self.source)
        self.assertIn("Encrypted chunks | Unsupported and rejected", self.docs)
        self.assertIn("nonzero return cancels extraction", self.docs)
        self.assertIn("A nonzero return cancels extraction", self.header)
        self.assertIn("after validation and before replacing the destination", self.docs)
        # The initial callback precedes the Galaxy size pass. Completion can still cancel publication.
        require_order(
            self,
            function_body(self.source, "inno_extract_file"),
            "progress(",
            "return DXX_EXTRACT_CANCELLED",
            "stream_gog_galaxy_file(",
            "open_temporary_output(",
            "fclose(out)",
            "progress(",
            "result = DXX_EXTRACT_CANCELLED",
            "commit_temporary_output(",
        )


if __name__ == "__main__":
    unittest.main()
