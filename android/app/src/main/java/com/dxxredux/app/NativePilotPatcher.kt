package com.dxxredux.app

/**
 * Thin JNI wrapper around the C pilot-file patching code in
 * android_gamepad_config.cpp.  All .plr binary format knowledge
 * stays in C alongside playsave.c.
 */
object NativePilotPatcher {
    init {
        System.loadLibrary("dxx-redux-d1")
        System.loadLibrary("dxx-redux-d2")
    }

    @JvmStatic
    private external fun nativePatchPilotFilesD1(
        filesDir: String,
        joystickSettings: ByteArray,
        keyboardSettings: ByteArray,
        controlType: Int,
    ): Int

    @JvmStatic
    private external fun nativePatchPilotFilesD2(
        filesDir: String,
        joystickSettings: ByteArray,
        keyboardSettings: ByteArray,
        controlType: Int,
    ): Int

    /**
     * Patch all .plr files for the given [game] ("d1" or "d2") in [filesDir]
     * with the given KeySettings byte arrays and control type.
     * Only scans the matching game's pref directory (d1x-redux/ or d2x-redux/).
     *
     * @return number of files successfully patched
     */
    fun nativePatchPilotFiles(
        filesDir: String,
        joystickSettings: ByteArray,
        keyboardSettings: ByteArray,
        controlType: Int,
        game: String,
    ): Int =
        if (game == "d1") {
            nativePatchPilotFilesD1(filesDir, joystickSettings, keyboardSettings, controlType)
        } else {
            nativePatchPilotFilesD2(filesDir, joystickSettings, keyboardSettings, controlType)
        }

    @JvmStatic private external fun nativeBuildSettingsD1(
        indices: IntArray,
        values: IntArray,
        joystick: Boolean,
    ): ByteArray

    @JvmStatic private external fun nativeBuildSettingsD2(
        indices: IntArray,
        values: IntArray,
        joystick: Boolean,
    ): ByteArray

    private fun buildSettings(
        indices: IntArray,
        values: IntArray,
        game: String,
        joystick: Boolean,
    ): ByteArray =
        if (game == "d1") {
            nativeBuildSettingsD1(indices, values, joystick)
        } else {
            nativeBuildSettingsD2(indices, values, joystick)
        }

    /** Joystick indices match joystickButtons and AXIS_KC_INDEX in ControllerConfigModel */
    fun nativeBuildJoySettings(
        indices: IntArray,
        values: IntArray,
        game: String,
    ): ByteArray = buildSettings(indices, values, game, joystick = true)

    /** Use the selected game's keyboard defaults for any unspecified scancodes */
    fun nativeBuildKbSettings(
        indices: IntArray,
        values: IntArray,
        game: String,
    ): ByteArray = buildSettings(indices, values, game, joystick = false)

    @JvmStatic private external fun nativeResetToDefaultsD1(filesDir: String): Int

    @JvmStatic private external fun nativeResetToDefaultsD2(filesDir: String): Int

    /**
     * Reset all .plr files for the given [game] ("d1" or "d2") in [filesDir]
     * to engine default key settings (keyboard + joystick + mouse) with touch
     * overlay offsets applied.  Sets control_type to CONTROL_USING_JOYSTICK (1).
     *
     * @return number of files successfully patched
     */
    fun nativeResetToDefaults(
        filesDir: String,
        game: String,
    ): Int = if (game == "d1") nativeResetToDefaultsD1(filesDir) else nativeResetToDefaultsD2(filesDir)
}
