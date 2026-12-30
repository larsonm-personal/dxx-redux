import unittest
from pathlib import Path

from native_source import function_body, require_order


REPO_ROOT = Path(__file__).resolve().parents[2]
SOURCE_PATH = REPO_ROOT / "android/app/src/main/cpp/shared/midi_preview.c"


class MidiPreviewSynchronizationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.source = SOURCE_PATH.read_text(encoding="utf-8")
        cls.output = (SOURCE_PATH.parent / "preview_output.c").read_text(encoding="utf-8")

    def test_render_publishes_the_last_block_before_stopping(self) -> None:
        body = function_body(self.source, "render_midi_frames")
        require_order(
            self,
            body,
            "midi_seek_timeline_render",
            "preview_output_publish(&s_output, out, rendered, rendered < frames)",
        )
        self.assertNotIn("PREVIEW_STOPPED", body)
        self.assertNotIn("preview_output_stop", body)
        self.assertIn("preview_output_draining(", function_body(self.source, "render_thread_func"))

    def test_seek_queues_without_waiting_for_render_or_synth(self) -> None:
        body = function_body(self.source, "midi_preview_seek")
        require_order(
            self,
            body,
            "pthread_mutex_lock(&s_output.control_mutex)",
            "target_ms = (int)",
            "__atomic_store_n(&s_output.seek_target_ms, target_ms",
            "pthread_mutex_unlock(&s_output.control_mutex)",
        )
        self.assertNotIn("preview_output_seek(", body)
        self.assertNotIn("approximate_seek(", body)
        self.assertNotIn("midi_seek_timeline_reconstruct", body)

    def test_state_snapshot_uses_played_frames_and_never_blocks(self) -> None:
        body = function_body(self.source, "midi_preview_get_state")
        require_order(
            self,
            body,
            "preview_output_state(",
            "__atomic_load_n(&s_duration_ms",
            "__atomic_load_n(&s_output.seek_target_ms",
            "preview_output_position_ms(",
        )
        self.assertNotIn("pthread_mutex_lock", body)

    def test_pause_and_resume_do_not_wait_for_rendering(self) -> None:
        for name in ("midi_preview_pause", "midi_preview_resume"):
            body = function_body(self.source, name)
            self.assertIn("preview_output_set_paused(&s_output", body)
            self.assertEqual(1, body.count("pthread_mutex_lock("))
        pause = function_body(self.output, "preview_output_set_paused")
        self.assertIn("__atomic_compare_exchange_n", pause)
        self.assertNotIn("pthread_mutex_lock", pause)

    def test_render_thread_applies_latest_queued_seek(self) -> None:
        require_order(
            self,
            function_body(self.source, "render_thread_func"),
            "__atomic_load_n(&s_output.seek_target_ms",
            "approximate_seek(target_ms)",
            "__atomic_compare_exchange_n(&s_output.seek_target_ms",
            "render_midi_frames(buf, CHUNK)",
        )

    def test_approximate_seek_replays_events_without_rendering_pcm(self) -> None:
        body = function_body(self.source, "approximate_seek")
        require_order(
            self,
            body,
            "music_synth_reset(s_tsf)",
            "while (message && message->time <= (unsigned int) target_ms)",
            "case TML_NOTE_ON",
            "case TML_NOTE_OFF",
            "case TML_PROGRAM_CHANGE",
            "case TML_CONTROL_CHANGE",
            "case TML_PITCH_BEND",
            "music_synth_channel_note_on(s_tsf",
            "reset_midi_timeline()",
            "s_timeline.event = message",
            "s_timeline.frame = midi_seek_timeline_frame_for_ms",
            "preview_output_seek(&s_output,",
        )
        self.assertNotIn("tsf_render", body)
        self.assertNotIn("midi_seek_timeline_reconstruct", body)

    def test_renderer_is_joined_before_releasing_the_synth_and_events(self) -> None:
        require_order(
            self, function_body(self.source, "midi_preview_init"), "midi_preview_stop_internal()", "music_synth_close"
        )
        require_order(
            self, function_body(self.source, "midi_preview_stop_internal"), "preview_output_stop", "tml_free(s_midi)"
        )
        require_order(
            self, function_body(self.output, "preview_output_stop"), "mark_stopped", "pthread_join", "destroy_device"
        )

    def test_init_failure_releases_parsed_events(self) -> None:
        body = function_body(self.source, "midi_preview_start")
        require_order(self, body, "if (!preview_output_start(", "midi_preview_stop_internal()", "return 0", "return 1")
        self.assertEqual(1, body.count("tml_load_memory("))
        require_order(
            self, body, "tml_load_memory(", "d_free(midi_data)", "if (!s_midi)", "midi_message_duration_ms(s_midi)"
        )

    def test_all_ui_controls_serialize_with_lifecycle_changes(self) -> None:
        for name in (
            "midi_preview_init",
            "midi_preview_start",
            "midi_preview_stop",
            "midi_preview_pause",
            "midi_preview_resume",
            "midi_preview_seek",
        ):
            body = function_body(self.source, name)
            self.assertIn("pthread_mutex_lock(&s_output.control_mutex)", body)
            self.assertIn("pthread_mutex_unlock(&s_output.control_mutex)", body)


if __name__ == "__main__":
    unittest.main()
