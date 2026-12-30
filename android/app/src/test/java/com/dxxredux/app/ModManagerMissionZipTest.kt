package com.dxxredux.app

import kotlinx.coroutines.CancellationException
import org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry
import org.apache.commons.compress.archivers.sevenz.SevenZOutputFile
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.RandomAccessFile
import java.util.zip.Deflater
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class ModManagerMissionZipTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun missionSevenZipCanBeReenabledAfterReload() {
        for (name in listOf("Toggle.7z", "Extensionless")) {
            val filesDir = temporaryFolder.newFolder()
            val manager = ModManager(filesDir)
            val imported = requireNotNull(manager.importMissionZipFile(createMission7z(), name))
            val before = manager.buildMissionLaunchCatalog("d2")
            val key = before.missions.single().key
            val revision = before.revisionFor(key)
            manager.setEnabled(imported.filename, false)
            assertTrue(ModManager(filesDir).buildMissionLaunchCatalog("d2").missions.isEmpty())

            val reloaded = ModManager(filesDir)
            reloaded.setEnabled(imported.filename, true)
            assertTrue(
                "Imported 7z pack must be re-enableable: $name",
                ModManager(filesDir).listMods().single().enabled,
            )
            val after = ModManager(filesDir).buildMissionLaunchCatalog("d2")
            assertEquals(listOf(key), after.missions.map { it.key })
            assertEquals(revision, after.revisionFor(key))
        }
    }

    @Test
    fun localEnemyWithinAndMaximumKeepRealReplacementBankOwned() {
        val enemyArchive = gameDataFixtures.resolve("mission_files/ewithin-versions.zip")
        val maximumArchive = gameDataFixtures.resolve("mission_files/descent_maximum_fixed.zip")
        assumeTrue("Local campaign fixtures are available", enemyArchive.isFile && maximumArchive.isFile)
        // Exercise the launcher's stream probe before the file-based importer
        assertTrue(enemyArchive.inputStream().use { MissionZip.isImportCandidate(it) })
        val filesDir = temporaryFolder.newFolder()
        val manager = ModManager(filesDir)
        val enemy = requireNotNull(manager.importMissionZipFile(enemyArchive, enemyArchive.name))
        val maximum = requireNotNull(manager.importMissionZipFile(maximumArchive, maximumArchive.name))
        val catalog = manager.buildMissionLaunchCatalog("d2")
        val enemyMissions = catalog.missions.filter { it.key.owner == "mod/${enemy.filename}" }
        val maximumMissions = catalog.missions.filter { it.key.owner == "mod/${maximum.filename}" }
        assertTrue(enemyMissions.isNotEmpty())
        assertTrue(maximumMissions.isNotEmpty())
        val nestedDxa =
            catalog
                .resourcesFor(
                    enemyMissions.first().key,
                ).single { it.virtualPath.equals("ewithin.dxa", true) }
        java.util.zip.ZipFile(nestedDxa.source).use { archive ->
            val names =
                archive
                    .entries()
                    .asSequence()
                    .map { it.name.lowercase() }
                    .toSet()
            assertTrue("descent2.ham" in names)
            assertTrue("descent2.s22" in names)
        }
        for (mission in maximumMissions) {
            assertTrue(catalog.resourcesFor(mission.key).none { it.source == nestedDxa.source })
        }
        assertTrue(catalog.resourcesFor(null).isEmpty())
    }

    @Test
    fun missionCatalogKeepsNestedOverridesWithSelectedPackAndBaseEmpty() {
        val filesDir = temporaryFolder.newFolder()
        val manager = ModManager(filesDir)
        val enemy =
            requireNotNull(manager.importMissionZipFile(createEnemyWithinStyleMissionZip(), "ewithin-rebirth.zip"))
        val other = requireNotNull(manager.importMissionZipFile(createMissionZip(), "other.zip"))
        val catalog = manager.buildMissionLaunchCatalog("d2")
        assertEquals(2, catalog.missions.size)
        assertTrue(catalog.resourcesFor(null).isEmpty())
        val enemyKey = requireNotNull(catalog.resolveLegacy("ewithin", "d2"))
        val otherKey = catalog.missions.single { it.key.owner == "mod/${other.filename}" }.key
        val enemyResources = catalog.resourcesFor(enemyKey)
        val nestedDxa = enemyResources.single { it.virtualPath == "ewithin.dxa" }
        java.util.zip.ZipFile(nestedDxa.source).use { archive ->
            assertNotNull(archive.getEntry("descent2.ham"))
        }
        assertEquals("mod/${enemy.filename}", enemyKey.owner)
        assertTrue(catalog.resourcesFor(otherKey).none { it.source == nestedDxa.source })
        assertTrue(catalog.resourcesFor(null).isEmpty())
        assertEquals(enemyResources, catalog.resourcesFor(enemyKey))
        assertEquals(64, catalog.revisionFor(enemyKey).length)

        // Disabling affects the next catalog; an existing selection snapshot stays stable
        manager.setEnabled(enemy.filename, false)
        val next = ModManager(filesDir).buildMissionLaunchCatalog("d2")
        assertEquals(listOf(otherKey), next.missions.map { it.key })
        assertEquals(enemyResources, catalog.resourcesFor(enemyKey))
        assertThrows(IllegalArgumentException::class.java) { next.resourcesFor(enemyKey) }
        // Catalog construction never publishes an incomplete native activation contract
        assertFalse(File(filesDir, "d2x-redux/.active_mod_paths").exists())
    }

    @Test
    fun missionCatalogPreservesDuplicateShortNamesAndRejectsAmbiguousLegacyLookup() {
        val filesDir = temporaryFolder.newFolder()
        val manager = ModManager(filesDir)
        requireNotNull(manager.importMissionZipFile(createMissionZip(), "first.zip"))
        requireNotNull(manager.importMissionZipFile(createMissionZip(), "second.zip"))
        val catalog = manager.buildMissionLaunchCatalog("d2")
        assertEquals(2, catalog.missions.size)
        assertEquals(
            2,
            catalog.missions
                .map { it.key }
                .distinct()
                .size,
        )
        assertThrows(IllegalArgumentException::class.java) { catalog.resolveLegacy("Uneasy4", "d2") }
        val first = catalog.resourcesFor(catalog.missions[0].key).map { it.source }.toSet()
        val second = catalog.resourcesFor(catalog.missions[1].key).map { it.source }.toSet()
        assertTrue(first.intersect(second).isEmpty())
    }

    @Test
    fun smallPackLaunchCacheSurvivesReloadAndTracksOwnership() {
        val filesDir = temporaryFolder.newFolder()
        val manager = ModManager(filesDir)
        val imported = requireNotNull(manager.importMissionZipFile(createMissionZip(), "Lazy.zip"))
        val store = manager.extractionStore()
        val archive = manager.modFile(imported.filename)
        assertNull(store.reusableRecord(imported.filename, archive))

        manager.writeEnabledModPaths("d2")
        val record = requireNotNull(store.reusableRecord(imported.filename, archive))
        val initialCatalog = manager.buildMissionLaunchCatalog("d2")
        val initialKey = initialCatalog.missions.single().key
        val initialRevision = initialCatalog.revisionFor(initialKey)
        val timestamps = record.files.map { File(record.rootDir, it.relativePath).lastModified() }
        val pathsFile = File(filesDir, "d2x-redux/.active_mod_paths")
        val paths = pathsFile.readText()
        val marker = File(record.rootDir, "mission_music_names.json").apply { writeText("background metadata") }
        val reloaded = ModManager(filesDir)
        reloaded.writeEnabledModPaths("d2")
        val cachedCatalog = reloaded.buildMissionLaunchCatalog("d2")
        assertEquals(initialCatalog.missions, cachedCatalog.missions)
        assertEquals(initialRevision, cachedCatalog.revisionFor(initialKey))
        assertEquals(paths, pathsFile.readText())
        assertEquals(timestamps, record.files.map { File(record.rootDir, it.relativePath).lastModified() })
        assertEquals("background metadata", marker.readText())
        val linked = store.linkedFilesByAbsolutePath()
        assertTrue(
            record.files.all {
                linked[File(record.rootDir, it.relativePath).absolutePath]?.ownerFilename ==
                    imported.filename
            },
        )
        val scan = requireNotNull(MissionZip.inspect(archive))
        assertNotNull(
            store.extractedTarget(archive.absolutePath, File(filesDir, "set"), scan, scan.missionSets.single()),
        )

        reloaded.setEnabled(imported.filename, false)
        reloaded.writeEnabledModPaths("d2")
        assertFalse(pathsFile.exists())
        assertTrue(record.rootDir.isDirectory)
        reloaded.setEnabled(imported.filename, true)
        reloaded.writeEnabledModPaths("d2")
        assertEquals(paths, pathsFile.readText())
        assertTrue(marker.isFile)

        // Missing output repairs the entire generation before publishing launch paths
        assertTrue(File(record.rootDir, record.files.first().relativePath).delete())
        reloaded.writeEnabledModPaths("d2")
        assertNotNull(store.freshRecord(imported.filename, archive))
        assertFalse(marker.exists())
        reloaded.deleteMod(imported.filename)
        assertFalse(record.rootDir.exists())
        assertTrue(store.linkedFilesByAbsolutePath().isEmpty())
    }

    @Test
    fun fileSetScopedManagersKeepArchivesStateAndLaunchPathsIsolated() {
        val filesDir = temporaryFolder.newFolder()
        val setA = File(filesDir, "sets/a").apply { mkdirs() }
        val setB = File(filesDir, "sets/b").apply { mkdirs() }
        val managerA = ModManager(filesDir, setDir = setA)
        val managerB = ModManager(filesDir, setDir = setB)

        assertNotNull(managerA.importMissionZipFile(createMissionZip(), "SetA.zip"))
        assertEquals(listOf("SetA.zip"), managerA.listMods().map { it.filename })
        assertTrue(managerB.listMods().isEmpty())
        assertTrue(File(setA, ".content/mods/SetA.zip").isFile)
        assertFalse(File(setB, ".content/mods/SetA.zip").exists())

        managerA.writeEnabledModPaths("d2")
        assertTrue(File(filesDir, "d2x-redux/.active_mod_paths").isFile)
        managerB.writeEnabledModPaths("d2")
        assertFalse(File(filesDir, "d2x-redux/.active_mod_paths").exists())

        assertNotNull(managerB.importMissionZipFile(createMissionZip(), "SetB.zip"))
        assertEquals(listOf("SetA.zip"), ModManager(filesDir, setDir = setA).listMods().map { it.filename })
        assertEquals(listOf("SetB.zip"), ModManager(filesDir, setDir = setB).listMods().map { it.filename })
    }

    @Test
    fun activeModPathCapacityRejectsTheCompleteOverLimitSet() {
        requireActiveModPathCapacity(List(ACTIVE_MOD_PATH_LIMIT) { "path-$it" })
        val failure =
            assertThrows(ActiveModPathCapacityException::class.java) {
                requireActiveModPathCapacity(List(ACTIVE_MOD_PATH_LIMIT + 1) { "path-$it" })
            }
        assertTrue(failure.message.orEmpty().contains("65 mount paths"))
    }

    @Test
    fun importsMissionZipAndPersistsMetadata() {
        val filesDir = temporaryFolder.newFolder()
        val source = createMissionZip()

        val imported = ModManager(filesDir).importMissionZipFile(source, "Uneasy4.zip")

        assertNotNull(imported)
        imported!!
        assertEquals(ModManager.MOD_KIND_MISSION_ZIP, imported.kind)
        assertEquals("Uneasy 4", imported.displayName)
        assertEquals("d2", imported.game)
        assertEquals("levels", imported.category)
        assertEquals("stored_zip", imported.importMode)
        assertTrue(imported.isLevel)

        val reloaded = ModManager(filesDir).listMods().single()
        assertEquals(ModManager.MOD_KIND_MISSION_ZIP, reloaded.kind)
        assertEquals("Uneasy 4", reloaded.missionTitle)

        val details = ModManager(filesDir).getModDetails(reloaded, File(filesDir, "sets/default"))
        assertNotNull(details.missionZip)
        assertEquals("Uneasy 4", details.missionZip!!.mission.displayName)
        assertEquals(3, details.missionZip.constituents.size)
        assertTrue(details.categories.any { it.label == "Mission descriptor" })
        assertTrue(details.categories.any { it.label == "Mission assets" })
        assertTrue(details.categories.any { it.label == "Bundled mod archive" })
    }

    @Test
    fun importingFromAnOlderManagerKeepsOtherImportsAndToggles() {
        val root = temporaryFolder.newFolder()
        val first = ModManager(root)
        val second = ModManager(root)
        requireNotNull(first.importMissionZipFile(createMissionZip(), "First.zip"))
        first.setEnabled("First.zip", false)
        requireNotNull(second.importMissionZipFile(createMissionZip(), "Second.zip"))
        val stored = ModManager(root).listMods()
        assertEquals(listOf("First.zip", "Second.zip"), stored.map { it.filename })
        assertFalse(stored.first().enabled)
    }

    @Test
    fun cancelledReplacementKeepsTheExistingLevelPackAndCache() {
        val root = temporaryFolder.newFolder()
        val manager = ModManager(root)
        val name = "Campaign.7z"
        val previous = requireNotNull(manager.importMissionZipFile(createMission7z(), name))
        val store = manager.extractionStore()
        val before = requireNotNull(store.freshRecord(name))
        val incoming = createMission7z()
        assertTrue(incoming.setLastModified(before.ownerLastModifiedMs + 5000))

        assertThrows(CancellationException::class.java) {
            manager.importMissionZipFileMovingSource(incoming, name) { progress ->
                if (progress.bytesDone > 0) throw CancellationException()
            }
        }

        assertTrue(incoming.isFile)
        assertEquals(listOf(previous), ModManager(root).listMods())
        assertEquals(before, store.freshRecord(name))
        assertTrue(File(before.rootDir, "missions/Seven.hog").isFile)
    }

    @Test
    fun failedCacheManifestUpdateKeepsThePublishedPackAndItsRecord() {
        val root = temporaryFolder.newFolder()
        val manager = ModManager(root)
        val name = "Campaign.7z"
        val previous = requireNotNull(manager.importMissionZipFile(createMission7z(), name))
        val store = manager.extractionStore()
        val before = requireNotNull(store.freshRecord(name))
        val manifest = File(before.rootDir.parentFile, "manifest.json")
        val savedManifest = File(root, "previous.json")
        check(manifest.renameTo(savedManifest))
        check(manifest.mkdir())
        val incoming = createD2xxlModFolderMission7z()

        assertThrows(IllegalStateException::class.java) {
            manager.importMissionZipFileMovingSource(incoming, name)
        }

        assertTrue(incoming.isFile)
        assertTrue(manifest.delete())
        assertTrue(savedManifest.renameTo(manifest))
        assertEquals(listOf(previous), ModManager(root).listMods())
        assertEquals(before, store.freshRecord(name))
        assertEquals(
            setOf(name, "manifest.json"),
            before.rootDir.parentFile!!
                .list()!!
                .toSet(),
        )
    }

    @Test
    fun replacingACachedArchiveWithAStoredZipRetiresOnlyItsCache() {
        val root = temporaryFolder.newFolder()
        val manager = ModManager(root)
        val name = "Campaign.zip"
        val store = manager.extractionStore()
        requireNotNull(manager.importMissionZipFile(createLargePreambleMissionZip(), name))
        val oldCache = requireNotNull(store.freshRecord(name)).rootDir
        requireNotNull(manager.importMissionZipFile(createMission7z(), "Second.7z"))
        val second = requireNotNull(store.freshRecord("Second.7z"))

        val replacement = requireNotNull(manager.importMissionZipFile(createMissionZip(), name))

        assertEquals("stored_zip", replacement.importMode)
        assertFalse(oldCache.exists())
        assertNull(store.freshRecord(name))
        assertEquals(second, store.freshRecord("Second.7z"))
    }

    @Test
    fun failedManifestUpdateKeepsThePreviousArchiveAndDownload() {
        val root = temporaryFolder.newFolder()
        val manager = ModManager(root)
        val destination = manager.modFile("Previous.zip")
        destination.writeText("previous")
        val incoming = createMissionZip()
        val original = incoming.readBytes()
        val manifest = manager.modFile("mod_manifest.json")
        check(manifest.mkdir())

        val result = runCatching { manager.importMissionZipFileMovingSource(incoming, destination.name) }
        assertTrue(result.isFailure)
        assertTrue(manifest.isDirectory)
        assertTrue(incoming.isFile && incoming.readBytes().contentEquals(original))
        assertEquals("previous", destination.readText())
        assertTrue(manager.listMods().isEmpty())
    }

    @Test
    fun movingBetweenTiedRanksKeepsHiddenEntriesInPlace() {
        val root = temporaryFolder.newFolder()
        val manager = ModManager(root)
        val names = listOf("First.zip", "Hidden.zip", "Last.zip")
        for (name in names) requireNotNull(manager.importMissionZipFile(createMissionZip(), name))
        val manifest = manager.modFile("mod_manifest.json")
        val json = JSONObject(manifest.readText())
        for (index in names.indices) json.getJSONArray("mods").getJSONObject(index).put("order", 4)
        manifest.writeText(json.toString())
        manager.swapOrder("First.zip", "Last.zip")
        val ordered = ModManager(root).listMods()
        assertEquals(names.reversed(), ordered.map { it.filename })
        assertEquals(listOf(0, 1, 2), ordered.map { it.order })

        manager.moveToFront("First.zip")
        manager.moveToFront("missing.zip")
        manager.moveToFront("First.zip")
        assertEquals(listOf("First.zip", "Last.zip", "Hidden.zip"), ModManager(root).listMods().map { it.filename })
    }

    @Test
    fun levelAndModOrderingCanBeChangedWithinSeparateChooserGroups() {
        val filesDir = temporaryFolder.newFolder()
        val manager = ModManager(filesDir)
        val firstLevel = requireNotNull(manager.importMissionZipFile(createMissionZip(), "First.zip"))
        val secondLevel = requireNotNull(manager.importMissionZipFile(createMissionZip(), "Second.zip"))

        manager.swapOrder(secondLevel.filename, firstLevel.filename)

        val reordered = manager.listMods()
        assertEquals(listOf("Second.zip", "First.zip"), reordered.map { it.filename })
        assertTrue(reordered.all { it.isLevel })
    }

    @Test
    fun missionZipActivePathMountsAtMissions() {
        val filesDir = temporaryFolder.newFolder()

        val imported = ModManager(filesDir).importMissionZipFile(createMissionZip(), "Uneasy4.zip")
        assertNotNull(imported)

        ModManager(filesDir).writeEnabledModPaths("d2", includeD1MissionZipsForD2 = false)

        val pathFile = File(filesDir, "d2x-redux/.active_mod_paths")
        val lines = pathFile.readLines()
        assertDescriptorOnlySession(lines)
        assertTrue(contextMounts(filesDir, "d2").any { it.endsWith("missions/Uneasy4.dxa") })

        val stageDir = File(filesDir, "mods/.extracted_mission_zips/Uneasy4.zip/missions")
        assertTrue(File(stageDir, "Uneasy4.mn2").isFile)
        assertTrue(File(stageDir, "Uneasy4.hog").isFile)
        assertTrue(File(stageDir, "Uneasy4.dxa").isFile)

        ModManager(filesDir).writeEnabledModPaths("d1")
        assertFalse(File(filesDir, "d1x-redux/.active_mod_paths").exists())
    }

    @Test
    fun missionSevenZipImportsAndStagesAtMissions() {
        val filesDir = temporaryFolder.newFolder()

        val imported = ModManager(filesDir).importMissionZipFile(createMission7z(), "SevenPack.7z")
        assertNotNull(imported)
        imported!!
        assertEquals("Seven Pack", imported.displayName)
        assertEquals("extracted_bundle", imported.importMode)

        ModManager(filesDir).writeEnabledModPaths("d2", includeD1MissionZipsForD2 = false)

        val pathFile = File(filesDir, "d2x-redux/.active_mod_paths")
        val lines = pathFile.readLines()
        assertDescriptorOnlySession(lines)
        assertTrue(contextMounts(filesDir, "d2").any { it.endsWith("missions/Seven.dxa") })

        val stageDir = File(filesDir, "mods/.extracted_mission_zips/SevenPack.7z/missions")
        assertTrue(File(stageDir, "Seven.mn2").isFile)
        assertTrue(File(stageDir, "Seven.hog").isFile)
        assertTrue(File(stageDir, "Seven.dxa").isFile)
        val storedArchive = File(filesDir, "mods/SevenPack.7z")
        assertTrue(storedArchive.isFile)
        assertTrue(requireNotNull(MissionZip.inspect(storedArchive)).constituents.any { it.path.startsWith("cache/") })
        assertTrue(File(filesDir, "mods/.extracted_mission_zips/SevenPack.7z/docs/readme.txt").isFile)
        assertFalse(File(filesDir, "mods/.extracted_mission_zips/SevenPack.7z/cache").exists())
        val compatibility = ModManager(filesDir).checkEnabledModCompatibility("d2", File(filesDir, "set"))
        assertTrue(compatibility.toUserMessage(), compatibility.ok)
    }

    @Test
    fun extensionlessSevenZipOwnerUsesSignatureForCompatibility() {
        val filesDir =
            kotlin.io.path
                .createTempDirectory("mission-7z-extensionless")
                .toFile()
        val manager = ModManager(filesDir)
        val imported = requireNotNull(manager.importMissionZipFile(createMission7z(), "ExtensionlessOwner"))
        assertEquals("extracted_bundle", imported.importMode)
        assertEquals("ExtensionlessOwner", imported.filename)
        val compatibility = manager.checkEnabledModCompatibility("d2", File(filesDir, "set"))
        assertTrue(compatibility.toUserMessage(), compatibility.ok)
        manager.writeEnabledModPaths("d2", includeD1MissionZipsForD2 = false)
        assertTrue(contextMounts(filesDir, "d2").any { it.endsWith("missions/Seven.dxa") })
    }

    @Test
    fun malformedExtendedD2xxlHogDoesNotPublishAnImport() {
        val filesDir = temporaryFolder.newFolder()

        assertEquals(null, ModManager(filesDir).importMissionZipFile(createExtendedD2xxlMission7z(), "Extended.7z"))
        assertTrue(ModManager(filesDir).listMods().isEmpty())
    }

    @Test
    fun missionSevenZipDetailsRepairStaleExtractionRecord() {
        val filesDir = temporaryFolder.newFolder()
        val manager = ModManager(filesDir)
        val imported = requireNotNull(manager.importMissionZipFile(createMission7z(), "SevenPack.7z"))
        val modFile = File(filesDir, "mods/SevenPack.7z")
        val store = MissionZipExtractionStore(filesDir)
        val original = requireNotNull(store.freshRecord(modFile.name, modFile))
        assertTrue(modFile.setLastModified(original.ownerLastModifiedMs + 2_000L))
        assertEquals(null, store.freshRecord(modFile.name, modFile))

        val details = manager.getModDetails(imported, File(filesDir, "sets/default"))

        assertTrue(details.problems.joinToString(), details.problems.isEmpty())
        assertNotNull(details.missionZip)
        assertNotNull(details.missionZipExtraction)
        assertNotNull(store.freshRecord(modFile.name, modFile))
    }

    @Test
    fun missionRarUsesStructuredNativeBackendOrFailsClosed() {
        val configuredFixture = System.getProperty("dxx.reetusRarFixture")?.takeIf { it.isNotBlank() }
        val source = resolveReetusFixture(gameDataFixtures, configuredFixture)
        assumeTrue("reetus.rar fixture is available", source.isFile)
        val filesDir = temporaryFolder.newFolder()

        val imported =
            try {
                ModManager(filesDir).importMissionZipFile(source, "reetus.rar")
            } catch (error: RarNativeBackendUnavailableException) {
                assertTrue(error.message.orEmpty().contains("native RAR backend is unavailable"))
                assertFalse(File(filesDir, "mods/reetus.rar").exists())
                return
            }

        assertNotNull(imported)
        assertTrue(requireNotNull(MissionZip.inspect(source)).constituents.all { it.compressedSizeBytes == null })
        imported!!
        assertEquals("reetus mission", imported.displayName)
        assertEquals("d1", imported.game)
        assertEquals("extracted_bundle", imported.importMode)

        ModManager(filesDir).writeEnabledModPaths("d1")

        val pathFile = File(filesDir, "d1x-redux/.active_mod_paths")
        val lines = pathFile.readLines()
        assertDescriptorOnlySession(lines)

        val stageDir = File(filesDir, "mods/.extracted_mission_zips/reetus.rar/missions")
        assertTrue(File(stageDir, "reetus.MSN").isFile)
        assertTrue(File(stageDir, "reetus.hog").isFile)
    }

    @Test
    fun configuredRarFixtureMustExist() {
        val root = temporaryFolder.root
        val missing = File(root, "missing.rar")

        assertThrows(IllegalArgumentException::class.java) {
            resolveReetusFixture(root, missing.absolutePath)
        }
    }

    @Test
    fun d1MsnMissionZipStagesForD1AndD2Engine() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(createTrine2StyleMissionZip(), "trine2.zip")
        assertNotNull(imported)
        assertEquals("d1", imported!!.game)
        assertEquals("Trine - Episode 2", imported.displayName)

        manager.writeEnabledModPaths("d2")
        val d2PathFile = File(filesDir, "d2x-redux/.active_mod_paths")
        val d2Lines = d2PathFile.readLines()
        assertEquals(1, d2Lines.size)
        assertDescriptorOnlySession(d2Lines)

        val d2StageDir = File(filesDir, "mods/.extracted_mission_zips/trine2.zip/missions")
        assertTrue(File(d2StageDir, "trine2.msn").isFile)
        val d2Hog = File(d2StageDir, "trine2.hog")
        assertTrue(d2Hog.isFile)
        assertHogHasEntry(d2Hog, "e2m1.dtx")
        assertHogHasEntry(d2Hog, "e2m1.pg1")
        assertD1CustomPig1Counts(d2Hog, "e2m1.dtx", bitmaps = 1, sounds = 1)

        manager.writeEnabledModPaths("d1")
        val d1PathFile = File(filesDir, "d1x-redux/.active_mod_paths")
        val d1Lines = d1PathFile.readLines()
        assertEquals(1, d1Lines.size)
        assertDescriptorOnlySession(d1Lines)

        val d1StageDir = File(filesDir, "mods/.extracted_mission_zips/trine2.zip/missions")
        assertTrue(File(d1StageDir, "trine2.msn").isFile)
        val d1Hog = File(d1StageDir, "trine2.hog")
        assertTrue(d1Hog.isFile)
        assertHogHasEntry(d1Hog, "e2m1.dtx")
        assertHogHasEntry(d1Hog, "e2m1.pg1")
        assertD1CustomPig1Counts(d1Hog, "e2m1.dtx", bitmaps = 1, sounds = 1)
    }

    @Test
    fun d1MsnMissionZipCanBeHiddenFromD2EngineWhenD1InD2IsNotReady() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(createTrine2StyleMissionZip(), "trine2.zip")
        assertNotNull(imported)
        assertEquals("d1", imported!!.game)

        manager.writeEnabledModPaths("d2", includeD1MissionZipsForD2 = false)

        assertFalse(File(filesDir, "d2x-redux/.active_mod_paths").exists())
        assertFalse(File(filesDir, "mods/.extracted_mission_zips/trine2.zip").exists())

        manager.writeEnabledModPaths("d1")

        val d1PathFile = File(filesDir, "d1x-redux/.active_mod_paths")
        val d1Lines = d1PathFile.readLines()
        assertEquals(1, d1Lines.size)
        assertDescriptorOnlySession(d1Lines)
    }

    @Test
    fun missionZipWithOggSongListRequestsMissionSoundtrack() {
        val filesDir = temporaryFolder.newFolder()

        val imported = ModManager(filesDir).importMissionZipFile(createMissionZipWithDxaMusic(), "Uneasy4.zip")
        assertNotNull(imported)

        assertTrue(ModManager(filesDir).hasEnabledMissionZipSoundtrack("d2"))
        assertFalse(ModManager(filesDir).hasEnabledMissionZipSoundtrack("d1"))
    }

    @Test
    fun missionZipWithMixedMidiAndOggRequestsMissionSoundtrack() {
        val filesDir = temporaryFolder.newFolder()

        val imported = ModManager(filesDir).importMissionZipFile(createMissionZipWithMixedSoundtrack(), "Mixed.zip")
        assertNotNull(imported)

        assertTrue(ModManager(filesDir).hasEnabledMissionZipSoundtrack("d2"))
    }

    @Test
    fun missionZipWithTopLevelHmpSongListStagesDescentSongAlias() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(createObsidianStyleMissionZip(), "Obsidian.zip")
        assertNotNull(imported)

        assertTrue(manager.hasEnabledMissionZipSoundtrack("d2"))
        manager.writeEnabledModPaths("d2")

        val stageRoot = File(filesDir, "mods/.extracted_mission_zips/Obsidian.zip")
        assertTrue(File(stageRoot, "obsidian.sng").isFile)
        assertFalse(File(stageRoot, "missions/obsidian.sng").exists())
        assertTrue(File(stageRoot, "loose.ogg").isFile)
        assertFalse(File(stageRoot, "missions/loose.ogg").exists())
        assertEquals(
            "descent.hmp\nbriefing.hmp\ngame01.hmp\nloose.ogg\n",
            File(stageRoot, "descent.sng").readText(),
        )
        assertTrue(File(stageRoot, "missions/obsidian.mn2").isFile)
        assertTrue(File(stageRoot, "missions/obsidian.hog").isFile)

        val details = manager.getModDetails(imported!!, File(filesDir, "sets/default"))
        assertTrue(details.notes.any { it == "Includes a mission song list" })
        assertTrue(details.notes.any { it.contains("Robot data patch") || it.contains("robot data patch") })
        assertTrue(details.notes.any { it.contains("Texture override") || it.contains("texture override") })
    }

    @Test
    fun d2xxlMissionModSongListStagesDescentSongAliasWithoutRepackingArchive() {
        val filesDir = temporaryFolder.newFolder()
        val archive = createD2xxlModFolderMission7z()
        val originalSize = archive.length()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(archive, "Pluton2.7z")
        assertNotNull(imported)
        manager.writeEnabledModPaths("d2")

        val extractedRoot = File(filesDir, "mods/.extracted_mission_zips/Pluton2.7z")
        assertEquals("game01.hmp\n", File(extractedRoot, "descent.sng").readText())
        assertEquals("game01.hmp\n", File(extractedRoot, "mods/pluton2/descent.sng").readText())
        assertTrue(File(extractedRoot, "mods/pluton2/pluton2.s22").isFile)
        assertEquals(originalSize, archive.length())

        val reloadedStore = ModManager(filesDir).extractionStore()
        val record =
            requireNotNull(reloadedStore.reusableRecord(imported!!.filename, manager.modFile(imported.filename)))
        assertEquals(
            "mods/pluton2/descent.sng",
            record.files.single { it.relativePath == "descent.sng" }.sourceEntryPath,
        )
        val catalog = manager.buildMissionLaunchCatalog("d2")
        val mission = catalog.missions.single().key
        val songList = catalog.resourcesFor(mission).single { it.virtualPath == "descent.sng" }
        assertEquals(setOf(mission), songList.missions)
        assertTrue(catalog.resourcesFor(null).isEmpty())
    }

    @Test
    fun rebirthMissionZipKeepsExistingMissionsDirectory() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(createEnemyWithinStyleMissionZip(), "ewithin-rebirth.zip")
        assertNotNull(imported)

        manager.writeEnabledModPaths("d2")

        val pathFile = File(filesDir, "d2x-redux/.active_mod_paths")
        val lines = pathFile.readLines()
        assertDescriptorOnlySession(lines)
        assertTrue(contextMounts(filesDir, "d2").any { it.endsWith("/ewithin.dxa") })

        val stageRoot = File(filesDir, "mods/.extracted_mission_zips/ewithin-rebirth.zip")
        assertTrue(File(stageRoot, "ewithin.dxa").isFile)
        assertTrue(File(stageRoot, "missions/ewithin.mn2").isFile)
        assertTrue(File(stageRoot, "missions/ewithin.hog").isFile)
        assertFalse(File(stageRoot, "missions/missions/ewithin.mn2").exists())

        val details = manager.getModDetails(imported!!, File(filesDir, "sets/default"))
        assertTrue(details.notes.any { it.startsWith("ewithin.dxa contents:") })
    }

    @Test
    fun parentMissionZipImportsRebirthChild() {
        val filesDir = temporaryFolder.newFolder()

        val imported = ModManager(filesDir).importMissionZipFile(createEnemyWithinParentZip(), "ewithin-versions.zip")

        assertNotNull(imported)
        imported!!
        assertEquals("ewithin-rebirth.zip", imported.filename)
        assertEquals("Descent: The Enemy Within", imported.displayName)
        assertTrue(File(filesDir, "mods/ewithin-rebirth.zip").isFile)
        assertFalse(File(filesDir, "mods/ewithin-xl.zip").exists())
    }

    @Test
    fun parentMissionZipUsesSharedDosOverD2xPrecedence() {
        val filesDir = temporaryFolder.newFolder()

        val imported =
            ModManager(filesDir).importMissionZipFile(
                createMissionVariantParentZip("ewithin-d2x.zip", "ewithin-dos.zip"),
                "ewithin-versions.zip",
            )

        assertNotNull(imported)
        assertEquals("ewithin-dos.zip", imported!!.filename)
        assertTrue(File(filesDir, "mods/ewithin-dos.zip").isFile)
        assertFalse(File(filesDir, "mods/ewithin-d2x.zip").exists())
    }

    @Test
    fun parentMissionZipRejectsUnsupportedXlOnlyChild() {
        val filesDir = temporaryFolder.newFolder()

        val imported =
            ModManager(filesDir).importMissionZipFile(
                createMissionVariantParentZip("ewithin-xl.zip"),
                "ewithin-versions.zip",
            )

        assertNull(imported)
        assertFalse(File(filesDir, "mods/ewithin-xl.zip").exists())
    }

    @Test
    fun invalidNestedMissionDoesNotReplacePriorArchive() {
        val filesDir = temporaryFolder.newFolder()
        val modsDir = File(filesDir, "mods").also { it.mkdirs() }
        val prior = File(modsDir, "ewithin-rebirth.zip").apply { writeText("prior archive") }
        val parent = temporaryFolder.newMissionArchive()
        ZipOutputStream(parent.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("ewithin-rebirth.zip"))
            zip.write(
                createZipBytes { child ->
                    child.putNextEntry(ZipEntry("readme.txt"))
                    child.write("not a mission archive".toByteArray())
                    child.closeEntry()
                },
            )
            zip.closeEntry()
        }

        val imported = ModManager(filesDir).importMissionZipFile(parent, "ewithin-versions.zip")

        assertNull(imported)
        assertEquals("prior archive", prior.readText())
        assertTrue(modsDir.listFiles().orEmpty().none { it.name.contains("nested-import") })
    }

    @Test
    fun parentMissionZipRejectsAmbiguousHighestPreference() {
        val filesDir = temporaryFolder.newFolder()

        val imported =
            ModManager(filesDir).importMissionZipFile(
                createMissionVariantParentZip("first-rebirth.zip", "second-rebirth.zip", "ewithin-dos.zip"),
                "ewithin-versions.zip",
            )

        assertNull(imported)
        assertFalse(File(filesDir, "mods/first-rebirth.zip").exists())
        assertFalse(File(filesDir, "mods/second-rebirth.zip").exists())
    }

    @Test
    fun parentMissionZipExtractsLargeRebirthChildDurably() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported =
            manager.importMissionZipFile(
                createEnemyWithinParentZip(largeRebirthChild = true),
                "ewithin-versions.zip",
            )

        assertNotNull(imported)
        imported!!
        assertEquals("ewithin-rebirth.zip", imported.filename)
        assertEquals("extracted_bundle", imported.importMode)

        val extractedRoot = File(filesDir, "mods/.extracted_mission_zips/ewithin-rebirth.zip")
        assertTrue(File(extractedRoot, "ewithin.dxa").isFile)
        assertTrue(File(extractedRoot, "missions/ewithin.mn2").isFile)
        assertTrue(File(extractedRoot, "missions/ewithin.hog").isFile)

        manager.writeEnabledModPaths("d2")
        val lines = File(filesDir, "d2x-redux/.active_mod_paths").readLines()
        assertDescriptorOnlySession(lines)
        assertTrue(contextMounts(filesDir, "d2").any { it.endsWith("/ewithin.dxa") })
    }

    @Test
    fun largeMissionZipImportsDurableExtractionAndDeletesWithOwner() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(createLargePreambleMissionZip(), "LargeMission.zip")

        assertNotNull(imported)
        imported!!
        assertEquals("extracted_bundle", imported.importMode)

        val extractedRoot = File(filesDir, "mods/.extracted_mission_zips/LargeMission.zip")
        assertTrue(File(extractedRoot, "missions/Uneasy4.hog").isFile)
        assertTrue(File(extractedRoot, "missions/Uneasy4.mn2").isFile)

        val modFile = File(filesDir, "mods/LargeMission.zip")
        val scan = MissionZip.inspect(modFile)
        assertNotNull(scan)
        val target =
            LevelMetadataTargets
                .missionZipTargets(modFile.absolutePath, File(filesDir, "sets/default"), scan!!)
                .single()
        assertEquals(File(extractedRoot, "missions").absolutePath, target.sourcePath)
        assertEquals(null, target.archivePath)
        assertEquals(listOf("Uneasy4.hog"), target.hogFiles)

        val descriptorTarget =
            LevelMetadataTargets.zipConstituent(
                modFile.absolutePath,
                File(filesDir, "sets/default"),
                scan.constituents.single { it.name == "Uneasy4.mn2" },
            )
        assertNotNull(descriptorTarget)
        descriptorTarget!!
        assertEquals("mission_files", descriptorTarget.sourceType)
        assertEquals(File(extractedRoot, "missions").absolutePath, descriptorTarget.sourcePath)
        assertEquals(null, descriptorTarget.archivePath)
        assertEquals(listOf("Uneasy4.hog"), descriptorTarget.hogFiles)

        val hogFile = File(extractedRoot, "missions/Uneasy4.hog")
        val hogTarget =
            LevelMetadataTargets.zipConstituent(
                modFile.absolutePath,
                File(filesDir, "sets/default"),
                scan.constituents.single { it.name == "Uneasy4.hog" },
                GameFileMetadata.summarizeLocalFile(hogFile),
            )
        assertNotNull(hogTarget)
        hogTarget!!
        assertEquals("mission_files", hogTarget.sourceType)
        assertEquals(File(extractedRoot, "missions").absolutePath, hogTarget.sourcePath)
        assertEquals(null, hogTarget.archivePath)
        assertEquals(listOf("Uneasy4.hog"), hogTarget.hogFiles)

        manager.writeEnabledModPaths("d2")
        val lines = File(filesDir, "d2x-redux/.active_mod_paths").readLines()
        assertDescriptorOnlySession(lines)

        manager.deleteMod(imported.filename)
        assertFalse(File(filesDir, "mods/LargeMission.zip").exists())
        assertFalse(extractedRoot.exists())
    }

    @Test
    fun fileSetMissionMetadataUsesItsDurableExtraction() {
        val filesDir = temporaryFolder.newFolder()
        val setDir = File(filesDir, "sets/default").apply { mkdirs() }
        val manager = ModManager(filesDir, setDir = setDir)
        val imported = requireNotNull(manager.importMissionZipFile(createLargePreambleMissionZip(), "Large.zip"))
        val modFile = manager.modFile(imported.filename)
        val scan = requireNotNull(MissionZip.inspect(modFile))

        val target = LevelMetadataTargets.missionZipTargets(modFile.absolutePath, setDir, scan).single()

        val extractedRoot = File(setDir, ".content/mod_support/mods/.extracted_mission_zips/Large.zip")
        assertEquals(File(extractedRoot, "missions").absolutePath, target.sourcePath)
        val store = manager.extractionStore()
        val linked = store.linkedFilesByAbsolutePath().values
        assertTrue(linked.isNotEmpty())
        assertTrue(linked.all { it.ownerFile == modFile && it.sourceExists })
        assertNotNull(store.reusableRecord(imported.filename))
        assertTrue(store.pruneMissingOwners().isEmpty())

        assertEquals(null, target.archivePath)
    }

    @Test
    fun changedArchiveDoesNotLaunchStaleExtraction() {
        val filesDir = temporaryFolder.newFolder()

        val manager = ModManager(filesDir)
        val imported = manager.importMissionZipFile(createLargePreambleMissionZip(), "LargeMission.zip")

        assertNotNull(imported)
        imported!!
        assertEquals("extracted_bundle", imported.importMode)

        val modFile = File(filesDir, "mods/LargeMission.zip")
        val originalLength = modFile.length()
        val originalLastModified = modFile.lastModified()
        RandomAccessFile(modFile, "rw").use {
            it.setLength(0)
            it.write(byteArrayOf(1, 2, 3, 4))
            it.setLength(originalLength)
        }
        assertTrue(modFile.setLastModified(originalLastModified + 2000))

        assertThrows(Exception::class.java) { manager.writeEnabledModPaths("d2") }
        val extractedRoot = File(filesDir, "mods/.extracted_mission_zips/LargeMission.zip")
        assertTrue(extractedRoot.isDirectory)
        assertEquals(null, MissionZipExtractionStore(filesDir).freshRecord(modFile.name, modFile))
        val activePaths = File(filesDir, "d2x-redux/.active_mod_paths")
        assertTrue(!activePaths.exists() || extractedRoot.absolutePath !in activePaths.readLines())
    }

    @Test
    fun durableExtractionReportsDeterminateProgress() {
        val filesDir = temporaryFolder.newFolder()
        val source = createLargePreambleMissionZip()
        val scan = MissionZip.inspect(source)
        assertNotNull(scan)

        val events = mutableListOf<Triple<Long, Long, String>>()
        extractZipToRoot(source, File(filesDir, "extracted"), scan!!) { done, total, path ->
            events += Triple(done, total, path)
        }

        assertTrue(events.any { it.second > 0L })
        assertTrue(events.any { it.third.endsWith("Uneasy4.hog") })
        assertEquals(events.last().second, events.last().first)
    }

    @Test
    fun movingMissionZipImportDoesNotKeepScratchCopy() {
        val filesDir = temporaryFolder.newFolder()
        val scratchDir = File(filesDir, "mission_zip_batch_cache").apply { mkdirs() }
        val source = File(scratchDir, "LargeMission.zip")
        val temp = createLargePreambleMissionZip()
        temp.copyTo(source, overwrite = true)
        temp.delete()

        val imported = ModManager(filesDir).importMissionZipFileMovingSource(source, "LargeMission.zip")

        assertNotNull(imported)
        imported!!
        assertEquals("extracted_bundle", imported.importMode)
        assertFalse(source.exists())
        assertTrue(File(filesDir, "mods/LargeMission.zip").isFile)
        assertTrue(File(filesDir, "mods/.extracted_mission_zips/LargeMission.zip/missions/Uneasy4.hog").isFile)
    }

    @Test
    fun missionZipWithLargeNestedHogImportsDurableExtraction() {
        val filesDir = temporaryFolder.newFolder()
        val source = createLargeNestedHogMissionZip()
        assertTrue(source.length() <= MissionZip.DURABLE_EXTRACT_THRESHOLD_BYTES)

        val imported = ModManager(filesDir).importMissionZipFile(source, "LargeInnerHog.zip")

        assertNotNull(imported)
        imported!!
        assertEquals("extracted_bundle", imported.importMode)
        assertTrue(File(filesDir, "mods/.extracted_mission_zips/LargeInnerHog.zip/missions/Uneasy4.hog").isFile)
    }

    private fun assertDescriptorOnlySession(paths: List<String>) {
        assertEquals(1, paths.size)
        assertEquals("discovery", File(paths.single()).name)
        val files = File(paths.single()).walkTopDown().filter { it.isFile }.toList()
        assertTrue(files.isNotEmpty())
        assertTrue(files.all { GameFileFormats.isMissionDescriptor(it.name) })
    }

    private fun contextMounts(
        filesDir: File,
        game: String,
    ): List<String> {
        val gameDir = if (game == "d1") "d1x-redux" else "d2x-redux"
        val entries =
            org.json
                .JSONObject(
                    File(filesDir, "$gameDir/.mission_assets.json").readText(),
                ).getJSONArray("entries")
        return (0 until entries.length()).flatMap { index ->
            val paths = entries.getJSONObject(index).getJSONArray("mounts")
            (0 until paths.length()).map { paths.getString(it).replace('\\', '/') }
        }
    }

    private fun createMissionZip(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("Uneasy4.dxa"))
            zip.write(byteArrayOf(1, 2, 3, 4))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.hog"))
            zip.write(createHogBytes("Uneasy4.rl2" to ByteArray(1)))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.mn2"))
            zip.write(
                """
                name = Uneasy 4
                type = normal
                num_levels = 1
                Uneasy4.rl2
                """.trimIndent().toByteArray(),
            )
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createExtendedD2xxlMission7z(): File {
        val archive = temporaryFolder.newMissionArchive(".7z")
        SevenZOutputFile(archive).use { sevenZ ->
            sevenZ.writeEntry("Extended.hog", "D2Xextended".toByteArray(Charsets.US_ASCII))
            sevenZ.writeEntry(
                "Extended.mn2",
                "name = Extended\nnum_levels = 1\nlevel01.rl2\n".toByteArray(),
            )
        }
        return archive
    }

    private fun createMission7z(): File {
        val archive = temporaryFolder.newMissionArchive(".7z")
        SevenZOutputFile(archive).use { sevenZ ->
            sevenZ.writeEntry("cache/lightmaps/seven.lmap5", ByteArray(1024))
            sevenZ.writeEntry("docs/readme.txt", "Original download documentation".toByteArray())
            sevenZ.writeEntry("Seven.dxa", createZipBytes {})
            sevenZ.writeEntry("Seven.hog", createHogBytes("seven01.rl2" to ByteArray(1)))
            sevenZ.writeEntry("Seven.mn2", "name = Seven Pack\nnum_levels = 1\nseven01.rl2\n".toByteArray())
        }
        return archive
    }

    private fun createD2xxlModFolderMission7z(): File {
        val archive = temporaryFolder.newMissionArchive(".7z")
        SevenZOutputFile(archive).use { sevenZ ->
            sevenZ.writeEntry("missions/single/pluton2.hog", createHogBytes("level01.rl2" to ByteArray(1)))
            sevenZ.writeEntry(
                "missions/single/pluton2.mn2",
                "name = Pluton 2\nnum_levels = 1\nlevel01.rl2\n".toByteArray(),
            )
            sevenZ.writeEntry("mods/pluton2/descent.sng", "game01.hmp\n".toByteArray())
            sevenZ.writeEntry("mods/pluton2/pluton2.s22", ByteArray(32))
        }
        return archive
    }

    private fun SevenZOutputFile.writeEntry(
        name: String,
        bytes: ByteArray,
    ) {
        val entry =
            SevenZArchiveEntry().apply {
                this.name = name
                size = bytes.size.toLong()
            }
        putArchiveEntry(entry)
        write(bytes)
        closeArchiveEntry()
    }

    private fun createLargeNestedHogMissionZip(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.setLevel(Deflater.BEST_SPEED)
            zip.putNextEntry(ZipEntry("Uneasy4.hog"))
            val buffer = ByteArray(1024 * 1024)
            val chunks = (MissionZip.SMALL_NESTED_ARCHIVE_LIMIT_BYTES / buffer.size).toInt() + 1
            val dataBytes = chunks * buffer.size
            zip.write("DHF".toByteArray(Charsets.US_ASCII))
            zip.write(fixedName("Uneasy4.rl2", 13))
            zip.write(leInt(dataBytes))
            repeat(chunks) {
                zip.write(buffer)
            }
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.mn2"))
            zip.write(
                """
                name = Uneasy 4
                type = normal
                num_levels = 1
                Uneasy4.rl2
                """.trimIndent().toByteArray(),
            )
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createLargePreambleMissionZip(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        RandomAccessFile(zipFile, "rw").use { it.setLength(MissionZip.DURABLE_EXTRACT_THRESHOLD_BYTES + 1L) }
        FileOutputStream(zipFile, true).use { output ->
            output.write(
                createZipBytes {
                    it.putNextEntry(ZipEntry("Uneasy4.hog"))
                    it.write(createHogBytes("Uneasy4.rl2" to ByteArray(12)))
                    it.closeEntry()

                    it.putNextEntry(ZipEntry("Uneasy4.mn2"))
                    it.write("name = Uneasy 4\nnum_levels = 1\nUneasy4.rl2\n".toByteArray())
                    it.closeEntry()
                },
            )
        }
        return zipFile
    }

    private fun createTrine2StyleMissionZip(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("trine2.hog"))
            zip.write(
                createHogBytes(
                    "e2m1.rdl" to ByteArray(12),
                    "e2m1.pg1" to createD1PogLikeTextureBytes(),
                    "e2m1.dtx" to createD1CustomTextureBytes(),
                ),
            )
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("trine2.msn"))
            zip.write(
                """
                name = Trine - Episode 2
                type = normal
                num_levels = 1
                e2m1.rdl
                custom_music = yes
                custom_textures = yes
                """.trimIndent().toByteArray(),
            )
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createEnemyWithinParentZip(largeRebirthChild: Boolean = false): File {
        val zipFile = temporaryFolder.newMissionArchive()
        val rebirthBytes =
            if (largeRebirthChild) {
                createLargePreambleZipBytes { writeEnemyWithinStyleEntries(it) }
            } else {
                createZipBytes { writeEnemyWithinStyleEntries(it) }
            }
        val xlBytes =
            createZipBytes {
                it.putNextEntry(ZipEntry("xl.txt"))
                it.write("not the package we want".toByteArray())
                it.closeEntry()
            }
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("ewithin-xl.zip"))
            zip.write(xlBytes)
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("ewithin-rebirth.zip"))
            zip.write(rebirthBytes)
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createMissionVariantParentZip(vararg childNames: String): File {
        val zipFile = temporaryFolder.newMissionArchive()
        val childBytes = createZipBytes { writeEnemyWithinStyleEntries(it) }
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for (childName in childNames) {
                zip.putNextEntry(ZipEntry(childName))
                zip.write(childBytes)
                zip.closeEntry()
            }
        }
        return zipFile
    }

    private fun createEnemyWithinStyleMissionZip(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip -> writeEnemyWithinStyleEntries(zip) }
        return zipFile
    }

    private fun writeEnemyWithinStyleEntries(zip: ZipOutputStream) {
        zip.putNextEntry(ZipEntry("ewithin.dxa"))
        zip.write(
            createZipBytes {
                it.putNextEntry(ZipEntry("descent.sng"))
                it.write("briefing.ogg\nendlevel.ogg\nlevel01.ogg\n".toByteArray())
                it.closeEntry()

                it.putNextEntry(ZipEntry("level01.ogg"))
                it.write(byteArrayOf(1, 2, 3, 4))
                it.closeEntry()

                it.putNextEntry(ZipEntry("descent2.ham"))
                it.write(byteArrayOf(5, 6, 7, 8))
                it.closeEntry()
            },
        )
        zip.closeEntry()

        zip.putNextEntry(ZipEntry("ewithin.txt"))
        zip.write("Enemy Within notes".toByteArray())
        zip.closeEntry()

        zip.putNextEntry(ZipEntry("missions/ewithin.hog"))
        zip.write(createHogBytes("level01.rl2" to ByteArray(12)))
        zip.closeEntry()

        zip.putNextEntry(ZipEntry("missions/ewithin.mn2"))
        zip.write(
            """
            name = Descent: The Enemy Within
            type = normal
            num_levels = 1
            level01.rl2
            """.trimIndent().toByteArray(),
        )
        zip.closeEntry()
    }

    private fun createObsidianStyleMissionZip(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("obsidian.hog"))
            zip.write(
                createHogBytes(
                    "game01.hmp" to ByteArray(16),
                    "obsidian.txb" to ByteArray(12),
                    "objec1.pcx" to ByteArray(20),
                    "argnentr.hxm" to ByteArray(24),
                    "argnentr.pog" to createPogBytes(),
                    "argnentr.rl2" to ByteArray(28),
                ),
            )
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("obsidian.mn2"))
            zip.write("name = Obsidian\nnum_levels = 1\nargnentr.rl2\n".toByteArray())
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("obsidian.sng"))
            zip.write("descent.hmp\nbriefing.hmp\ngame01.hmp\nloose.ogg\n".toByteArray())
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("loose.ogg"))
            zip.write(byteArrayOf(1, 2, 3, 4))
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createMissionZipWithDxaMusic(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("Uneasy4.dxa"))
            zip.write(
                createZipBytes {
                    it.putNextEntry(ZipEntry("descent.sng"))
                    it.write(
                        """
                        descent.hmp
                        briefing.hmp
                        endlevel.hmp
                        endgame.hmp
                        credits.hmp
                        Uneasy4.ogg
                        """.trimIndent().toByteArray(),
                    )
                    it.closeEntry()

                    it.putNextEntry(ZipEntry("Uneasy4.ogg"))
                    it.write(byteArrayOf(1, 2, 3, 4))
                    it.closeEntry()
                },
            )
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.hog"))
            zip.write(createHogBytes("Uneasy4.rl2" to ByteArray(1)))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.mn2"))
            zip.write("name = Uneasy 4\nnum_levels = 1\nUneasy4.rl2\n".toByteArray())
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createMissionZipWithMixedSoundtrack(): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("mixed.dxa"))
            zip.write(
                createZipBytes {
                    it.putNextEntry(ZipEntry("descent.sng"))
                    it.write("game01.hmp\nlevel02.ogg\n".toByteArray())
                    it.closeEntry()

                    it.putNextEntry(ZipEntry("game01.hmp"))
                    it.write(byteArrayOf(1, 2, 3, 4))
                    it.closeEntry()

                    it.putNextEntry(ZipEntry("level02.ogg"))
                    it.write(byteArrayOf(5, 6, 7, 8))
                    it.closeEntry()
                },
            )
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("mixed.hog"))
            zip.write(createHogBytes("level01.rl2" to ByteArray(12)))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("mixed.mn2"))
            zip.write("name = Mixed Music\nnum_levels = 1\nlevel01.rl2\n".toByteArray())
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createZipBytes(writeEntries: (ZipOutputStream) -> Unit): ByteArray =
        ByteArrayOutputStream().use { output ->
            ZipOutputStream(output).use(writeEntries)
            output.toByteArray()
        }

    private fun createLargePreambleZipBytes(writeEntries: (ZipOutputStream) -> Unit): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write(ByteArray((MissionZip.DURABLE_EXTRACT_THRESHOLD_BYTES + 1L).toInt()))
            output.write(createZipBytes(writeEntries))
            output.toByteArray()
        }

    private fun createHogBytes(vararg entries: Pair<String, ByteArray>): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write("DHF".toByteArray(Charsets.US_ASCII))
            entries.forEach { (name, data) ->
                output.write(fixedName(name, 13))
                output.write(leInt(data.size))
                output.write(data)
            }
            output.toByteArray()
        }

    private fun createPogBytes(): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write("DPOG".toByteArray(Charsets.US_ASCII))
            output.write(leInt(1))
            output.write(leInt(0))
            output.toByteArray()
        }

    private fun createD1CustomTextureBytes(): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write(leInt(1))
            output.write(leInt(1))
            output.write(fixedName("rock263", 8))
            output.write(byteArrayOf(0, 1, 1, 0, 7))
            output.write(leInt(0))
            output.write(fixedName("laser", 8))
            output.write(leInt(1))
            output.write(leInt(1))
            output.write(leInt(1))
            output.write(byteArrayOf(7))
            output.write(byteArrayOf(42))
            output.toByteArray()
        }

    private fun createD1PogLikeTextureBytes(): ByteArray =
        ByteArrayOutputStream().use { output ->
            output.write("DPOG".toByteArray(Charsets.US_ASCII))
            output.write(leInt(1))
            output.write(leInt(1))
            output.write(leShort(0))
            output.write(fixedName("rock263", 8))
            output.write(byteArrayOf(0, 1, 1, 0, 0, 7))
            output.write(leInt(0))
            output.write(byteArrayOf(7))
            output.toByteArray()
        }

    private fun assertHogHasEntry(
        hog: File,
        name: String,
    ) {
        assertNotNull("Missing HOG entry $name", readHogEntryData(hog, name))
    }

    private fun assertD1CustomPig1Counts(
        hog: File,
        name: String,
        bitmaps: Int,
        sounds: Int,
    ) {
        val data = readHogEntryData(hog, name)
        assertNotNull("Missing HOG entry $name", data)
        data!!
        assertTrue(data.size >= 8)
        assertEquals(bitmaps, readLeInt(data, 0))
        assertEquals(sounds, readLeInt(data, 4))
    }

    private fun readHogEntryData(
        hog: File,
        name: String,
    ): ByteArray? {
        val data = hog.readBytes()
        assertTrue(data.size >= 3)
        assertEquals("DHF", data.copyOfRange(0, 3).toString(Charsets.US_ASCII))
        var offset = 3
        while (offset + 17 <= data.size) {
            val entryName =
                data
                    .copyOfRange(offset, offset + 13)
                    .takeWhile { it.toInt() != 0 }
                    .toByteArray()
                    .toString(Charsets.US_ASCII)
            offset += 13
            val size =
                readLeInt(data, offset)
            offset += 4
            if (entryName.equals(name, ignoreCase = true)) return data.copyOfRange(offset, offset + size)
            offset += size
        }
        return null
    }

    private fun fixedName(
        name: String,
        size: Int,
    ): ByteArray {
        val out = ByteArray(size)
        val bytes = name.toByteArray(Charsets.US_ASCII)
        bytes.copyInto(out, endIndex = minOf(bytes.size, size))
        return out
    }

    private fun leInt(value: Int): ByteArray =
        byteArrayOf(
            (value and 0xff).toByte(),
            ((value shr 8) and 0xff).toByte(),
            ((value shr 16) and 0xff).toByte(),
            ((value shr 24) and 0xff).toByte(),
        )

    private fun readLeInt(
        data: ByteArray,
        offset: Int,
    ): Int =
        (data[offset].toInt() and 0xff) or
            ((data[offset + 1].toInt() and 0xff) shl 8) or
            ((data[offset + 2].toInt() and 0xff) shl 16) or
            ((data[offset + 3].toInt() and 0xff) shl 24)

    private fun leShort(value: Int): ByteArray =
        byteArrayOf(
            (value and 0xff).toByte(),
            ((value shr 8) and 0xff).toByte(),
        )

    private fun resolveReetusFixture(
        gameData: File,
        configuredPath: String?,
    ): File {
        val source = configuredPath?.let(::File) ?: gameData.resolve("mission_files/reetus.rar")
        require(configuredPath == null || source.isFile) { "Configured reetus.rar fixture is missing: $source" }
        return source.absoluteFile
    }
}
