package com.dxxredux.app

import android.content.Intent
import android.graphics.Bitmap
import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.PixelCopy
import android.view.SurfaceView
import android.widget.FrameLayout
import org.json.JSONObject
import java.io.File

abstract class LevelPreviewActivity : PreviewActivity(LevelPreviewRequestStore, ACTION_INTROSPECT, ACTION_COMMAND) {
    private external fun startLevelPreview(
        requestPath: String,
        dataDir: String,
    )

    private external fun nativeKeyEvent(
        action: Int,
        androidKeyCode: Int,
        unicodeChar: Int,
    )

    private external fun nativeJoystickAxis(
        axis: Int,
        value: Float,
        touchActive: Boolean,
    )

    private external fun nativeRequestClose()

    private external fun nativeJoystickAxes(
        axes: IntArray,
        values: FloatArray,
        touchActive: BooleanArray,
    )

    private external fun nativeJoystickButton(
        button: Int,
        pressed: Int,
    )

    private external fun nativeAutomapCenter()

    private external fun nativeSecretAreaRevealActive(): Boolean

    private external fun nativeToggleSecretAreaReveal()

    private external fun nativeObjectiveOverlayMode(): Int

    private external fun nativeCycleObjectiveOverlay()

    private lateinit var runtimeRequest: LevelPreviewRuntimeRequest
    private lateinit var inputMixer: InputMixer
    private lateinit var touchOverlay: TouchOverlayView
    private lateinit var previewSurfaceView: SurfaceView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        runtimeRequest =
            try {
                LevelPreviewRequestStore.validateForLaunch(cacheDir, requestPath, previewGame)
            } catch (e: Exception) {
                finishWithResult(e.message ?: "Invalid preview request")
                return
            }

        if (!preparePreview(
                runtimeRequest.requestFile,
                INTROSPECTION_FILE,
                PRESENTATION_PROBE_FILE,
                COMPOSITE_PROBE_FILE,
            )
        ) {
            return
        }

        previewSurfaceView =
            SurfaceView(this).apply {
                holder.addCallback(this@LevelPreviewActivity)
                isFocusable = true
                isFocusableInTouchMode = true
                requestFocus()
            }
        touchOverlay = TouchOverlayView(this)
        touchOverlay.setLayout(TouchLayoutRepository.load(this))
        inputMixer =
            InputMixer(
                buttonCallback = { button, pressed ->
                    nativeJoystickButton(TouchBindings.MIXER_BTN_BASE + button, pressed)
                },
                axisCallback = { axis, value, touchActive -> nativeJoystickAxis(axis, value, touchActive) },
                axisBatchCallback = { axes, values, touchActive ->
                    nativeJoystickAxes(axes, values, touchActive)
                },
            )
        touchOverlay.inputMixer = inputMixer
        touchOverlay.axisCallback = { axis, value -> inputMixer.setAxis(axis, "touch", value) }
        touchOverlay.keyCallback = { action, keyCode, unicode -> nativeKeyEvent(action, keyCode, unicode) }
        touchOverlay.gameVariant = previewGame
        touchOverlay.previewMode = true
        touchOverlay.automapActive = true
        touchOverlay.isActive = true
        touchOverlay.automapActionsProvider = { automapTouchActions(includeMarkers = false, previewMode = true) }
        touchOverlay.mapButtonCallback = ::closePreview
        touchOverlay.secretAreaRevealProvider = {
            runCatching { nativeSecretAreaRevealActive() }.getOrDefault(false)
        }
        touchOverlay.adminTrayObjectiveModeProvider = {
            runCatching { nativeObjectiveOverlayMode() }.getOrDefault(OBJECTIVE_MODE_OFF)
        }
        touchOverlay.adminTrayToggleStateProvider = { action ->
            action == TouchOverlayView.ADMIN_AUTOMAP_SECRET_REVEAL &&
                runCatching { nativeSecretAreaRevealActive() }.getOrDefault(false)
        }
        touchOverlay.adminTrayCallback = { action ->
            when (action) {
                TouchOverlayView.ADMIN_AUTOMAP -> closePreview()
                TouchOverlayView.ADMIN_AUTOMAP_RECENTER -> nativeAutomapCenter()
                TouchOverlayView.ADMIN_AUTOMAP_SECRET_REVEAL -> nativeToggleSecretAreaReveal()
                TouchOverlayView.ADMIN_AUTOMAP_OBJECTIVES -> nativeCycleObjectiveOverlay()
            }
        }

