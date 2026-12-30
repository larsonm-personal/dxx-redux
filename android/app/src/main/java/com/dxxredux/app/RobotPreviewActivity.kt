package com.dxxredux.app

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.os.Bundle
import android.util.Log
import android.view.Gravity
import android.view.MotionEvent
import android.view.SurfaceView
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView

abstract class RobotPreviewActivity : PreviewActivity(RobotPreviewRequestStore, ACTION_INTROSPECT, ACTION_COMMAND) {
    private external fun startRobotPreview(
        requestPath: String,
        dataDir: String,
    )

    private external fun nativeRotateRobotPreview(
        headingDelta: Int,
        pitchDelta: Int,
    )

    private external fun nativeResetRobotPreview()

    private external fun nativeSelectRobotPreview(direction: Int): Int

    private external fun nativeSetRobotPreviewSounds(enabled: Boolean)

    private external fun nativeSetRobotPreviewAttack(enabled: Boolean)

    private external fun nativeRobotPreviewAttackSummary(): String

    private external fun nativeCloseRobotPreview()

    private lateinit var runtimeRequest: RobotPreviewRuntimeRequest
    private lateinit var robotLabelView: TextView
    private lateinit var soundsButton: Button
    private lateinit var attackButton: Button
    private lateinit var attackSummaryView: TextView
    private lateinit var robotNames: List<RobotNameEntry>
    private var previousTouchX = 0f
    private var previousTouchY = 0f
    private var soundsEnabled = false
    private var attackEnabled = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        runtimeRequest =
            try {
                RobotPreviewRequestStore.validateForLaunch(cacheDir, requestPath, previewGame)
            } catch (e: Exception) {
                finishWithResult(e.message ?: "Invalid robot preview request")
                return
            }
        if (!preparePreview(runtimeRequest.requestFile, INTROSPECTION_FILE)) return
        robotNames = RobotNameCatalog.load(this, previewGame)
        soundsEnabled = getSharedPreferences(PREFERENCES_NAME, MODE_PRIVATE).getBoolean(PREF_PLAY_SOUNDS, false)
        nativeSetRobotPreviewSounds(soundsEnabled)
        nativeSetRobotPreviewAttack(attackEnabled)

