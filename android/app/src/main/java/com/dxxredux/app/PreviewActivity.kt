package com.dxxredux.app

import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ActivityInfo
import android.util.Log
import android.view.Surface
import android.view.SurfaceHolder
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.FrameLayout
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

internal fun PreviewLaunchRequest.createIntent(context: Context): Intent {
    val d1 = game == GameFileFormats.GAME_D1
    val activity =
        when (store) {
            LevelPreviewRequestStore -> {
                if (d1) LevelPreviewD1Activity::class.java else LevelPreviewD2Activity::class.java
            }

            RobotPreviewRequestStore -> {
                if (d1) RobotPreviewD1Activity::class.java else RobotPreviewD2Activity::class.java
            }
        }
    return Intent(context, activity)
        .putExtra(store.requestPathExtra, requestFile.absolutePath)
        .addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION)
}

@Suppress("DEPRECATION")
abstract class PreviewActivity internal constructor(
    private val requestStore: PreviewRequestStore,
    private val introspectAction: String,
    private val commandAction: String,
) : Activity(),
    SurfaceHolder.Callback {
    protected abstract val previewGame: String
    protected val requestPath: String get() = intent.getStringExtra(requestStore.requestPathExtra).orEmpty()
    protected val loadingProgressOverlay by lazy(LazyThreadSafetyMode.NONE) { LoadingProgressOverlayView(this) }

    private external fun nativeSetSurface(surface: Surface?)

    private external fun nativeSetSurfaceSize(
        width: Int,
        height: Int,
    )

    private external fun nativeRequestIntrospect()

    private external fun nativeSetIntrospectPath(path: String)

    private var requestFile: File? = null
    private val resultSent = CountDownLatch(1)
    protected var nativeStarted = false
        private set
    private var nativeFinished = false
    private var debugReceiverRegistered = false
    private val debugReceiver =
        object : BroadcastReceiver() {
            override fun onReceive(
                context: Context,
                intent: Intent,
            ) {
                if (!nativeStarted || nativeFinished || isFinishing) return
                when (intent.action) {
                    introspectAction -> requestIntrospection()
                    commandAction -> handleDebugCommand(intent)
                }
            }
        }

    protected fun preparePreview(
        file: File,
        introspectionFile: String,
        vararg otherDebugFiles: String,
    ): Boolean {
        requestFile = file
        try {
            System.loadLibrary(if (previewGame == GameFileFormats.GAME_D1) "dxx-redux-d1" else "dxx-redux-d2")
            CrashLog.installNativeHandler(this)
        } catch (e: Throwable) {
            finishWithResult(e.message ?: "Could not load preview engine")
            return false
        }
        if (BuildConfig.DEBUG) {
            for (name in listOf(introspectionFile, *otherDebugFiles)) {
                File(filesDir, name).delete()
                File(filesDir, "$name.tmp").delete()
            }
            nativeSetIntrospectPath(File(filesDir, introspectionFile).absolutePath)
        }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val orientation = getSharedPreferences("dxx_prefs", MODE_PRIVATE).getString("game_orientation", "landscape")
        requestedOrientation =
            if (orientation == "portrait") {
                ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT
            } else {
                ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            }
        WindowCompat.setDecorFitsSystemWindows(window, false)
        return true
    }

    protected abstract fun startPreview()

    protected abstract fun requestNativeClose()

    protected abstract fun handleDebugCommand(intent: Intent)

    protected open fun requestIntrospection() = nativeRequestIntrospect()

    protected open fun onLoadingFinished() {}

    override fun surfaceCreated(holder: SurfaceHolder) {
        if (isFinishing || nativeFinished) return
        nativeSetSurfaceSize(holder.surfaceFrame.width(), holder.surfaceFrame.height())
        nativeSetSurface(holder.surface)
        if (nativeStarted) return
        nativeStarted = true
        Thread {
            try {
                startPreview()
            } catch (e: Throwable) {
                Log.e(TAG, "Native preview failed", e)
                onNativePreviewFinished(e.message ?: "Native preview failed")
            }
        }.start()
    }

    override fun surfaceChanged(
        holder: SurfaceHolder,
        format: Int,
        width: Int,
        height: Int,
    ) {
        nativeSetSurfaceSize(width, height)
        nativeSetSurface(holder.surface)
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        if (nativeStarted && !nativeFinished && !isFinishing) requestNativeClose()
        nativeSetSurfaceSize(0, 0)
        nativeSetSurface(null)
    }

    @Deprecated("Android framework callback")
    override fun onBackPressed() = closePreview()

    protected open fun closePreview() {
        if (nativeStarted) requestNativeClose() else finishWithResult("")
    }

    override fun onStart() {
        super.onStart()
        if (!BuildConfig.DEBUG || debugReceiverRegistered || isFinishing) return
        val filter =
            IntentFilter().apply {
                addAction(introspectAction)
                addAction(commandAction)
            }
        debugReceiverRegistered = DynamicReceiverPolicy.registerDebugExternal(this, debugReceiver, filter)
    }

    override fun onStop() {
        if (debugReceiverRegistered) {
            runCatching { unregisterReceiver(debugReceiver) }
            debugReceiverRegistered = false
        }
        super.onStop()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemBars()
    }

    protected fun hideSystemBars() {
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    protected fun matchParentLayoutParams() =
        FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)

    @Suppress("unused")
    fun onNativePreviewFinished(error: String?) {
        // Native code stops this isolated process when the callback returns
        runOnUiThread {
            nativeFinished = true
            finishWithResult(error.orEmpty())
        }
        resultSent.await(2, TimeUnit.SECONDS)
    }

    protected fun finishWithResult(error: String) {
        if (resultSent.count == 0L) return
        try {
            requestFile?.let { requestStore.delete(cacheDir, it.absolutePath) }
            val result = Intent()
            if (error.isNotBlank()) result.putExtra(requestStore.errorExtra, error)
            setResult(if (error.isBlank()) RESULT_OK else RESULT_CANCELED, result)
            finish()
            overridePendingTransition(0, 0)
        } finally {
            resultSent.countDown()
        }
    }

    @Suppress("unused")
    fun showLoadingProgress(
        phase: String,
        item: String,
        percent: Int,
    ) = runOnUiThread { loadingProgressOverlay.showProgress(phase, item, percent) }

    @Suppress("unused")
    fun hideLoadingProgress() =
        runOnUiThread {
            loadingProgressOverlay.hideProgress()
            onLoadingFinished()
        }

    @Suppress("unused")
    fun reportNativeFatalError(message: String) {
        if (message.isNotBlank()) Log.e(TAG, message)
    }

    @Suppress("unused")
    fun debugLogFromNative(
        category: Int,
        message: String,
    ) = DebugLog.log(category, message)

    @Suppress("unused")
    fun debugLogForcedFromNative(
        category: Int,
        message: String,
    ) = DebugLog.logForced(this, category, message)

    @Suppress("unused")
    fun debugLogBatchFromNative(
        category: Int,
        payload: String,
    ) = DebugLog.logBatch(category, payload)

    @Suppress("unused")
    fun debugLogBatchForcedFromNative(
        category: Int,
        payload: String,
    ) = DebugLog.logBatchForcedAsync(this, category, payload)

    private companion object {
        const val TAG = "DXX-Preview"
    }
}
