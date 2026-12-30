package com.dxxredux.app

import android.content.Context
import android.util.Log
import java.io.File

internal fun updateDescentCfgResolution(
    filesDir: File,
    resolution: String,
): Boolean {
    val (width, height) = parseSupportedAndroidRenderResolution(resolution) ?: return false
    updateAllConfigFiles(filesDir, listOf("ResolutionX" to "$width", "ResolutionY" to "$height"))
    return true
}

internal fun parseSupportedAndroidRenderResolution(resolution: String): Pair<Int, Int>? {
    val match = Regex("([0-9]+)x([0-9]+)").matchEntire(resolution) ?: return null
    val width = match.groupValues[1].toIntOrNull() ?: return null
    val height = match.groupValues[2].toIntOrNull() ?: return null
    return if (isSupportedAndroidRenderResolution(width, height)) width to height else null
}

// Keep these limits synchronized with shared/android_render_resolution.h.
internal fun isSupportedAndroidRenderResolution(
    width: Int,
    height: Int,
): Boolean =
    width in 320..4096 &&
        height in 200..4096 &&
        width.toLong() * height.toLong() <= 3840L * 2160L

// Apply the root file first. The selected game overrides it, with D2 preferred for shared reads
internal fun descentConfigFiles(
    filesDir: File,
    game: String? = null,
): List<File> =
    buildList {
        add(File(filesDir, "descent.cfg"))
        for (id in listOf("d1", "d2")) {
            if (game != null && game != id) continue
            val dir = File(filesDir, "${id}x-redux")
            if (dir.isDirectory) add(File(dir, "descent.cfg"))
        }
    }

internal fun readConfigValues(
    filesDir: File,
    keys: Collection<String>,
    game: String? = null,
): Map<String, String> {
    val values = mutableMapOf<String, String>()
    val requested = keys.toMutableSet()
    val nativeRead = GraphicsConfigSerialization.nativeRead
    if (game == null && nativeRead != null && requested.any { it in GraphicsConfigSerialization.protectedKeys }) {
        val native = nativeRead(filesDir)
        for (key in GraphicsConfigSerialization.protectedKeys) {
            if (requested.remove(key)) native[key]?.let { values[key] = it.toString() }
        }
    }
    if (requested.isEmpty()) return values
    for (file in descentConfigFiles(filesDir, game)) {
        if (!file.isFile) continue
        file.forEachLine { line ->
            val separator = line.indexOf('=')
            if (separator <= 0) return@forEachLine
            val key = line.substring(0, separator)
            if (key in requested) values[key] = line.substring(separator + 1).trim()
        }
    }
    return values
}

internal fun readConfigResolution(filesDir: File): String? {
    val values = readConfigValues(filesDir, listOf("ResolutionX", "ResolutionY"))
    val width = values["ResolutionX"] ?: return null
    val height = values["ResolutionY"] ?: return null
    return "${width}x$height"
}

internal fun readConfigValue(
    filesDir: File,
    key: String,
): String? = readConfigValues(filesDir, listOf(key))[key]

internal fun readConfigValueForGame(
    filesDir: File,
    game: String,
    key: String,
): String? = readConfigValues(filesDir, listOf(key), game)[key]

internal fun readGraphicsConfigSnapshot(
    filesDir: File,
    game: String,
): List<Pair<String, Int>> {
    val options =
        mutableListOf(
            "GammaLevel" to "gamma_level",
            "TexFilt" to "tex_filt",
            "MenuTexFilt" to "menu_tex_filt",
            "HudTexFilt" to "hud_tex_filt",
            "MainViewFov" to "main_view_fov",
            "CornerTextInset" to "corner_text_inset",
            "AnisoLevel" to "aniso_level",
            "MsaaLevel" to "msaa_level",
            "ClassicDepth" to "classic_depth",
        )
    if (game == "d2") options.add("MovieTexFilt" to "movie_tex_filt")
    val values = readConfigValues(filesDir, options.map { it.first }, game)
    return options.mapNotNull { (configKey, nativeName) ->
        values[configKey]?.toIntOrNull()?.let { nativeName to it }
    }
}

internal fun applyGraphicsOptionSnapshot(
    options: List<Pair<String, Int>>,
    apply: (String, Int) -> Boolean,
): Boolean = options.all { (name, value) -> apply(name, value) }

private val configLine = Regex("""(?m)^([^=\r\n]+)=[^\r\n]*""")

private fun updatedConfigText(
    file: File,
    settings: Map<String, String>,
): String {
    val original = if (file.isFile) file.readText() else ""
    val missing = settings.keys.toMutableSet()
    val replaced =
        configLine.replace(original) { match ->
            val key = match.groupValues[1]
            val value = settings[key] ?: return@replace match.value
            missing.remove(key)
            "$key=$value"
        }
    if (missing.isEmpty()) return replaced
    val newline = if (original.contains("\r\n")) "\r\n" else "\n"
    return buildString {
        append(replaced)
        if (isNotEmpty() && last() != '\n') append(newline)
        for (key in missing) append(key).append('=').append(settings.getValue(key)).append(newline)
    }
}