        val surface =
            AspectRatioSurfaceView(this).apply {
                holder.addCallback(this@RobotPreviewActivity)
                setOnTouchListener { _, event -> handleTouch(event) }
            }
        val controls = createControls()
        setContentView(
            FrameLayout(this).apply {
                addView(
                    surface,
                    FrameLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        Gravity.CENTER,
                    ),
                )
                addView(controls, matchParentLayoutParams())
                addView(loadingProgressOverlay, matchParentLayoutParams())
            },
        )
        loadingProgressOverlay.showProgress("Preparing Preview", "Loading robot", 0)
        hideSystemBars()
    }

    override fun startPreview() =
        startRobotPreview(runtimeRequest.requestFile.absolutePath, runtimeRequest.dataDir.absolutePath)

    override fun requestNativeClose() = nativeCloseRobotPreview()

    override fun onLoadingFinished() = updateAttackSummary()

    private fun handleTouch(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                previousTouchX = event.x
                previousTouchY = event.y
            }

            MotionEvent.ACTION_MOVE -> {
                val heading = ((event.x - previousTouchX) * ROTATION_PER_PIXEL).toInt()
                val pitch = ((event.y - previousTouchY) * ROTATION_PER_PIXEL).toInt()
                previousTouchX = event.x
                previousTouchY = event.y
                if (heading != 0 || pitch != 0) nativeRotateRobotPreview(heading, pitch)
            }
        }
        return true
    }

    private fun createControls(): ViewGroup =
        FrameLayout(this).apply {
            addView(
                TextView(this@RobotPreviewActivity).apply {
                    robotLabelView = this
                    text = runtimeRequest.robotLabel
                    setTextColor(Color.WHITE)
                    textSize = 18f
                    setShadowLayer(3f, 1f, 1f, Color.BLACK)
                    setPadding(dp(16), dp(12), dp(16), dp(12))
                },
                FrameLayout
                    .LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        gravity = Gravity.TOP or Gravity.CENTER_HORIZONTAL
                    },
            )
            addView(
                TextView(this@RobotPreviewActivity).apply {
                    attackSummaryView = this
                    setTextColor(Color.LTGRAY)
                    textSize = 12f
                    setShadowLayer(3f, 1f, 1f, Color.BLACK)
                    setPadding(dp(12), dp(8), dp(12), dp(8))
                    visibility = View.GONE
                },
                FrameLayout
                    .LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        gravity = Gravity.TOP or Gravity.START
                        topMargin = dp(8)
                        marginStart = dp(8)
                    },
            )
            addView(
                TextView(this@RobotPreviewActivity).apply {
                    text = "Drag to rotate"
                    setTextColor(Color.LTGRAY)
                    textSize = 13f
                    setShadowLayer(3f, 1f, 1f, Color.BLACK)
                    setPadding(dp(16), dp(8), dp(16), dp(8))
                },
                FrameLayout
                    .LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        gravity = Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
                        bottomMargin = dp(64)
                    },
            )
            addView(
                LinearLayout(this@RobotPreviewActivity).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER
                    addView(
                        Button(context).apply {
                            text = "Previous"
                            setOnClickListener { selectRobot(-1) }
                        },
                    )
                    addView(
                        Button(context).apply {
                            soundsButton = this
                            setOnClickListener { setSoundsEnabled(!soundsEnabled) }
                        },
                    )
                    addView(
                        Button(context).apply {
                            attackButton = this
                            setOnClickListener { setAttackEnabled(!attackEnabled) }
                        },
                    )
                    addView(
                        Button(context).apply {
                            text = "Next"
                            setOnClickListener { selectRobot(1) }
                        },
                    )
                    updateSoundsButton()
                    updateAttackButton()
                },
                FrameLayout
                    .LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        gravity = Gravity.BOTTOM or Gravity.CENTER_HORIZONTAL
                        bottomMargin = dp(8)
                    },
            )
            addView(
                LinearLayout(this@RobotPreviewActivity).apply {
                    orientation = LinearLayout.VERTICAL
                    gravity = Gravity.CENTER
                    addView(
                        Button(context).apply {
                            text = "Reset"
                            setOnClickListener { nativeResetRobotPreview() }
                        },
                    )
                    addView(
                        Button(context).apply {
                            text = "Close"
                            setOnClickListener { closePreview() }
                        },
                    )
                },
                FrameLayout
                    .LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply {
                        gravity = Gravity.TOP or Gravity.END
                        topMargin = dp(12)
                        marginEnd = dp(12)
                    },
            )
        }

    private fun selectRobot(direction: Int) {
        val selected = nativeSelectRobotPreview(direction)
        if (selected < 0) return
        robotLabelView.text =
            RobotNameCatalog.displayName(robotNames, selected, "Robot $selected")
        attackSummaryView.postDelayed({ updateAttackSummary() }, 100)
    }

    private fun setSoundsEnabled(enabled: Boolean) {
        soundsEnabled = enabled
        getSharedPreferences(PREFERENCES_NAME, MODE_PRIVATE)
            .edit()
            .putBoolean(PREF_PLAY_SOUNDS, enabled)
            .apply()
        nativeSetRobotPreviewSounds(enabled)
        updateSoundsButton()
    }

    private fun updateSoundsButton() {
        if (!::soundsButton.isInitialized) return
        soundsButton.text = if (soundsEnabled) "Play sounds: On" else "Play sounds: Off"
    }

    private fun setAttackEnabled(enabled: Boolean) {
        attackEnabled = enabled
        nativeSetRobotPreviewAttack(enabled)
        updateAttackButton()
        updateAttackSummary()
    }

    private fun updateAttackButton() {
        if (!::attackButton.isInitialized) return
        attackButton.text = if (attackEnabled) "Attack: On" else "Attack: Off"
    }

    private fun updateAttackSummary() {
        if (!::attackSummaryView.isInitialized) return
        attackSummaryView.visibility = if (attackEnabled) View.VISIBLE else View.GONE
        if (attackEnabled) attackSummaryView.text = nativeRobotPreviewAttackSummary()
    }

    override fun closePreview() {
        if (isFinishing) return
        finishWithResult("")
        if (nativeStarted) requestNativeClose()
    }

    override fun handleDebugCommand(intent: Intent) {
        val command = intent.getStringExtra(EXTRA_COMMAND).orEmpty()
        Log.i(TAG, "Robot preview debug command: $command")
        when (command) {
            COMMAND_ROTATE -> {
                nativeRotateRobotPreview(
                    intent.getIntExtra(EXTRA_HEADING, 0),
                    intent.getIntExtra(EXTRA_PITCH, 0),
                )
            }

            COMMAND_RESET -> {
                nativeResetRobotPreview()
            }

            COMMAND_PREVIOUS -> {
                selectRobot(-1)
            }

            COMMAND_NEXT -> {
                selectRobot(1)
            }

            COMMAND_SOUNDS -> {
                setSoundsEnabled(intent.getBooleanExtra(EXTRA_ENABLED, false))
            }

            COMMAND_ATTACK -> {
                setAttackEnabled(intent.getBooleanExtra(EXTRA_ENABLED, false))
            }

            COMMAND_CLOSE -> {
                closePreview()
            }
        }
    }

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).toInt()

    companion object {
        const val ACTION_INTROSPECT = "com.dxxredux.ROBOT_PREVIEW_INTROSPECT"
        const val ACTION_COMMAND = "com.dxxredux.ROBOT_PREVIEW_COMMAND"
        const val INTROSPECTION_FILE = "robot_preview_introspect.json"
        private const val EXTRA_COMMAND = "command"
        private const val EXTRA_HEADING = "heading"
        private const val EXTRA_PITCH = "pitch"
        private const val EXTRA_ENABLED = "enabled"
        private const val COMMAND_ROTATE = "rotate"
        private const val COMMAND_RESET = "reset"
        private const val COMMAND_PREVIOUS = "previous"
        private const val COMMAND_NEXT = "next"
        private const val COMMAND_SOUNDS = "sounds"
        private const val COMMAND_ATTACK = "attack"
        private const val COMMAND_CLOSE = "close"
        private const val ROTATION_PER_PIXEL = 80f
        private const val PREFERENCES_NAME = "dxx_prefs"
        private const val PREF_PLAY_SOUNDS = "robot_preview_play_sounds"
        private const val TAG = "DXX-RobotPreview"
    }
}

