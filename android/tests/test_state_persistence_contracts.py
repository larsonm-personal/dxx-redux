import re
import unittest
from pathlib import Path

from native_source import function_body, require_order


ROOT = Path(__file__).resolve().parents[2]


class StatePersistenceContractsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.state = (ROOT / "android/app/src/main/cpp/shared/state_android_shared.c").read_text(encoding="utf-8")
        cls.coop = (ROOT / "android/app/src/main/cpp/shared/coop/coop_save.c").read_text(encoding="utf-8")
        cls.meta_actions = (ROOT / "android/app/src/main/cpp/shared/android_meta_actions.c").read_text(encoding="utf-8")

    def test_quick_save_and_load_use_synchronized_coop_protocol(self) -> None:
        save_start = self.meta_actions.index("static void android_coop_quick_save(void)")
        load_start = self.meta_actions.index("static void android_coop_quick_load(void)", save_start)
        handler_start = self.meta_actions.index("int android_handle_ingame_saveload_request(void)", load_start)
        save_body = self.meta_actions[save_start:load_start]
        load_body = self.meta_actions[load_start:handler_start]
        handler_body = self.meta_actions[
            handler_start : self.meta_actions.index("if (g_android_autosave_request_kind)", handler_start)
        ]

        self.assertLess(save_body.index("memset(desc"), save_body.index("multi_send_save_game"))
        self.assertLess(save_body.index("multi_send_save_game"), save_body.index("multi_save_game"))
        self.assertIn("ANDROID_SAVE_META_SLOT_QUICK, 1, 0", load_body)
        self.assertLess(load_body.index("multi_send_restore_game"), load_body.index("multi_restore_game"))
        self.assertIn("multi_coop_restore_transfer_pending()", load_body)
        self.assertIn("if (Game_mode & GM_MULTI_COOP)", handler_body)
        self.assertNotIn("Player_is_dead || (Game_mode & GM_MULTI)", handler_body)

    def test_save_stage_is_validated_and_transactionally_published(self) -> None:
        start = self.state.index("int state_android_save_to_path")
        body = self.state[start : self.state.index("static int state_android_save_to_slot_internal", start)]
        save = body.index("state_save_all_sub(staged_filename")
        validate = body.index("state_android_validate_save_path(staged_filename")
        publish = body.index("state_android_publish_single_file(staged_filename")
        self.assertLess(save, validate)
        self.assertLess(validate, publish)
        self.assertIn("PHYSFS_delete(staged_filename)", body)
        self.assertLess(publish, body.index("state_android_write_last_save_set"))

        require_order(
            self,
            function_body(self.state, "state_android_publish_single_file"),
            "PHYSFSX_rename(filename, backup)",
            "PHYSFSX_rename(temporary, filename)",
            "PHYSFSX_rename(backup, filename)",
            "PHYSFS_delete(backup)",
        )

    def test_paired_and_coop_saves_publish_in_commit_order(self) -> None:
        for game in ("d1", "d2"):
            source = (ROOT / game / "main/state.c").read_text(encoding="utf-8")
            start = source.index("int state_save_all(")
            body = source[start : source.index("int state_save_all_sub(", start)]
            self.assertIn("state_android_save_to_path(filename, desc", body)
            self.assertIn("ANDROID_SAVE_META_KIND_MANUAL", body)

        require_order(
            self, function_body(self.coop, "coop_autosave"), "state_checkpoint_drain()", "coop_save_rotating_slot"
        )
        require_order(
            self,
            function_body(self.coop, "coop_save_rotating_slot"),
            "coop_capture_autosave_history",
            "COOP_AUTOSAVE_CALLSIGN",
            "state_android_save_to_path",
            "state_game_id = saved_id",
            "memcpy(Players[Player_num].callsign, callsign",
            "if (!accepted)",
            "return 0;",
            "++coop_autosave_next_slot",
            "state_checkpoint_publish_attachments",
        )

    def test_progress_is_saved_only_after_an_ordinary_level_advance(self) -> None:
        for target, transition in (
            ("d1/main/gameseq.c", "AdvanceLevel"),
            ("d2/main/gameseq.c", "AdvanceLevel"),
            ("d2/main/d1_in_d2/d1_in_d2_levels.c", "advance_native_level"),
        ):
            with self.subTest(target=target):
                source = (ROOT / target).read_text(encoding="utf-8")
                self.assertEqual(source.count("coop_save_level_progress("), 1)
                require_order(
                    self,
                    function_body(source, transition),
                    "multi_endlevel(",
                    "completed_level = Current_level_num",
                    "StartNewLevel(",
                    "coop_save_level_progress(completed_level)",
                )

    def test_coop_inventory_validates_before_mutation(self) -> None:
        progress = function_body(self.coop, "coop_save_level_progress")
        require_order(
            self,
            progress,
            "coop_snapshot_playing_players",
            "coop_progress_inventory_checksum",
            "rewind_file_close",
            "coop_publish_progress",
        )
        writer = (ROOT / "android/app/src/main/cpp/shared/coop/coop_save_history.cpp").read_text(encoding="utf-8")
        self.assertIn("checkpoint_file_publish_pair", function_body(writer, "coop_publish_progress"))
        loader = self.coop.index("int coop_load_progress_inventory")
        body = self.coop[loader : self.coop.index("void coop_save_level_progress", loader)]
        apply = body.index("coop_apply_record_to_player")
        self.assertLess(body.index("PHYSFS_fileLength(fp) != expected_length"), apply)
        self.assertLess(body.index("coop_progress_inventory_checksum(records"), apply)
        self.assertIn("if (host_record >= 0)", body)
        self.assertIn("if (host_record < 0", body)
        self.assertIn("strncasecmp(records[i].callsign, records[j].callsign", body)

    def test_coop_restore_reapplies_player_spew_no_expire_policy(self) -> None:
        start = self.coop.index("int coop_restore_player_spew_lifetimes(void)")
        body = self.coop[start : self.coop.index("\n}\n", start) + 3]
        for token in (
            "Game_mode & GM_MULTI_COOP",
            "Netgame.PlayerSpewNoExpire",
            "obj->type != OBJ_POWERUP",
            "obj->flags & OF_PLAYER_DROPPED",
            "obj->lifeleft == IMMORTAL_TIME",
            "obj->lifeleft = IMMORTAL_TIME",
        ):
            self.assertIn(token, body)

        for game in ("d1", "d2"):
            source = (ROOT / game / "main/state.c").read_text(encoding="utf-8")
            metadata = source.index("if (have_coop_meta)")
            restore = source.index("coop_restore_player_spew_lifetimes()", metadata)
            missing_metadata = source.index("else if (Game_mode & GM_MULTI_COOP)", metadata)
            self.assertLess(metadata, restore)
            self.assertLess(restore, missing_metadata)

    def test_d1_translation_accepts_only_its_decoded_layout(self) -> None:
        source = (ROOT / "d2/main/d1_in_d2/d1_save_translate.c").read_text(encoding="utf-8")
        self.assertEqual("15", re.search(r"#define D1_SAVE_COMPATIBLE_VERSION\s+(\S+)", source).group(1))
        self.assertIn("version < D1_SAVE_COMPATIBLE_VERSION || version > D1_SAVE_VERSION", source)
        for token in (
            "obj->ctype.ai_info.danger_laser_num = -1",
            "d1_save_translate_validate_object(obj, object_count)",
            "d1_save_translate_rebuild_checkpoint_object_links",
        ):
            self.assertIn(token, source)
        self.assertGreaterEqual(source.count("d1_save_translate_validate_checkpoint_object_links("), 2)

    def test_gamepad_config_decodes_before_publication(self) -> None:
        source = (ROOT / "android/app/src/main/cpp/android_gamepad_config.cpp").read_text(encoding="utf-8")
        start = source.index("static bool load_config_into_playercfg")
        body = source[start : source.index("static void apply_android_virtual_axis_defaults", start)]
        parse = body.index("cfg = json::parse")
        validate = body.index('cfg["thresholds"][axis_map[i].name]')
        publish = body.index("PlayerCfg = staged")
        self.assertLess(parse, validate)
        self.assertLess(validate, publish)
        self.assertLess(publish, body.index("android_axis_mailbox_set_button_deadzone", publish))
        self.assertIn("cfg[joy_key], staged.KeySettings[1], layout->joystick_size", body)
        self.assertIn("cfg[keyboard_key], staged.KeySettings[0], layout->settings_size", body)
        for game in ("d1", "d2"):
            self.assertIn(f"key_settings_keyboard_{game}", body)
            self.assertIn(f"key_settings_joystick_{game}", body)

    def test_rewind_session_owns_full_mission_identity(self) -> None:
        source = (ROOT / "android/app/src/main/cpp/shared/android_rewind.c").read_text(encoding="utf-8")
        for token in (
            "char *mission;",
            "strlen(Current_mission_filename) + 1",
            "memcpy(mission, Current_mission_filename, mission_bytes)",
            "free(g_android_rewind_session.mission)",
            "g_android_rewind_session.mission = NULL",
        ):
            self.assertIn(token, source)
        self.assertNotIn("ANDROID_REWIND_MISSION_LEN", source)

    def test_resume_metadata_identity_precedes_publication(self) -> None:
        source = (ROOT / "android/app/src/main/cpp/shared/save_catalog.cpp").read_text(encoding="utf-8")
        identity = function_body(source, "save_metadata_path_identity_error")
        require_order(
            self,
            function_body(source, "load_error"),
            "save_metadata_path_identity_error(file, meta)",
            "file.coop != coop",
            "is_sentinel_callsign",
        )
        require_order(
            self,
            function_body(source, "read_candidate"),
            "file.coop != coop",
            "read_save(file, meta, games)",
            "status.metadata_error || status.header_error",
            "load_error(file, meta, coop)",
            "return {};",
            "return candidate;",
        )
        for reason in (
            "metadata_game_path_mismatch",
            "metadata_scope_extension_mismatch",
            "metadata_save_kind_slot_mismatch",
            "metadata_pilot_path_mismatch",
            "metadata_mission_path_mismatch",
        ):
            self.assertIn(reason, identity)
        require_order(
            self,
            function_body(source, "save_explorer_slot_json"),
            "read_save(file, meta, games, &preview)",
            "status.header_error",
            "load_error(file, meta, false)",
            "const bool loadable = meta_valid ? !error : legacy_loadable",
            'out["loadable"] = loadable',
            'out["orphan_reason"]',
        )

    def test_single_player_restore_rejects_coop_save_before_header_parse(self) -> None:
        for game in ("d1", "d2"):
            source = (ROOT / f"{game}/main/state.c").read_text(encoding="utf-8")
            restore = source.index("int state_restore_all_sub")
            reject = source.index("state_android_save_filename_is_coop(filename)", restore)
            open_save = source.index("PHYSFSX_openReadBuffered(filename)", restore)
            self.assertLess(reject, open_save)
            self.assertIn("This is a co-op save.", source[reject:open_save])
            self.assertIn("It cannot be loaded as\\na single-player game.", source[reject:open_save])
            self.assertNotIn("Host LAN Game", source[reject:open_save])


if __name__ == "__main__":
    unittest.main()
