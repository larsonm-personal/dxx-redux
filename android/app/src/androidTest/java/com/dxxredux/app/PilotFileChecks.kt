package com.dxxredux.app

import android.content.Context
import android.content.ContextWrapper
import com.dxxredux.app.multiplayer.HostGameDefaults
import kotlinx.coroutines.runBlocking
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.UUID

/** Exercise both controller layouts and JNI pilot readers in a private directory */
internal fun checkPilotFiles(context: Context) {
    val root = File(context.cacheDir, "pilot-check-${UUID.randomUUID()}")
    check(root.mkdir())
    try {
        val privateContext =
            object : ContextWrapper(context) {
                override fun getFilesDir() = root

                override fun getSharedPreferences(
                    name: String,
                    mode: Int,
                ) = super.getSharedPreferences(root.name, mode)
            }
        checkSaveCatalog(File(root, "catalog"))
        checkControllerSlots(privateContext)
        checkConfigImport(privateContext)
        for (game in listOf("d1", "d2")) {
            val dir = File(root, "${game}x-redux")
            val players = File(dir, "Players")
            check(players.mkdirs())

            val indices = intArrayOf(0, 13)
            val values = intArrayOf(11, 19)
            val joy = NativePilotPatcher.nativeBuildJoySettings(indices, values, game)
            val kb = NativePilotPatcher.nativeBuildKbSettings(indices, values, game)
            check(joy.size == if (game == "d1") 50 else 56)
            check(kb.size == if (game == "d1") 50 else 60)
            check(joy[13].toInt() == 19 && kb[13].toInt() == 19)
            check(NativePilotPatcher.nativePatchPilotFiles(root.path, joy, kb, 1, game) == 0)
            check(NativePilotPatcher.nativeResetToDefaults(root.path, game) == 0)

            // An orphaned file in the root must not override the matching pilot's HUD settings
            val other = File(dir, "other.plx")
            val options = File(players, "Pilot.PlX")
            other.writeText("[cockpit]\nrobothostagecounts=0\n[end]\n")
            options.writeText("[cockpit]\nrobothostagecounts=1\n[end]\n")
            File(players, "pilot.PLR").writeBytes(byteArrayOf())
            val prefs = NativePilotPreferences.readEnginePrefs(game, root.path)
            check(prefs.hasPilotFile && prefs.hasPotentialConflicts)
            check(prefs.showRobotHostageCounts) { "$game used settings from a different pilot" }
            check(NativePilotPreferences.writeOriginalHomingPrefs(game, root.path, false) == 2)
            check(!NativePilotPreferences.readOriginalHomingPrefs(game, root.path).enabled)
            // A malformed binary pilot must roll back any earlier options edits
            val before = options.readBytes()
            check(options.setLastModified(100000L))
            check(NativePilotPreferences.writeEnginePrefs(game, root.path, 2, true, false, false, false) == -1)
            check(options.readBytes().contentEquals(before))
            check(options.lastModified() == 100000L) { "$game pilot rollback changed the newest pilot" }
            check(other.delete())
            check(!NativePilotPreferences.readEnginePrefs(game, root.path).hasPotentialConflicts)
        }
        val primary = intArrayOf(4, 3, 2, 1, 0, 255, 16)
        val secondary = intArrayOf(4, 3, 2, 1, 0, 255)
        val orders = NativeAutoselectPatcher
        check(orders.writeAutoselect("d1", root.path, primary, secondary) == 1)
        val summary = checkNotNull(orders.readAutoselectSummary("d1", root.path))
        check(summary.pilotCount == 1 && !summary.hasMismatchedPilots)
        check(summary.primary.contentEquals(primary) && summary.secondary.contentEquals(secondary))
        check(orders.countAutoselectMismatches("d1", root.path, primary, secondary).mismatchCount == 0)
        check(orders.readAutoselectSummary("d2", root.path) == null)

        val first = File(root, "d1x-redux/Players/Pilot.PlX")
        val second = File(root, "d1x-redux/second.plx")
        second.writeText(first.readText().replace("primary=0x4,0x3", "primary=0x3,0x4"))
        check(first.setLastModified(100000) && second.setLastModified(100000))
        val tied = checkNotNull(orders.readAutoselectSummary("d1", root.path))
        check(tied.pilotCount == 2 && tied.hasMismatchedPilots && tied.primary.contentEquals(primary))
        check(orders.countAutoselectMismatches("d1", root.path, primary, secondary).mismatchCount == 1)
        check(second.setLastModified(102000))
        check(orders.readAutoselect("d1", root.path).first() == 3)
        check(orders.writeAutoselect("d1", root.path, intArrayOf(4), secondary) == -1)
        check(orders.readAutoselect("d1", root.path).first() == 3)

        // D2 has a pilot but its binary file is empty. A failed edit must undo the D1 patches
        val d2Primary = orders.parseWeaponEntries(orders.getPrimaryWeaponEntries("d2")).keys
        val d2Secondary = orders.parseWeaponEntries(orders.getSecondaryWeaponEntries("d2")).keys
        val combined =
            JSONObject()
                .put("type", "combined_config")
                .put("version", 3)
                .put("autoselect_d1", JSONArray((primary + secondary).toList()))
                .put("autoselect_d2", JSONArray(d2Primary.toList() + d2Secondary))
        val saved = second.readBytes()
        val result =
            runBlocking {
                ConfigImportExport.importPrepared(privateContext, PreparedConfigImport(combined, "combined_config"))
            }
        check(result.message.contains("Could not apply autoselect settings for d2")) { result }
        check(second.readBytes().contentEquals(saved))
        check(first.lastModified() == 100000L && second.lastModified() == 102000L)
        check(orders.readAutoselect("d1", root.path).first() == 3)
    } finally {
        context.deleteSharedPreferences(root.name)
        root.deleteRecursively()
    }
}