private fun updateConfigFiles(
    filesDir: File,
    game: String?,
    settings: List<Pair<String, String>>,
) {
    GraphicsConfigSerialization.transaction(filesDir) {
        val paths = descentConfigFiles(filesDir, game)
        val nativeStage = GraphicsConfigSerialization.nativeStage
        val direct = settings.toMap(linkedMapOf())
        if (nativeStage != null) {
            val protected =
                GraphicsConfigSerialization.protectedKeys.mapNotNull { key ->
                    direct.remove(key)?.let { key to it }
                }
            if (protected.isNotEmpty()) nativeStage(filesDir, protected)
        }
        if (direct.isNotEmpty()) {
            AtomicFilePublication.writeUtf8Batch(paths.map { it to updatedConfigText(it, direct) })
        }
        setupLogInfo("Updated ${paths.size} descent.cfg files: ${settings.joinToString { "${it.first}=${it.second}" }}")
    }
}

private fun setupLogInfo(message: String) {
    try {
        Log.i("DXX-Setup", message)
    } catch (_: Throwable) {
        println("[INFO] DXX-Setup: $message")
    }
}

internal fun updateAllConfigFiles(
    filesDir: File,
    settings: List<Pair<String, String>>,
) = updateConfigFiles(filesDir, null, settings)

internal fun updateConfigFilesForGame(
    filesDir: File,
    game: String,
    settings: List<Pair<String, String>>,
) = updateConfigFiles(filesDir, game, settings)

internal fun enableRedbookInConfig(
    filesDir: File,
    context: Context,
) {
    updateAllConfigFiles(filesDir, listOf("MusicType" to MUSIC_TYPE_REDBOOK.toString(), "OrigTrackOrder" to "1"))
    context
        .getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
        .edit()
        .putString("music_mode", "cd")
        .apply()
    Log.i("DXX-Setup", "Set music_mode=cd in SharedPreferences")
}

internal data class MusicLaunchPolicy(
    val musicType: String,
    val useMissionZipSoundtrack: Boolean,
    val useCdTrackOrder: Boolean,
    val useCustomAudioFiles: Boolean,
)

internal fun resolveMusicLaunchPolicy(
    musicSource: String?,
    missionHasSoundtrack: Boolean,
): MusicLaunchPolicy {
    val source = musicSource?.takeIf { it in setOf("mission", "midi", "cd", "files") } ?: "midi"
    val useMissionZipSoundtrack = source == "mission" && missionHasSoundtrack
    val musicType =
        when (source) {
            "mission", "midi" -> MUSIC_TYPE_BUILTIN.toString()
            "cd" -> MUSIC_TYPE_REDBOOK.toString()
            "files" -> MUSIC_TYPE_CUSTOM.toString()
            else -> MUSIC_TYPE_BUILTIN.toString()
        }

    return MusicLaunchPolicy(
        musicType = musicType,
        useMissionZipSoundtrack = useMissionZipSoundtrack,
        useCdTrackOrder = source == "cd",
        useCustomAudioFiles = source == "files",
    )
}

internal fun SetupActivity.writeMusicConfigForLaunch(
    game: String? = null,
    includeD1MissionZipsForD2: Boolean = true,
): Boolean {
    val prefs = getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
    val pilotMusic =
        NativePilotPreferences.readMusicPrefsForAll(
            preferredGame = game ?: "d2",
            filesDir = filesDir.absolutePath,
        )
    val source =
        if (pilotMusic.hasPilotFile) {
            when (pilotMusic.source) {
                "mission",
                "files",
                "cd",
                "midi",
                -> pilotMusic.source

                else -> "midi"
            }
        } else {
            prefs.getString("music_mode", "midi") ?: "midi"
        }
    val policy =
        resolveMusicLaunchPolicy(
            musicSource = source,
            missionHasSoundtrack =
                game != null &&
                    ModManager.forActiveSet(filesDir).hasEnabledMissionZipSoundtrack(game, includeD1MissionZipsForD2),
        )

    if (policy.useMissionZipSoundtrack) {
        Log.i("DXX-Setup", "Using mission zip soundtrack for $game launch")
    }

    val settings = mutableListOf("MusicType" to policy.musicType)
    if (pilotMusic.hasPilotFile) {
        settings.add("MusicVolume" to pilotMusic.volume.toString())
        settings.add("CMLevelMusicPlayOrder" to pilotMusic.playOrder.toString())
    }

    if (policy.useCdTrackOrder) {
        settings.add("OrigTrackOrder" to "1")
    } else if (policy.useCustomAudioFiles) {
        val m3uPath = CustomAudioSetManager.forActiveSet(filesDir).writeM3U(this)
        if (m3uPath == null) return false
        settings.add("CMLevelMusicPath" to m3uPath)
        if (!pilotMusic.hasPilotFile) {
            settings.add("CMLevelMusicPlayOrder" to "0")
        }
    }

    if (game == null) {
        updateAllConfigFiles(filesDir, settings)
    } else {
        updateConfigFilesForGame(filesDir, game, settings)
    }
    return true
}

internal fun selectBundledMusicForNewMission(
    filesDir: File,
    context: Context,
    game: String,
): Int {
    val existing = NativePilotPreferences.readMusicPrefsForAll(game, filesDir.absolutePath)
    val count =
        NativePilotPreferences.writeMusicPrefsToAll(
            filesDir.absolutePath,
            "mission",
            true,
            existing.playOrder,
            existing.volume,
        )
    if (count >= 0) {
        context
            .getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
            .edit()
            .putString("music_mode", "mission")
            .apply()
    }
    return count
}