private class AspectRatioSurfaceView(
    context: Context,
) : SurfaceView(context) {
    override fun onMeasure(
        widthMeasureSpec: Int,
        heightMeasureSpec: Int,
    ) {
        val availableWidth = View.MeasureSpec.getSize(widthMeasureSpec)
        val availableHeight = View.MeasureSpec.getSize(heightMeasureSpec)
        if (availableWidth <= 0 || availableHeight <= 0) {
            super.onMeasure(widthMeasureSpec, heightMeasureSpec)
            return
        }
        if (availableWidth * PREVIEW_ASPECT_HEIGHT <= availableHeight * PREVIEW_ASPECT_WIDTH) {
            setMeasuredDimension(availableWidth, availableWidth * PREVIEW_ASPECT_HEIGHT / PREVIEW_ASPECT_WIDTH)
        } else {
            setMeasuredDimension(availableHeight * PREVIEW_ASPECT_WIDTH / PREVIEW_ASPECT_HEIGHT, availableHeight)
        }
    }

    companion object {
        private const val PREVIEW_ASPECT_WIDTH = 4
        private const val PREVIEW_ASPECT_HEIGHT = 3
    }
}

class RobotPreviewD1Activity : RobotPreviewActivity() {
    override val previewGame = GameFileFormats.GAME_D1
}

class RobotPreviewD2Activity : RobotPreviewActivity() {
    override val previewGame = GameFileFormats.GAME_D2
}
