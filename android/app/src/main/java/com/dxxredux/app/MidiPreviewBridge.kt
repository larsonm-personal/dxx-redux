package com.dxxredux.app

import android.content.Context

/**
 * JNI bridge for MIDI/HMP preview playback in the launcher.
 *
 * Uses a standalone C player (midi_preview.c) that renders MIDI via
 * FluidSynth or ymfm and outputs through OpenSL ES -- no SDL required.
 */
internal object MidiPreviewBridge : NativePreviewBridge() {
    init {
        System.loadLibrary("dxx-redux-d2")
    }

    private fun initProfile(
        context: Context,
        path: String,
        fm: Boolean,
    ): Boolean {
        val state = SoundfontStore(context).read()
        // Activation precedes persistence: resolve from the target path, not the old selection
        val fontId = if (path.isEmpty()) "" else java.io.File(path).nameWithoutExtension
        val eq = state.eqFor(MusicEq.profile("sf2", fontId))
        return nativeInit(context.assets, path, fm, state.reverb, state.chorus, MusicEq.nativeId(eq))
    }

    fun selectEffects(
        context: Context,
        reverb: Boolean,
        chorus: Boolean,
    ) = synchronized(lifecycleLock) {
        invalidateStart()
        val store = SoundfontStore(context)
        store.selectEffects(reverb, chorus) { rev, cho ->
            nativeInit(
                context.assets,
                store.selectedPath(),
                store.read().renderer == "ymfm",
                rev,
                cho,
                MusicEq.nativeId(store.read().soundfontEq),
            )
        }
    }

    /** Resolve the same persisted instrument asset used at game startup. Call on IO. */
    fun selectEq(
        context: Context,
        preset: String,
    ) = synchronized(lifecycleLock) {
        invalidateStart()
        val store = SoundfontStore(context)
        store.selectEq(preset) { selected ->
            val state = store.read()
            nativeInit(
                context.assets,
                store.selectedPath(),
                state.renderer == "ymfm",
                state.reverb,
                state.chorus,
                MusicEq.nativeId(if (state.renderer == "ymfm") state.soundfontEq else selected),
            )
        }
    }

    fun getEqualizer(): Int = synchronized(lifecycleLock) { nativeGetEq() }

    fun init(context: Context): Boolean =
        synchronized(lifecycleLock) {
            val store = SoundfontStore(context)
            initProfile(context, store.selectedPath(), store.read().renderer == "ymfm")
        }

    fun selectSoundfont(
        context: Context,
        id: String,
    ) = synchronized(lifecycleLock) {
        invalidateStart()
        val store = SoundfontStore(context)
        store.select(id) { initProfile(context, it, store.read().renderer == "ymfm") }
    }

    fun selectRenderer(
        context: Context,
        renderer: String,
    ) = synchronized(lifecycleLock) {
        invalidateStart()
        SoundfontStore(context).selectRenderer(renderer) { path, fm -> initProfile(context, path, fm) }
    }

    fun deleteSoundfont(
        context: Context,
        id: String,
    ) = synchronized(lifecycleLock) {
        val store = SoundfontStore(context)
        store.delete(id) { path ->
            invalidateStart()
            initProfile(context, path, store.read().renderer == "ymfm")
        }
    }

    fun validateSoundfont(path: String): Boolean = nativeValidateSoundfont(path)

    internal fun resetPreferences(
        context: Context,
        preset: GameSettingsPreset,
    ) = synchronized(lifecycleLock) {
        invalidateStart()
        val store = SoundfontStore(context)
        val old = store.read()
        var first = true
        preset.resetMidiPreferences(store) { path, fm ->
            val result =
                nativeInit(
                    context.assets,
                    path,
                    fm,
                    if (first) true else old.reverb,
                    if (first) true else old.chorus,
                    if (first) MusicEq.nativeId(MusicEq.BALANCED) else MusicEq.nativeId(old.soundfontEq),
                )
            first = false
            result
        }
    }

    /** Reserve before reading the track so a Stop or settings change can cancel pending playback */
    fun start(
        context: Context,
        data: ByteArray,
        isHmp: Boolean,
        hogPath: String = "",
        song: String = "",
        generation: Long = reserveStart(),
    ): Boolean =
        runReserved(generation) {
            check(init(context)) { "Could not load the selected soundfont" }
            val sampleRate = previewSampleRate(context)
            synchronized(MidiEnumerationBridge.nativeDataLock) {
                nativeStart(data, isHmp, sampleRate, hogPath, song)
            }
        }

    /** Read a file entry from a HOG archive. Returns null if not found. */
    fun readHogEntry(
        hogPath: String,
        entryName: String,
    ): ByteArray? = nativeReadHogEntry(hogPath, entryName)

    // -- JNI declarations --

    @JvmStatic private external fun nativeInit(
        assetManager: android.content.res.AssetManager,
        path: String,
        preferFm: Boolean,
        reverb: Boolean,
        chorus: Boolean,
        equalizer: Int,
    ): Boolean

    @JvmStatic private external fun nativeGetEq(): Int

    @JvmStatic private external fun nativeValidateSoundfont(path: String): Boolean

    @JvmStatic private external fun nativeStart(
        data: ByteArray,
        isHmp: Boolean,
        sampleRate: Int,
        hogPath: String,
        song: String,
    ): Boolean

    external override fun nativeStop()

    external override fun nativePause()

    external override fun nativeResume()

    external override fun nativeSeek(fraction: Float): Boolean

    external override fun nativeGetState(): String

    @JvmStatic private external fun nativeReadHogEntry(
        hogPath: String,
        entryName: String,
    ): ByteArray?
}