private fun checkSaveCatalog(root: File) {
    val games = SaveGameData(d1 = true, d2 = true, d1InD2 = true)
    val file = File(root, "d1x-redux/Players/pilot.sg0")
    check(file.parentFile!!.mkdirs())
    check(ResumeSaveBridge.findOptions(root, games) == null)

    // Even if the only slot is unreadable, the launcher must still offer Save Explorer
    check(file.createNewFile())
    val choices = checkNotNull(ResumeSaveBridge.findOptions(root, games))
    check(choices.latestOverall == null)
    val slot = SaveExplorerBridge.listSlots(root, games).single()
    check(slot.orphan && !slot.loadable && slot.save.path == file.absolutePath)
    check(SaveExplorerBridge.deleteSlot(root, slot).deleted)
    check(!file.exists() && ResumeSaveBridge.findOptions(root, games) == null)
}

private fun checkControllerSlots(context: Context) {
    val repository = ControllerConfigSlotRepository
    val root = context.filesDir
    val active = repository.activeFile(root)
    val slots = repository.slotsFile(root)
    val defaults = repository.load(context)
    check(defaults.slots.size == 1)
    val custom = defaults.activeSlot.value.copy(inverts = setOf("RS_X"))
    val duplicate = repository.duplicateActiveSlot(context, "  alt  ", custom, "d1")
    check(duplicate.safeActiveIndex == 1 && duplicate.activeSlot.name == "alt")
    val data = JSONObject(active.readText())
    check(isNativeControllerConfigValid(data))
    for (game in listOf("d1", "d2")) {
        val expected = NativePilotPatcher.nativeBuildKbSettings(intArrayOf(), intArrayOf(), game)
        val table = data.getJSONArray("key_settings_keyboard_$game")
        check(table.length() == expected.size)
        check(expected.indices.all { table.getInt(it) == (expected[it].toInt() and 255) })
    }

    val saved = active.readBytes()
    repository.renameActiveSlot(context, "alternate")
    check(repository.load(context).activeSlot.name == "alternate" && saved.contentEquals(active.readBytes()))
    val originalSlots = slots.readBytes()
    check(active.delete() && active.mkdir())
    check(runCatching { repository.selectSlot(context, 0) }.isFailure)
    check(active.isDirectory && originalSlots.contentEquals(slots.readBytes()))
    check(active.delete())
    check(repository.deleteActiveSlot(context).activeIndex == 0)
    check(repository.renameActiveSlot(context, "not allowed").activeSlot.name == DEFAULT_CONFIG_SLOT_NAME)
    check(repository.deleteActiveSlot(context).slots.size == 1 && active.isFile)

    val oneSlot = slots.readBytes()
    val activeBytes = active.readBytes()
    val missing = runCatching { repository.selectSlot(context, 2) }
    val broken = JSONObject(slots.readText()).put("active", "0").toString()
    slots.writeText(broken)
    check(repository.load(context).activeSlot.value == defaults.activeSlot.value)
    val damaged = runCatching { repository.saveActive(context, custom) }
    check(missing.isFailure && damaged.isFailure) {
        "Missing slot accepted=${missing.isSuccess}, damaged list overwritten=${damaged.isSuccess}"
    }
    check(slots.readText() == broken && active.readBytes().contentEquals(activeBytes))
    slots.writeBytes(oneSlot)

    // New and switch preserve the outgoing draft, while Duplicate keeps it only in the copy
    val added = repository.addDefaultSlot(context, "new", currentValue = custom)
    check(added.activeIndex == 1 && added.slots.first().value == custom)
    val edited = custom.copy(inverts = setOf("LS_Y"))
    repository.selectSlot(context, 0, currentValue = edited)
    val switched = repository.load(context)
    check(switched.activeSlot.value == custom && switched.slots[1].value == edited)
    check(readActiveControllerConfig(context) == custom)
    val copied = repository.duplicateActiveSlot(context, "copied", edited)
    check(copied.activeSlot.value == edited && copied.slots.first().value == custom)
    check(readActiveControllerConfig(context) == edited)
    repository.deleteActiveSlot(context)
    repository.deleteActiveSlot(context)
}

