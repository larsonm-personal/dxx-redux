package com.dxxredux.app.multiplayer

import com.dxxredux.app.FileSetManager
import org.json.JSONObject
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
        if (save == null) return null
        return selectionWarning(
            filesDir,
            game,
            mission.orEmpty(),
            save.restoreSelection(),
            catalog,
        )
    }

    fun hostWarning(
        filesDir: File,
        game: String,
        mission: String?,
    ): String? {
        val selection =
            readCoopRestoreSelection(filesDir, game)
                ?: return if (coopRestoreChoiceFile(filesDir, game).exists()) WARNING else null
        return selectionWarning(filesDir, game, mission.orEmpty(), selection)
    }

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
        mission: String,
        selection: CoopRestoreSelection,
    ): File? {
        val root = coopGameDirectory(filesDir, game).canonicalFile
        if (selection is CoopRestoreSelection.Progress) {
            return coopSidecar(root, mission, "coop_progress.json")
        }
        if (selection is CoopRestoreSelection.LevelStart) {
            return coopLevelStarts(root, mission).firstOrNull { it.id == selection.id }?.file
        }
        val slot = selection.slot ?: return null
        val path = slotFile(root, mission, slot)?.canonicalFile ?: return null
        return path.takeIf { it.path.startsWith(root.path + File.separator) }
    }

    private fun File.progressInventory(): File = resolveSibling("coop_progress_inventory.bin")

    private fun File.revision(): String = "$path|${length()}|${lastModified()}"

    // Poll files without re-scanning the mission catalog
    fun hostRevision(
        filesDir: File,
        game: String,
        mission: String,
    ): String =
        runCatching {
            val selection = readCoopRestoreSelection(filesDir, game)
            if (selection == null) return@runCatching coopRestoreChoiceFile(filesDir, game).revision()
            val path = selectedPath(filesDir, game, mission, selection)
            val gear = if (selection is CoopRestoreSelection.Progress) path?.progressInventory() else null
            "$selection|${path?.revision()}|${gear?.revision()}"
        }.getOrDefault("unreadable")

    private fun selectionWarning(
        filesDir: File,
        game: String,
        mission: String,
        selection: CoopRestoreSelection,
        catalog: MissionCatalog? = null,
    ): String? {
        if (selection == CoopRestoreSelection.Fresh) return null
        if (selection is CoopRestoreSelection.Slot && selection.number !in 0..9) return WARNING
        return runCatching {
            val path = selectedPath(filesDir, game, mission, selection)
            if (path == null || !path.isFile) return@runCatching WARNING
            if (selection is CoopRestoreSelection.Progress) {
                val progress = CoopRestoreSelection.readProgress(JSONObject(path.readText()))
                val inventory = path.progressInventory()
                val matches =
                    progress != null &&
                        progress.timestamp == selection.timestamp &&
                        progress.completedLevel == selection.completedLevel &&
                        progress.mission.equals(mission, ignoreCase = true) &&
                        selection.mission.equals(mission, ignoreCase = true)
                return@runCatching if (matches && inventory.isFile && inventory.length() > 0) null else WARNING
            }
            if (!nativeAvailable) return@runCatching WARNING
            val contentGame =
                if (game == "d1") {
                    "d1"
                } else {
                    val snapshot =
                        catalog ?: run {
                            val fileSets = FileSetManager(filesDir)
                            MissionCatalog.scan(filesDir, fileSets.getSetDir(fileSets.getActive()), game)
                        }
                    snapshot.find(mission)?.contentGame ?: return@runCatching WARNING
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