        setContentView(
            FrameLayout(this).apply {
                addView(previewSurfaceView, matchParentLayoutParams())
                addView(touchOverlay, matchParentLayoutParams())
                addView(loadingProgressOverlay, matchParentLayoutParams())
            },
        )
        loadingProgressOverlay.showProgress("Preparing Preview", "Starting preview", 0)
        hideSystemBars()
    }

    override fun startPreview() =
        startLevelPreview(runtimeRequest.requestFile.absolutePath, runtimeRequest.dataDir.absolutePath)

    override fun requestNativeClose() = nativeRequestClose()

    override fun onStop() {
        if (::inputMixer.isInitialized) inputMixer.releaseAll()
        super.onStop()
    }

    override fun requestIntrospection() {
        super.requestIntrospection()
        requestPresentationProbe()
    }

    override fun handleDebugCommand(intent: Intent) {
        when (intent.getStringExtra(EXTRA_COMMAND).orEmpty()) {
            COMMAND_AXIS -> {
                val axis = intent.getIntExtra(EXTRA_AXIS, -1)
                val value = intent.getFloatExtra(EXTRA_VALUE, 0f)
                val active = intent.getBooleanExtra(EXTRA_ACTIVE, value != 0f)
                if (axis in 0 until AUTOMATION_AXIS_COUNT && value.isFinite()) {
                    nativeJoystickAxis(axis, value.coerceIn(-1f, 1f), active)
                }
            }

            COMMAND_INTROSPECT -> {
                requestIntrospection()
            }

            COMMAND_CENTER -> {
                nativeAutomapCenter()
            }

            COMMAND_CLOSE -> {
                closePreview()
            }
        }
    }

    private fun requestPresentationProbe() {
        if (!BuildConfig.DEBUG || Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val width = previewSurfaceView.width
        val height = previewSurfaceView.height
        if (width <= 0 || height <= 0 || !previewSurfaceView.holder.surface.isValid) return
        val surfaceBitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        PixelCopy.request(
            previewSurfaceView.holder.surface,
            surfaceBitmap,
            { result ->
                Thread {
                    writePresentationProbe(surfaceBitmap, result, PRESENTATION_PROBE_FILE)
                    surfaceBitmap.recycle()
                }.start()
            },
            Handler(Looper.getMainLooper()),
        )
        val compositeBitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        PixelCopy.request(
            window,
            compositeBitmap,
            { result ->
                Thread {
                    writePresentationProbe(compositeBitmap, result, COMPOSITE_PROBE_FILE)
                    compositeBitmap.recycle()
                }.start()
            },
            Handler(Looper.getMainLooper()),
        )
    }

    private fun writePresentationProbe(
        bitmap: Bitmap,
        result: Int,
        filename: String,
    ) {
        val width = bitmap.width
        val height = bitmap.height
        val pixels = IntArray(width * height)
        bitmap.getPixels(pixels, 0, width, 0, 0, width, height)
        var nonblackPixels = 0L
        var visiblePixels = 0L
        var rgbSum = 0L
        var maxChannel = 0
        var minX = -1
        var minY = -1
        var maxX = -1
        var maxY = -1
        var mapVisiblePixels = 0L
        var mapRgbSum = 0L
        var mapMaxChannel = 0
        val mapMinX = width / 23
        val mapMaxX = mapMinX + (width / 1.1).toInt()
        val mapMinY = height / 6
        val mapMaxY = mapMinY + (height / 1.45).toInt()
        pixels.forEachIndexed { index, pixel ->
            val red = Color.red(pixel)
            val green = Color.green(pixel)
            val blue = Color.blue(pixel)
            val brightest = maxOf(red, green, blue)
            rgbSum += red + green + blue
            maxChannel = maxOf(maxChannel, brightest)
            val x = index % width
            val y = index / width
            if (x in mapMinX until mapMaxX && y in mapMinY until mapMaxY) {
                mapRgbSum += red + green + blue
                mapMaxChannel = maxOf(mapMaxChannel, brightest)
                if (brightest >= 8) mapVisiblePixels++
            }
            if (brightest != 0) nonblackPixels++
            if (brightest >= 8) {
                visiblePixels++
                if (minX < 0 || x < minX) minX = x
                if (minY < 0 || y < minY) minY = y
                maxX = maxOf(maxX, x)
                maxY = maxOf(maxY, y)
            }
        }
        val json =
            JSONObject()
                .put("schema", "dxx-level-preview-presentation-v1")
                .put("pixel_copy_result", result)
                .put("width", width)
                .put("height", height)
                .put("pixel_count", pixels.size)
                .put("nonblack_pixels", nonblackPixels)
                .put("visible_pixels", visiblePixels)
                .put("rgb_sum", rgbSum)
                .put("max_channel", maxChannel)
                .put("map_visible_pixels", mapVisiblePixels)
                .put("map_rgb_sum", mapRgbSum)
                .put("map_max_channel", mapMaxChannel)
                .put("visible_min_x", minX)
                .put("visible_min_y", minY)
                .put("visible_max_x", maxX)
                .put("visible_max_y", maxY)
                .toString(2)
        val output = File(filesDir, filename)
        val temporary = File(filesDir, "$filename.tmp")
        temporary.writeText("$json\n")
        if (!temporary.renameTo(output)) {
            output.writeText("$json\n")
            temporary.delete()
        }
    }

    companion object {
        const val ACTION_INTROSPECT = "com.dxxredux.LEVEL_PREVIEW_INTROSPECT"
        const val ACTION_COMMAND = "com.dxxredux.LEVEL_PREVIEW_COMMAND"
        const val INTROSPECTION_FILE = "level_preview_introspect.json"
        const val PRESENTATION_PROBE_FILE = "level_preview_presented_probe.json"
        const val COMPOSITE_PROBE_FILE = "level_preview_composite_probe.json"
        private const val EXTRA_COMMAND = "command"
        private const val EXTRA_AXIS = "axis"
        private const val EXTRA_VALUE = "value"
        private const val EXTRA_ACTIVE = "active"
        private const val COMMAND_AXIS = "axis"
        private const val COMMAND_INTROSPECT = "introspect"
        private const val COMMAND_CENTER = "center"
        private const val COMMAND_CLOSE = "close"
        private const val AUTOMATION_AXIS_COUNT = 8
    }
}

class LevelPreviewD1Activity : LevelPreviewActivity() {
    override val previewGame = GameFileFormats.GAME_D1
}

class LevelPreviewD2Activity : LevelPreviewActivity() {
    override val previewGame = GameFileFormats.GAME_D2
}
