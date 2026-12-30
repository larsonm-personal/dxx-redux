package com.dxxredux.app.multiplayer

import android.content.Context
import com.dxxredux.app.LauncherDebugLog
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

internal data class CoopSaveOptions(
    val saves: List<CoopSaveEntry> = emptyList(),
    val warnings: Map<CoopSaveEntry, String?> = emptyMap(),
) {
    companion object {
        suspend fun load(
            context: Context,
            game: String,
            mission: String?,
            mode: String,
            catalog: MissionCatalog,
        ): CoopSaveOptions =
            withContext(Dispatchers.IO) {
                if (mode != "coop" || mission == null) return@withContext CoopSaveOptions()
                val started = System.nanoTime()
                try {
                    val clientId = ClientIdentity.getInstallationId(context)
                    val lastLevel = catalog.find(mission)?.levelCount ?: 0
                    val saves = readRestorableCoopSaves(context.filesDir, game, mission, clientId, lastLevel)
                    CoopSaveOptions(
                        saves,
                        saves.associateWith {
                            CoopSaveCompatibility.warning(
                                context.filesDir,
                                game,
                                mission,
                                it,
                                catalog,
                            )
                        },
                    )
                } finally {
                    LauncherDebugLog.log(
                        "Co-op save options game=$game mission=$mission elapsed_ms=${(System.nanoTime() - started) / 1_000_000}",
                    )
                }
            }
    }
}
