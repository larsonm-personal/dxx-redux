package com.dxxredux.app.multiplayer

import com.dxxredux.app.FileSetManager
import java.io.File

internal object CoopSaveCompatibility {
    const val WARNING =
        "This save cannot be used by this build: its co-op data is incompatible, missing, or damaged. " +
            "Choose another save or Start fresh."

    private val nativeAvailable = runCatching { System.loadLibrary("dxx-redux-d2") }.isSuccess

    fun warning(
        filesDir: File,
        game: String,
        mission: String?,
        save: CoopSaveEntry?,
        catalog: MissionCatalog? = null,
    ): String? {
        if (save == null || save.type == "checkpoint") return null
        if (save.slot !in 0..9 && save.checkpointId == null) return WARNING
        return selectionWarning(
            filesDir,
            game,
            mission,
            save.restoreSelection(),
            catalog,
        )
    }

    fun hostWarning(
        filesDir: File,
        game: String,
        mission: String?,
    ): String? = readCoopRestoreSelection(filesDir, game)?.let { selectionWarning(filesDir, game, mission, it) }

    // Leave the mission directory and slot naming rules in the engine
    fun slotFile(
        root: File,
        mission: String,
        slot: Int,
    ): File? {
        if (!nativeAvailable) return null
        return File(nativeSlotPath(root.path, mission, slot))
    }

    private fun selectedPath(
        filesDir: File,
        game: String,
        mission: String?,
        selection: CoopRestoreSelection,
    ): File? {
        val root = coopGameDirectory(filesDir, game).canonicalFile
        if (selection.checkpointId != null) {
            return coopLevelStarts(root, mission.orEmpty()).firstOrNull { it.id == selection.checkpointId }?.file
        }
        val slot = selection.slot ?: return null
        val path = slotFile(root, mission.orEmpty(), slot)?.canonicalFile ?: return null
        return path.takeIf { it.path.startsWith(root.path + File.separator) }
    }

    // No catalog scan or save parsing: poll only the chosen file and selection
    fun hostRevision(
        filesDir: File,
        game: String,
        mission: String?,
    ): String =
        runCatching {
            val selection = readCoopRestoreSelection(filesDir, game)
            val path = selection?.let { selectedPath(filesDir, game, mission, it) }
            "$selection|${path?.path}|${path?.length()}|${path?.lastModified()}"
        }.getOrDefault("unreadable")

    private fun selectionWarning(
        filesDir: File,
        game: String,
        mission: String?,
        selection: CoopRestoreSelection,
        catalog: MissionCatalog? = null,
    ): String? {
        if (selection.slot == null && selection.checkpointId == null) return null
        if (!nativeAvailable) return WARNING
        return runCatching {
            val path = selectedPath(filesDir, game, mission, selection)
            if (path == null || !path.isFile) return@runCatching WARNING
            val contentGame =
                if (game == "d1") {
                    "d1"
                } else {
                    val snapshot =
                        catalog ?: run {
                            val fileSets = FileSetManager(filesDir)
                            MissionCatalog.scan(filesDir, fileSets.getSetDir(fileSets.getActive()), game)
                        }
                    snapshot.find(mission.orEmpty())?.contentGame ?: return@runCatching WARNING
                }
            val status = nativeCompatibilityStatus(path.path, game == "d1", contentGame == "d1")
            when {
                status == 0 -> null
                status > 0 -> "This save uses incompatible format version $status. Choose another save or Start fresh."
                else -> WARNING
            }
        }.getOrDefault(WARNING)
    }

    private external fun nativeSlotPath(
        root: String,
        mission: String,
        slot: Int,
    ): String

    // JNI contract: 0 compatible, -1 invalid header/co-op data, positive rejected save version
    private external fun nativeCompatibilityStatus(
        path: String,
        d1Engine: Boolean,
        d1Mission: Boolean,
    ): Int
}
