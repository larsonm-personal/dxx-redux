package com.dxxredux.app

import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

internal data class ImportStatus(
    val text: String = "",
    val cachedLevelPack: Boolean = false,
)

internal data class ModImportSummary(
    val status: ImportStatus,
    val failures: List<String>,
    val contentChanged: Boolean,
)

internal suspend fun <T> importPickedMods(
    files: List<Pair<String, T>>,
    importFile: (String, T) -> ModManager.ModInfo?,
): ModImportSummary {
    val successes = mutableListOf<String>()
    val failures = mutableListOf<String>()
    var cached = false
    for ((name, source) in files) {
        currentCoroutineContext().ensureActive()
        val mod =
            try {
                importFile(name, source)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                failures += "Failed to import $name: ${e.message}"
                continue
            }
        when {
            mod == null -> {
                failures += "Failed to import $name"
            }

            mod.kind != ModManager.MOD_KIND_MISSION_ZIP -> {
                successes += "Imported mod: ${mod.displayName}"
            }

            mod.importMode == MissionZip.EXTRACTED_BUNDLE -> {
                cached = true
                successes += "Extracted level pack: ${mod.displayName} (cached for faster launches)"
            }

            else -> {
                successes += "Imported level pack: ${mod.displayName}"
            }
        }
    }

    // Successful files still need a refresh when the visible status lists only failures
    return ModImportSummary(
        ImportStatus(failures.ifEmpty { successes }.joinToString("; "), cached && failures.isEmpty()),
        failures,
        contentChanged = successes.isNotEmpty(),
    )
}

internal fun LauncherCopyProgress.formattedAmount(): String =
    if (stage == LauncherCopyProgress.Stage.TRACKS) {
        "$bytesDone / $bytesTotal"
    } else {
        "${formatBinarySize(bytesDone)} / ${formatBinarySize(bytesTotal)}"
    }