private fun checkConfigImport(context: Context) {
    val json =
        JSONObject()
            .put("type", "combined_config")
            .put("version", 3)
            .put("app_settings", JSONObject().put("render_resolution", "640x480"))
            .put(
                "host_defaults",
                JSONObject()
                    .put("max_players", 3)
                    .put("offer_mission_download", false)
                    .put("restrict_noncoop_fov_to_base", true),
            )
    val prepared = PreparedConfigImport(json, "combined_config")
    val result = runBlocking { ConfigImportExport.importPrepared(context, prepared) }
    check(result.updatedControls.isEmpty() && !result.message.contains("failed", ignoreCase = true)) { result }
    val prefs = context.getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
    val host = HostGameDefaults.load(context)
    check(host.maxPlayers == 3 && !host.offerMissionDownload && host.restrictNonCoopFovToBase)
    check(prefs.getString("render_resolution", null) == "640x480")
    check(readConfigValueForGame(context.filesDir, "d2", "ResolutionX") == "640") {
        "An imported resolution must reach descent.cfg even without a descent_cfg section"
    }

    // Make the final graphics write fail after importing controller slots and host defaults
    val controller = ControllerConfigSlotRepository
    val slots = controller.slotsFile(context.filesDir)
    val active = controller.activeFile(context.filesDir)
    val originalSlots = slots.readBytes()
    val originalActive = active.readBytes()
    val cfg = File(context.filesDir, "descent.cfg")
    val originalCfg = cfg.readBytes()
    val blocked = File(context.filesDir, "d1x-redux/descent.cfg")
    check(blocked.mkdirs())
    val unrelated = File(context.filesDir, "missions/other/descent.cfg")
    check(unrelated.parentFile!!.mkdirs())
    unrelated.writeText("unrelated")
    check(unrelated.setLastModified(100000L))
    val changed = controller.load(context)
    json.put(
        "controller_config_slots",
        controller.toExportJsonArray(
            changed.copy(
                slots =
                    changed.slots + changed.activeSlot,
            ),
        ),
    )
    json.put("active_controller_config_slot", 1)
    json.put(
        "host_defaults",
        JSONObject()
            .put("max_players", 5)
            .put("offer_mission_download", true)
            .put("restrict_noncoop_fov_to_base", false),
    )
    json.put(
        "app_settings",
        JSONObject()
            .put("render_resolution", "800x600")
            .put("descent_cfg", JSONObject().put("MainViewFov", "120")),
    )
    check(ConfigImportExport.prepareCombinedConfig(json).size == 1)
    val failed = runBlocking { ConfigImportExport.importPrepared(context, prepared) }
    check(failed.updatedControls.isEmpty() && failed.message.contains("Combined config import failed")) { failed }
    check(slots.readBytes().contentEquals(originalSlots) && active.readBytes().contentEquals(originalActive))
    check(blocked.isDirectory && cfg.readBytes().contentEquals(originalCfg))
    check(HostGameDefaults.load(context) == host && unrelated.lastModified() == 100000L)
    check(blocked.delete())
    check(NativeGraphicsSafety.recover(context.filesDir) != 0)
    check(readConfigResolution(context.filesDir) == "640x480" && cfg.readBytes().contentEquals(originalCfg)) {
        "Graphics recovery reapplied settings from a failed import"
    }

    val settings = json.getJSONObject("app_settings")
    settings.remove("render_resolution")
    settings.remove("descent_cfg")
    val saved = runBlocking { ConfigImportExport.importPrepared(context, prepared) }
    check(saved.updatedControls == listOf(controller)) { saved }
    check(controller.load(context).activeIndex == 1)

    val malformed = JSONObject().put("bindings", JSONObject().put("A", 123))
    val rejected =
        runBlocking {
            ConfigImportExport.importPrepared(context, PreparedConfigImport(malformed, "controller_config"))
        }
    check(rejected.updatedControls.isEmpty() && rejected.message.contains("bindings.A")) { rejected }
    check(controller.load(context).activeIndex == 1)
}
