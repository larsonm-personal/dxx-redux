import threading
import unittest
from pathlib import Path

from native_source import function_body, require_order


REPO_ROOT = Path(__file__).resolve().parents[2]
SOURCE_PATH = REPO_ROOT / "android/app/src/main/cpp/shared/cd_preview.c"


class CdPreviewSynchronizationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.source = SOURCE_PATH.read_text(encoding="utf-8")
        cls.output = (SOURCE_PATH.parent / "preview_output.c").read_text(encoding="utf-8")

    def test_render_serializes_decoder_and_ring_publication(self) -> None:
        require_order(
            self,
            function_body(self.source, "render_thread_func"),
            "pthread_mutex_lock(&s_playback_mutex)",
            "render_cd_frames(buf, CHUNK, &source_finished)",
            "preview_output_publish(&s_output, buf, got, source_finished)",
            "pthread_mutex_unlock(&s_playback_mutex)",
        )

    def test_seek_replaces_decoder_ring_and_opensl_queue_atomically(self) -> None:
        require_order(
            self,
            function_body(self.source, "cd_preview_seek"),
            "pthread_mutex_lock(&s_output.control_mutex)",
            "pthread_mutex_lock(&s_playback_mutex)",
            "s_read_sector = target",
            "preview_output_seek(&s_output,",
            "pthread_mutex_unlock(&s_playback_mutex)",
            "pthread_mutex_unlock(&s_output.control_mutex)",
        )
        require_order(
            self,
            function_body(self.output, "preview_output_seek"),
            "pthread_mutex_lock(&output->queue_mutex)",
            "SL_PLAYSTATE_PAUSED",
            "->Clear",
            "prime_queue(output, queue, frame)",
            "pthread_mutex_unlock(&output->queue_mutex)",
            "SL_PLAYSTATE_PLAYING",
        )

    def test_callback_serializes_read_and_enqueue_without_blocking(self) -> None:
        body = function_body(self.output, "preview_output_callback")
        require_order(
            self,
            body,
            "pthread_mutex_trylock(&output->queue_mutex)",
            "pcm_ring_read",
            "->Enqueue",
            "pthread_mutex_unlock(&output->queue_mutex)",
        )
        self.assertNotIn("pthread_mutex_lock(", body)

    def test_stop_does_not_join_while_holding_playback_lock(self) -> None:
        body = function_body(self.source, "cd_preview_stop_internal")
        self.assertNotIn("pthread_mutex_lock(", body)
        require_order(self, body, "preview_output_stop(&s_output)", "fclose(s_track_file)")
        require_order(
            self,
            function_body(self.output, "preview_output_stop"),
            "mark_stopped",
            "pthread_join",
            "destroy_device",
            "pcm_ring_reset",
        )

    def test_state_snapshot_uses_control_lock_and_atomic_counters(self) -> None:
        require_order(
            self,
            function_body(self.source, "cd_preview_get_state"),
            "pthread_mutex_lock(&s_output.control_mutex)",
            "track_sectors()",
            "preview_output_state",
            "preview_output_position_ms",
            "pthread_mutex_unlock(&s_output.control_mutex)",
        )

    def test_ui_controls_serialize_with_lifecycle_changes(self) -> None:
        for name in ("cd_preview_start", "cd_preview_start_multi", "cd_preview_start_fd", "cd_preview_start_multi_fd"):
            self.assertIn("start_bins(", function_body(self.source, name))
        for name in (
            "start_bins",
            "cd_preview_stop",
            "cd_preview_pause",
            "cd_preview_resume",
            "cd_preview_seek",
            "cd_preview_get_state",
        ):
            body = function_body(self.source, name)
            self.assertIn("pthread_mutex_lock(&s_output.control_mutex)", body)
            self.assertIn("pthread_mutex_unlock(&s_output.control_mutex)", body)

    def test_completed_seek_clears_a_callback_that_was_already_in_flight(self) -> None:
        queue_lock = threading.Lock()
        callback_entered = threading.Event()
        release_callback = threading.Event()
        seek_completed = threading.Event()
        queue = ["old-buffer"]

        def callback() -> None:
            with queue_lock:
                callback_entered.set()
                self.assertTrue(release_callback.wait(1.0))
                queue.append("old-callback-buffer")

        def seek() -> None:
            with queue_lock:
                queue.clear()
                queue.extend(("new-silence-0", "new-silence-1"))
                seek_completed.set()

        callback_thread = threading.Thread(target=callback)
        seek_thread = threading.Thread(target=seek)
        callback_thread.start()
        self.assertTrue(callback_entered.wait(1.0))
        seek_thread.start()
        self.assertFalse(seek_completed.wait(0.05))
        release_callback.set()
        callback_thread.join(1.0)
        seek_thread.join(1.0)
        self.assertFalse(callback_thread.is_alive())
        self.assertFalse(seek_thread.is_alive())
        self.assertEqual(["new-silence-0", "new-silence-1"], queue)

    def test_opensl_graph_is_checked_before_publication(self) -> None:
        body = function_body(self.output, "preview_output_start")
        require_order(
            self,
            body,
            "slCreateEngine(&device.engine",
            "if (r != SL_RESULT_SUCCESS || !device.engine)",
            "(*device.engine)->Realize",
            "if (r != SL_RESULT_SUCCESS)",
            "(*device.engine)->GetInterface",
            "if (r != SL_RESULT_SUCCESS || !engine)",
            "(*engine)->CreateOutputMix",
            "if (r != SL_RESULT_SUCCESS || !device.mix)",
            "(*device.mix)->Realize",
            "if (r != SL_RESULT_SUCCESS)",
            "(*engine)->CreateAudioPlayer",
            "if (r != SL_RESULT_SUCCESS || !device.player)",
            "(*device.player)->Realize",
            "if (r != SL_RESULT_SUCCESS)",
            "SL_IID_PLAY",
            "if (r != SL_RESULT_SUCCESS || !device.play)",
            "SL_IID_BUFFERQUEUE",
            "if (r != SL_RESULT_SUCCESS || !device.queue)",
            "->RegisterCallback",
            "if (r != SL_RESULT_SUCCESS)",
            "if (!prime_queue(output, device.queue, 0)) goto fail",
            "SL_PLAYSTATE_PLAYING",
            "if (r != SL_RESULT_SUCCESS)",
            "goto fail",
            "output->device = device",
            "pthread_create",
        )
        self.assertNotIn("output->device", body[: body.index("output->device = device")])
        require_order(
            self,
            function_body(self.output, "prime_queue"),
            "pcm_ring_reset",
            "i < PREVIEW_BUFFER_COUNT",
            "->Enqueue",
            "if (r != SL_RESULT_SUCCESS)",
            "return 0",
        )

    def test_opensl_failure_unwinds_and_thread_failure_rejects_start(self) -> None:
        start = function_body(self.output, "preview_output_start")
        require_order(self, start, "pthread_create", "preview_output_stop(output)", "return 0")
        require_order(self, start, "fail:", "mark_stopped", "destroy_device(&device)", "return 0")
        require_order(
            self,
            function_body(self.output, "destroy_device"),
            "if (device->player)",
            "->Destroy(device->player)",
            "if (device->mix)",
            "->Destroy(device->mix)",
            "if (device->engine)",
            "->Destroy(device->engine)",
        )
        require_order(
            self,
            function_body(self.source, "start_bins"),
            "result = preview_output_start(",
            "if (result)",
            "s_track_file = NULL",
            "fclose(files[i])",
            "return result",
        )

    def test_source_eof_follows_the_final_write(self) -> None:
        require_order(
            self,
            function_body(self.output, "preview_output_publish"),
            "pcm_ring_write",
            "if (end)",
            "__atomic_store_n(&output->source_finished",
        )
        require_order(
            self,
            function_body(self.output, "finish_if_drained"),
            "preview_output_draining",
            "pcm_ring_available",
            "output->queued_frames",
            "PREVIEW_STOPPED",
        )

    def test_runtime_enqueue_failure_reaches_terminal_state(self) -> None:
        require_order(
            self,
            function_body(self.output, "preview_output_callback"),
            "->Enqueue",
            "if (r != SL_RESULT_SUCCESS)",
            "mark_stopped(output)",
        )
        self.assertIn("!= PREVIEW_STOPPED", function_body(self.source, "render_thread_func"))


if __name__ == "__main__":
    unittest.main()
