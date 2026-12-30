"""Epoch source contracts and exact Android save-callsign reader execution.

These inspect production wiring. They do not claim runtime coverage of Android
rewind, input-demo replay, or the D2 secret-return transition.
"""

import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
SHARED = ROOT / "android/app/src/main/cpp/shared"


class SaveEpochContractTest(unittest.TestCase):
    def test_exact_android_callsign_readers_enforce_versions_and_epoch_headers(self):
        compiler = shutil.which("cc")
        self.assertIsNotNone(compiler, "cc is required for the exact-source callsign reader fixture")
        temp_root = ROOT / "android/temp"
        temp_root.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="save-callsign-", dir=temp_root) as temporary:
            work = Path(temporary)
            for game in ("d1", "d2"):
                with self.subTest(game=game):
                    source = (ROOT / game / "main/state.c").read_text(encoding="utf-8")
                    player = (ROOT / game / "main/player.h").read_text(encoding="utf-8")
                    weapon = (ROOT / game / "main/weapon.h").read_text(encoding="utf-8")
                    names = (
                        "STATE_COMPATIBLE_VERSION",
                        "THUMBNAIL_W",
                        "THUMBNAIL_H",
                        "THUMBNAIL_PALETTE_BYTES",
                        "THUMBNAIL_RGB_BYTES",
                        "STATE_THUMBNAIL_PALETTE_VERSION",
                        "STATE_THUMBNAIL_RGB_VERSION",
                        "DESC_LENGTH",
                        "CALLSIGN_LEN",
                        "MAX_PRIMARY_WEAPONS",
                        "MAX_SECONDARY_WEAPONS",
                    )
                    definitions = "\n".join(
                        re.search(r"^#define\s+" + name + r"\b[^\n]*", source + player + weapon, re.M).group(0)
                        for name in names
                    )
                    start = player.index("typedef struct player_rw {")
                    record = player[start : player.index("} __pack__ player_rw;", start) + len("} __pack__ player_rw;")]
                    start = source.index("static int state_thumbnail_has_palette(")
                    thumbnail = source[start : source.index("static grs_bitmap *state_read_thumbnail", start)]
                    start = source.index("int state_get_save_file_callsign(")
                    reader = source[start : source.index("\n}\n", start) + 3]
                    prefix = definitions + "\n" + record + '\n#include "save_epoch_runtime.h"\n' + thumbnail
                    prefix += "\n" + re.search(r"^static const char dgss_id\[4\].*?;", source, re.M).group(0) + "\n"
                    header = work / "save_callsign_reader_under_test.h"
                    binary = work / game

                    def compile_reader(body):
                        header.write_text(prefix + body, encoding="utf-8")
                        result = subprocess.run(
                            [
                                compiler,
                                "-std=c99",
                                "-Wall",
                                "-Wextra",
                                "-Werror",
                                "-I",
                                str(work),
                                "-I",
                                str(SHARED),
                                str(ROOT / "android/tests/save_callsign_reader_fixture.c"),
                                "-o",
                                str(binary),
                            ],
                            capture_output=True,
                            text=True,
                            env={**os.environ, "TMPDIR": str(work)},
                            timeout=20,
                        )
                        self.assertEqual(result.returncode, 0, result.stderr)

                    compile_reader(reader)
                    size = int(subprocess.check_output([str(binary), "--player-size"], text=True))
                    compatible = int(re.search(r"#define\s+STATE_COMPATIBLE_VERSION\s+(\d+)", source).group(1))
                    version = int(
                        re.search(
                            r"#define SAVE_EPOCH_" + game.upper() + r"_VERSION (\d+)",
                            (SHARED / "save_epoch_format.h").read_text(),
                        ).group(1)
                    )
                    rgb_version = int(re.search(r"#define\s+STATE_THUMBNAIL_RGB_VERSION\s+(\d+)", source).group(1))
                    palette_version = int(
                        re.search(r"#define\s+STATE_THUMBNAIL_PALETTE_VERSION\s+(\d+)", source).group(1)
                    )
                    format_source = (SHARED / "android_save_format.h").read_text(encoding="utf-8")
                    supported_names = (
                        ("ANDROID_D1_SAVE_VERSION",)
                        if game == "d1"
                        else ("ANDROID_D2_SAVE_VERSION", "ANDROID_D1_IN_D2_SAVE_VERSION")
                    )
                    supported_versions = tuple(
                        int(re.search(r"#define\s+" + name + r"\s+(\d+)", format_source).group(1))
                        for name in supported_names
                    )
                    maximum = ((1 << 63) - 1) // 128

                    def fixture(saved_version, epoch, endian="<", pathname=False):
                        thumbnail_size = (
                            15000
                            if saved_version >= rgb_version
                            else 5000 + (768 if saved_version >= palette_version else 0)
                        )
                        mission = b"\0" * 8 + b"\1" + b"mission\0".ljust(128, b"\0") if pathname else b"\0" * 9
                        data = b"DGSS" + struct.pack(endian + "I", saved_version) + b"\0" * (20 + thumbnail_size)
                        data += struct.pack(endian + "I", 0) + mission + struct.pack(endian + "iii", 1, 2, 0)
                        offset = len(data)
                        if saved_version >= version:
                            data += struct.pack(endian + "II", epoch & 0xFFFFFFFF, epoch >> 32)
                        return data + b"player\0".ljust(size, b"\0"), offset

                    def check(data, expected="player", success=True):
                        path = work / "fixture.sav"
                        path.write_bytes(data)
                        result = subprocess.run([str(binary), str(path), expected], capture_output=True, timeout=5)
                        if success:
                            self.assertEqual(result.returncode, 0, result.stderr.decode(errors="replace"))
                        else:
                            self.assertEqual(
                                result.returncode, 5, "pre-fix reader must reproduce the callsign mismatch"
                            )

                    for endian in ("<", ">"):
                        for pathname in (False, True):
                            # Current Android saves deliberately reject obsolete layouts,
                            # including the formerly accepted pre-epoch save headers.
                            for legacy in sorted(set((compatible, version - 1, version)) - set(supported_versions)):
                                check(fixture(legacy, 0, endian, pathname)[0], "--reject")
                            for supported in supported_versions:
                                for epoch in (0, 0xB5, (1 << 40) + 0x47, maximum):
                                    check(fixture(supported, epoch, endian, pathname)[0])
                        check(fixture(max(supported_versions) + 1, 0, endian)[0], "--reject")
                        for supported in supported_versions:
                            valid, offset = fixture(supported, 0xB5, endian)
                            for length in range(8):
                                check(valid[: offset + length], "--reject")
                            for invalid in (maximum + 1, (1 << 64) - 1):
                                check(fixture(supported, invalid, endian)[0], "--reject")
                            check(valid[:-1], "--reject")

                    # Removing only the nested epoch advance recreates the pre-fix
                    # offset bug without weakening production version validation.
                    epoch_block = (
                        r"\tif \(version >= SAVE_EPOCH_" + game.upper() + r"_VERSION\) \{\n\t\tfix64 saved_epoch;\n"
                        r"\t\tif \(!save_epoch_read\(fp, swap, &saved_epoch\)\) \{\n"
                        r"\t\t\tPHYSFS_close\(fp\);\n\t\t\treturn 0;\n\t\t}\n\t}\n"
                    )
                    old_reader, removed = re.subn(epoch_block, "", reader, count=1)
                    self.assertEqual(removed, 1, "must mutate exactly the production epoch-read block")
                    compile_reader(old_reader)
                    for supported in supported_versions:
                        check(fixture(supported, 0xB5)[0], success=False)
                    check(fixture(version - 1, 0)[0], "--reject")

    def test_new_versions_are_explicit(self):
        source = (SHARED / "save_epoch_format.h").read_text(encoding="utf-8")
        self.assertRegex(source, r"#define\s+SAVE_EPOCH_D1_VERSION\s+23\b")
        self.assertRegex(source, r"#define\s+SAVE_EPOCH_D2_VERSION\s+47\b")
        self.assertRegex(source, r"#define\s+SAVE_EPOCH_DISK_BYTES\s+8\b")
        self.assertIn("INT64_MAX / 128", source)
        self.assertIn("epoch >= 0 && epoch <= SAVE_EPOCH_MAX", source)

    def test_reader_checks_both_words_before_publishing(self):
        source = (SHARED / "save_epoch_runtime.h").read_text(encoding="utf-8")
        reader = source[source.index("static inline int save_epoch_read") :]
        self.assertIn("PHYSFS_read(fp, words, sizeof(words), 1) != 1", reader)
        self.assertIn("words[0] = SWAPINT(words[0])", reader)
        self.assertIn("words[1] = SWAPINT(words[1])", reader)
        self.assertLess(reader.index("value > SAVE_EPOCH_MAX"), reader.index("*epoch ="))
        self.assertNotIn("GameTime64 =", reader)

    def test_android_save_callsign_reader_consumes_epoch_before_player(self):
        for game in ("d1", "d2"):
            with self.subTest(game=game):
                source = (ROOT / game / "main/state.c").read_text(encoding="utf-8")
                reader = source[source.index("int state_get_save_file_callsign(") :]
                guard = "version >= SAVE_EPOCH_" + game.upper() + "_VERSION"
                self.assertRegex(
                    reader,
                    r"if \(" + guard + r"\) \{\s*fix64 saved_epoch;\s*"
                    r"if \(!save_epoch_read\(fp, swap, &saved_epoch\)\) \{\s*"
                    r"PHYSFS_close\(fp\);\s*return 0;\s*\}\s*\}",
                )
                self.assertLess(reader.index("PHYSFSX_readSXE32(fp, swap)"), reader.index(guard))
                self.assertLess(reader.index(guard), reader.index("PHYSFS_read(fp, &pl_rw"))
                self.assertLess(reader.index("PHYSFS_read(fp, &pl_rw"), reader.index("strncpy(callsign"))
                self.assertNotIn("GameTime64 =", reader)

    def test_rewind_replay_then_saved_epoch_precedence(self):
        for game in ("d1", "d2"):
            with self.subTest(game=game):
                source = (ROOT / game / "main/state.c").read_text(encoding="utf-8")
                start = source.index("//Restore GameTime")
                end = source.index("// Start new game", start)
                selection = source[start:end]
                self.assertLess(selection.index("!save_epoch_read"), selection.index("GameTime64 ="))
                self.assertLess(
                    selection.index("android_rewind_restore_game_time64_active()"),
                    selection.index("input_demo_replay_has_checkpoint()"),
                )
                self.assertRegex(selection, r"android_rewind_restore_game_time64\(\);\s*else\s*\{")
                self.assertRegex(
                    selection,
                    r"GameTime64 = \(fix64\)tmptime32;\s*"
                    r"if \(input_demo_replay_has_checkpoint\(\)\)\s*"
                    r"GameTime64 \+= input_demo_replay_checkpoint_start_gt\(\);\s*else if",
                )
                self.assertIn("GameTime64 = saved_epoch", selection)
                expected_guard = f"version >= SAVE_EPOCH_{game.upper()}_VERSION"
                self.assertIn("else if (" + expected_guard + ")", selection)
                if game == "d2":
                    self.assertRegex(selection, r"if \(!secret_restore\)\s*GameTime64 = saved_epoch;")
                    self.assertIn(
                        "else if (!xl_secret_restore_clock(current_level, saved_epoch, &GameTime64))", selection
                    )
                # The header must reject before the restore marks the world replaced
                self.assertLess(selection.index("!save_epoch_read"), selection.index("*world_changed = 1"))

    def test_native_and_translated_boss_active_zero_collision_is_preserved(self):
        for game in ("d1", "d2"):
            with self.subTest(game=game):
                source = (ROOT / game / "main/ai.c").read_text(encoding="utf-8")
                epoch = r"GameTime64 \+ \(fix64\)tmptime32" if game == "d1" else r"state->epoch \+ tmptime32"
                self.assertRegex(
                    source,
                    r"Boss_dying_start_time = tmptime32 \? " + epoch + r" : 0;\s*"
                    r"if \(tmptime32 && !Boss_dying_start_time\)\s*Boss_dying_start_time = -1;",
                )
                if game == "d2":
                    # Candidate decoding captures the incoming epoch; publication
                    # must reject a changed live epoch before writing boss state
                    prepare = source[
                        source.index("ai_restore_candidate *ai_prepare_restore(") : source.index(
                            "int ai_apply_restore("
                        )
                    ]
                    apply = source[source.index("int ai_apply_restore(") :]
                    self.assertIn("state->epoch = epoch;", prepare)
                    self.assertRegex(apply, r"state->epoch != GameTime64\)\s*return 0;")
                    self.assertLess(apply.index("state->epoch != GameTime64"), apply.index("Boss_dying_start_time ="))
        translated = (ROOT / "d2/main/d1_in_d2/d1_save_translate.c").read_text(encoding="utf-8")
        self.assertRegex(
            translated,
            r"state->boss_dying_start_time = time_delta \? GameTime64 \+ \(fix64\) time_delta : 0;\s*"
            r"if \(time_delta && !state->boss_dying_start_time\)\s*state->boss_dying_start_time = -1;",
        )

    def test_writers_keep_zero_legacy_clock_before_authoritative_epoch(self):
        for game in ("d1", "d2"):
            with self.subTest(game=game):
                source = (ROOT / game / "main/state.c").read_text(encoding="utf-8")
                start = source.rfind("//Save GameTime", 0, source.index("!save_epoch_write(fp, GameTime64)"))
                end = source.index("//Save player info", start)
                header = source[start:end]
                self.assertRegex(
                    header,
                    r"tmptime32 = 0;\s*"
                    r"PHYSFS_write\(fp, &tmptime32, sizeof\(fix\), 1\);\s*"
                    r"if \(!save_epoch_write\(fp, GameTime64\)\)",
                )


if __name__ == "__main__":
    unittest.main()
