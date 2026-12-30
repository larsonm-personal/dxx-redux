package com.dxxredux.app

import org.apache.commons.compress.archivers.sevenz.SevenZArchiveEntry
import org.apache.commons.compress.archivers.sevenz.SevenZOutputFile
import org.apache.commons.compress.archivers.zip.ZipArchiveEntry
import org.apache.commons.compress.archivers.zip.ZipArchiveOutputStream
import org.apache.commons.compress.archivers.zip.ZipMethod
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.nio.charset.Charset
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class MissionZipTest {
    @get:Rule val temporaryFolder = TemporaryFolder()

    @Test
    fun extractsDeflate64DescriptorWithItsOwnedLevel() {
        val directory = temporaryFolder.root
        val archive = File(directory, "legacy.zip")
        val descriptor = "name = Legacy\nnum_levels = 1\nlegacy.rl2\n".toByteArray()
        val hog = hogBytes("legacy.rl2")
        ZipArchiveOutputStream(archive).use { zip ->
            val size = descriptor.size
            // A final uncompressed block is valid in both Deflate encodings
            val raw = byteArrayOf(1, size.toByte(), 0, size.inv().toByte(), -1) + descriptor
            val entry =
                ZipArchiveEntry("legacy.mn2").apply {
                    method = ZipMethod.ENHANCED_DEFLATED.code
                    this.size = size.toLong()
                    compressedSize = raw.size.toLong()
                    crc = CRC32().apply { update(descriptor) }.value
                }
            zip.addRawArchiveEntry(entry, raw.inputStream())
            zip.putArchiveEntry(ZipArchiveEntry("legacy.hog"))
            zip.write(hog)
            zip.closeArchiveEntry()
        }
        val scan = requireNotNull(MissionZip.inspect(archive))
        assertEquals("Legacy", scan.mission.displayName)
        assertTrue(archive.inputStream().use { MissionZip.isImportCandidate(it, directory) })
        assertEquals(scan, archive.inputStream().use { MissionZip.inspect(it) })
        assertEquals("zip", scan.archiveFormat)
        assertEquals("extracted_bundle", scan.importMode)
        val record = MissionZipExtractionStore(directory).ensureExtracted(archive.name, archive, scan)
        for ((name, expected) in mapOf("legacy.mn2" to descriptor, "legacy.hog" to hog)) {
            val extracted = record.files.single { it.entryPath == name }
            assertTrue(File(record.rootDir, extracted.relativePath).readBytes().contentEquals(expected))
        }
        assertDescriptorChecksumChecked(archive, descriptor)
    }

    @Test
    fun ordinaryZipRejectsDamagedMissionMetadataInThePickerAndOnDisk() {
        val archive = temporaryFolder.newMissionArchive()
        val descriptor = "name = Legacy\nnum_levels = 1\nlegacy.rl2\n".toByteArray()
        ZipOutputStream(archive.outputStream()).use { zip ->
            val entry =
                ZipEntry("legacy.mn2").apply {
                    method = ZipEntry.STORED
                    size = descriptor.size.toLong()
                    crc = CRC32().apply { update(descriptor) }.value
                }
            zip.putNextEntry(entry)
            zip.write(descriptor)
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("legacy.hog"))
            zip.write(hogBytes("legacy.rl2"))
            zip.closeEntry()
        }
        assertNotNull(MissionZip.inspect(archive))
        assertDescriptorChecksumChecked(archive, descriptor)
    }

    private fun assertDescriptorChecksumChecked(
        archive: File,
        descriptor: ByteArray,
    ) {
        val bytes = archive.readBytes()
        val offset =
            (0..bytes.size - descriptor.size).single { start ->
                descriptor.indices.all { bytes[start + it] == descriptor[it] }
            }
        bytes[offset] = 'N'.code.toByte()
        val damaged = temporaryFolder.newMissionArchive().apply { writeBytes(bytes) }
        assertThrows(IOException::class.java) { MissionZip.inspect(damaged) }
        assertThrows(IOException::class.java) {
            damaged.inputStream().use { MissionZip.isImportCandidate(it, temporaryFolder.root) }
        }
    }

    @Test
    fun secretOriginAdmissionPreservesRegisteredOwner() {
        File("build").mkdirs()
        val filesDir = temporaryFolder.root
        for ((descriptor, level) in listOf("msn" to "rdl", "mn2" to "rl2")) {
            fun archiveFor(origins: String): File {
                val file = File.createTempFile("secret-origin-", ".zip", filesDir)
                ZipOutputStream(file.outputStream()).use { zip ->
                    zip.putNextEntry(ZipEntry("sample.$descriptor"))
                    zip.write(
                        "name = Sample\nnum_levels = 2\none.$level\ntwo.$level\nnum_secrets = 1\nsecret.$level,$origins\n"
                            .toByteArray(),
                    )
                    zip.closeEntry()
                    zip.putNextEntry(ZipEntry("sample.hog"))
                    zip.write(hogBytes("one.$level", "two.$level", "secret.$level"))
                    zip.closeEntry()
                }
                return file
            }
            for ((origins, first) in listOf("1" to 1, "2" to 2, "1,2" to 1, "2,1" to 2)) {
                val archive = archiveFor(origins)
                assertEquals(listOf(first), requireNotNull(MissionZip.inspect(archive)).mission.secretLevelOrigins)
                archive.inputStream().use {
                    assertEquals(listOf(first), requireNotNull(MissionZip.inspect(it)).mission.secretLevelOrigins)
                }
            }
            val manager = ModManager(File(filesDir, descriptor))
            requireNotNull(manager.importMissionZipFile(archiveFor("2,1"), "prior.zip"))
            val prior = manager.listMods()

            fun ownedFiles() =
                manager.importDirectory().walkTopDown().filter { it.isFile }.associate {
                    it.relativeTo(manager.importDirectory()).path to (it.readBytes().toList() to it.lastModified())
                }
            val ownedBefore = ownedFiles()
            for (token in listOf("", "bad", "2147483648", "-2147483649", "4294967297", "0", "-1", "3")) {
                for (origins in listOf(token, "$token,2", "1,$token", "1,$token,2")) {
                    val archive = archiveFor(origins)
                    val sourceBefore = archive.readBytes().toList() to archive.lastModified()
                    assertNull("$descriptor origins '$origins'", MissionZip.inspect(archive))
                    archive.inputStream().use { assertNull(MissionZip.inspect(it)) }
                    assertNull(manager.importMissionZipFile(archive, "prior.zip"))
                    assertEquals(prior, manager.listMods())
                    assertEquals(ownedBefore, ownedFiles())
                    assertEquals(sourceBefore, archive.readBytes().toList() to archive.lastModified())
                }
            }
            assertEquals(prior, ModManager(File(filesDir, descriptor)).listMods())
        }
    }

    @Test
    fun centralizesMissionVariantMaskPrecedence() {
        assertEquals(
            listOf("rebirth", "dos", "d2x", "d2xxl"),
            MISSION_VARIANT_MASK_PRECEDENCE.map { it.id },
        )
        assertEquals(
            listOf(true, true, true, false),
            MISSION_VARIANT_MASK_PRECEDENCE.map { it.supportedByRedux },
        )
        assertEquals("rebirth", missionVariantForArchiveFilename("ewithin-rebirth.zip")?.id)
        assertEquals("d2xxl", missionVariantForArchiveFilename("ewithin-d2x-xl.zip")?.id)
        assertEquals("d2xxl", missionVariantForArchiveFilename("ewithin-xl.zip")?.id)
        assertNull(missionVariantForArchiveFilename("example.zip"))
    }

    @Test
    fun detectsD2MissionZipFromZipFile() {
        val zipFile =
            createMissionZip(
                "Uneasy4.mn2",
                """
                name = Uneasy 4
                type = normal
                num_levels = 1
                Uneasy4.rl2
                author = Blarget 2 and Nightsurfer
                editor = Inferno 1.0.22
                """.trimIndent(),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        scan!!
        assertEquals("d2", scan.game)
        assertEquals("levels", scan.category)
        assertEquals("stored_zip", scan.importMode)
        assertEquals("Uneasy 4", scan.mission.displayName)
        assertEquals("Blarget 2 and Nightsurfer", scan.mission.author)
        assertEquals(listOf("Uneasy4.rl2"), scan.mission.levelNames)
        assertEquals(
            listOf("mission_descriptor", "mission_hog", "mod_archive"),
            scan.constituents.map { it.role }.sorted(),
        )
        assertEquals(listOf("Uneasy 4"), scan.missionSets.map { it.mission.displayName })
        assertTrue(scan.constituents.all { it.compressedSizeBytes != null })
    }

    @Test
    fun keepsMultipleMissionSetsFromOneZip() {
        val zipFile = createDescentMaximumStyleZip()

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        scan!!
        assertEquals("Descent Maximum (fixed)", scan.mission.displayName)
        assertEquals(
            listOf("Descent Maximum (fixed)", "Descent Max Anarchy (fix)"),
            scan.missionSets.map { it.mission.displayName },
        )
        assertEquals(
            listOf(listOf("max_f.hog", "max_f.mn2"), listOf("maxlnk_f.hog", "maxlnk_f.mn2")),
            scan.missionSets.map { set -> set.constituents.map { it.name }.sorted() },
        )
    }

    @Test
    fun canonicalizesMultiMissionIdentityAcrossBackendsAndEntryOrders() {
        val entries = descentMaximumEntries()
        val scans =
            listOf(
                MissionZip.inspect(createArchiveZip(entries)),
                MissionZip.inspect(createArchiveZip(entries.reversed())),
                MissionZip.inspect(createArchive7z(entries)),
                MissionZip.inspect(createArchive7z(entries.reversed())),
                inspectExtractedEntries(entries),
                inspectExtractedEntries(entries.reversed()),
            ).map(::requireNotNull)

        for (scan in scans) {
            assertEquals("Descent Maximum (fixed)", scan.mission.displayName)
            assertEquals("d2", scan.game)
            assertEquals(
                listOf("max_f.mn2", "maxlnk_f.mn2"),
                scan.missionSets.map { it.mission.path },
            )
            assertEquals(
                listOf("Descent Maximum (fixed)", "Descent Max Anarchy (fix)"),
                scan.missionSets.map { it.mission.displayName },
            )
        }
    }

    @Test
    fun keepsSameNamedMissionAssetsWithinEachVariantDirectory() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for (variant in listOf("D2X", "DOS", "Rebirth")) {
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.hog"))
                zip.write(hogBytes("LEVEL01.rl2"))
                zip.closeEntry()

                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.mn2"))
                zip.write(
                    "name = Ulterior $variant\ntype = normal\nnum_levels = 1\nLEVEL01.rl2\n".toByteArray(),
                )
                zip.closeEntry()
            }
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))

        assertEquals(listOf("D2X", "DOS", "Rebirth"), scan.missionSets.map { it.mission.path.substringBefore('/') })
        assertEquals(
            listOf("D2X/ULTERIOR.hog", "DOS/ULTERIOR.hog", "Rebirth/ULTERIOR.hog"),
            scan.missionSets.map { set ->
                set.constituents.single { it.role == GameFileFormats.MISSION_ZIP_HOG }.path
            },
        )
        assertNull(scan.variantSelection)
        assertEquals(scan.missionSets, scan.effectiveMissionSets)
    }

    @Test
    fun doesNotSelectWhenSameNamedSiblingHasUnknownVariantLabel() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for (variant in listOf("D2X", "Rebirth", "OtherPort")) {
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.hog"))
                zip.write(hogBytes("LEVEL01.rl2"))
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.mn2"))
                zip.write("name = Ulterior\ntype = normal\nnum_levels = 1\nLEVEL01.rl2\n".toByteArray())
                zip.closeEntry()
            }
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))

        assertNull(scan.variantSelection)
        assertEquals(scan.missionSets, scan.effectiveMissionSets)
    }

    @Test
    fun selectsDosWhenOnlyDosAndD2xEquivalentSiblingsExist() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for (variant in listOf("D2X", "DOS")) {
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.hog"))
                zip.write(hogBytes("LEVEL01.rl2"))
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.mn2"))
                zip.write("name = Ulterior\ntype = normal\nnum_levels = 1\nLEVEL01.rl2\n".toByteArray())
                zip.closeEntry()
            }
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))
        val selection = requireNotNull(scan.variantSelection)

        assertEquals("DOS", selection.selected.label)
        assertEquals("DOS/ULTERIOR.mn2", scan.mission.path)
        assertEquals(listOf("D2X/ULTERIOR.mn2"), selection.excluded.map { it.missionPath })
        assertEquals(listOf("DOS/ULTERIOR.mn2"), scan.effectiveMissionSets.map { it.mission.path })
        assertEquals(2, scan.missionSets.size)
    }

    @Test
    fun selectsEquivalentRebirthSiblingAndPreservesCompleteInventory() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for (variant in listOf("D2X", "DOS", "REBIRTH")) {
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.hog"))
                zip.write(hogBytes("LEVEL01.rl2"))
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("$variant/ULTERIOR.mn2"))
                zip.write("name = Ulterior\ntype = normal\nnum_levels = 1\nLEVEL01.rl2\n".toByteArray())
                zip.closeEntry()
            }
            zip.putNextEntry(ZipEntry("BONUS.hog"))
            zip.write(hogBytes("BONUS.rl2"))
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("BONUS.mn2"))
            zip.write("name = Bonus mission\ntype = normal\nnum_levels = 1\nBONUS.rl2\n".toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("TEST/EXITD2V.hog"))
            zip.write(hogBytes("TEST01.rl2"))
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("TEST/EXITD2V.mn2"))
            zip.write("name = Test mission\ntype = normal\nnum_levels = 1\nTEST01.rl2\n".toByteArray())
            zip.closeEntry()
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))
        val selection = requireNotNull(scan.variantSelection)

        assertEquals(
            listOf(
                "BONUS.mn2",
                "D2X/ULTERIOR.mn2",
                "DOS/ULTERIOR.mn2",
                "REBIRTH/ULTERIOR.mn2",
                "TEST/EXITD2V.mn2",
            ),
            scan.missionSets.map { it.mission.path },
        )
        assertEquals("REBIRTH/ULTERIOR.mn2", scan.mission.path)
        assertEquals("Rebirth", selection.selected.label)
        assertEquals("REBIRTH/ULTERIOR.mn2", selection.selected.missionPath)
        assertEquals(
            listOf("D2X/ULTERIOR.mn2", "DOS/ULTERIOR.mn2", "TEST/EXITD2V.mn2"),
            selection.excluded.map { it.missionPath },
        )
        assertEquals(
            listOf("BONUS.mn2", "REBIRTH/ULTERIOR.mn2"),
            scan.effectiveMissionSets.map { it.mission.path },
        )
    }

    @Test
    fun detectsD1MissionFromMsnAndRdl() {
        val zipFile =
            createMissionZip(
                "Custom.msn",
                """
                name = Custom D1
                type = normal
                num_levels = 1
                custom01.rdl
                """.trimIndent(),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("d1", scan!!.game)
        assertEquals("Custom D1", scan.mission.displayName)
        assertEquals(listOf("custom01.rdl"), scan.mission.levelNames)
    }

    @Test
    fun detectsD2MissionFromSevenZipFile() {
        val sevenZipFile =
            createMission7z(
                "Seven.mn2",
                """
                name = Seven Pack
                type = normal
                num_levels = 1
                seven01.rl2
                """.trimIndent(),
                listOf("README.txt" to "7z readme"),
            )

        val scan = MissionZip.inspect(sevenZipFile)

        assertNotNull(scan)
        scan!!
        assertEquals("d2", scan.game)
        assertEquals("7z", scan.archiveFormat)
        assertEquals("extracted_bundle", scan.importMode)
        assertEquals("Seven Pack", scan.mission.displayName)
        assertEquals("README.txt", scan.readme!!.name)
        assertTrue(scan.constituents.all { it.compressedSizeBytes == null })
        assertEquals("7z readme", MissionZip.readTextFile(sevenZipFile, scan.readme!!.path).text)
    }

    @Test
    fun legacyMissionFolderNamesMatchInThePickerAndOnDisk() {
        for (charset in listOf(Charset.forName("IBM437"), Charsets.UTF_8)) {
            val archive = temporaryFolder.newMissionArchive()
            val path = "caf\u00e9/cafe.mn2"
            ZipOutputStream(archive.outputStream(), charset).use { zip ->
                zip.putNextEntry(ZipEntry(path))
                zip.write("name = Cafe\nnum_levels = 1\ncafe.rl2\n".toByteArray())
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("caf\u00e9/cafe.hog"))
                zip.write(hogBytes("cafe.rl2"))
                zip.closeEntry()
            }
            assertTrue(archive.inputStream().use { MissionZip.isImportCandidate(it) })
            val picked = requireNotNull(archive.inputStream().use { MissionZip.inspect(it) })
            assertEquals(path, picked.mission.path)
            assertEquals(picked, MissionZip.inspect(archive))
        }
    }

    @Test
    fun streamInspectionRecognizesMissionZip() {
        val zipFile = createMissionZip("Uneasy4.mn2", "name = Uneasy 4\nnum_levels = 1\nUneasy4.rl2\n")
        val scan =
            zipFile.inputStream().use { input: InputStream ->
                MissionZip.inspect(input)
            }

        assertNotNull(scan)
        assertEquals("d2", scan!!.game)
        assertEquals("Uneasy 4", scan.mission.displayName)

        val fromFile = requireNotNull(MissionZip.inspect(zipFile))
        assertEquals(fromFile.constituents, scan.constituents)
        assertEquals(zipFile.length(), scan.totalSizeBytes)
        assertEquals(fromFile.importMode, scan.importMode)
    }

    @Test
    fun ignoresPlainZipWithoutMissionDescriptor() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("readme.txt"))
            zip.write("hello".toByteArray())
            zip.closeEntry()
        }

        assertNull(MissionZip.inspect(zipFile))
    }

    @Test
    fun rejectsMalformedAndOrphanMissionDescriptors() {
        val malformed = createMissionZip("bad.mn2", "name = Bad\nnum_levels = 1\n")
        assertNull(MissionZip.inspect(malformed))

        val orphan = temporaryFolder.newMissionArchive()
        ZipOutputStream(orphan.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("orphan.mn2"))
            zip.write("name = Orphan\nnum_levels = 1\norphan01.rl2\n".toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("other.hog"))
            zip.write(byteArrayOf(1, 2, 3, 4))
            zip.closeEntry()
        }

        assertNull(MissionZip.inspect(orphan))
        assertFalse(orphan.inputStream().use { MissionZip.isImportCandidate(it) })
    }

    @Test
    fun keepsValidMissionAndOmitsOrphanInSameArchive() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for (stem in listOf("valid", "orphan")) {
                zip.putNextEntry(ZipEntry("$stem.mn2"))
                zip.write("name = $stem\nnum_levels = 1\n$stem.rl2\n".toByteArray())
                zip.closeEntry()
            }
            zip.putNextEntry(ZipEntry("valid.hog"))
            zip.write(hogBytes("valid.rl2"))
            zip.closeEntry()
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))
        assertEquals(listOf("valid"), scan.missionSets.map { it.mission.displayName })
    }

    @Test
    fun rejectsSameStemArchivesWithoutEveryDeclaredLevel() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("pack.mn2"))
            zip.write("name = Pack\nnum_levels = 2\nlevel01.rl2\nlevel02.rl2\n".toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("pack.hog"))
            zip.write(hogBytes("level01.rl2"))
            zip.closeEntry()
        }

        assertNull(MissionZip.inspect(zipFile))
        assertFalse(zipFile.inputStream().use { MissionZip.isImportCandidate(it) })
    }

    @Test
    fun rejectsTruncatedExtendedHogAndOtherInvalidHogs() {
        val extended =
            createArchiveZip(
                listOf(
                    "extended.mn2" to "name = Extended\nnum_levels = 1\nlevel01.rl2\n".toByteArray(),
                    "extended.hog" to "D2Xextended".toByteArray(Charsets.US_ASCII),
                ),
            )
        val invalid = createArchiveZip(listOf("invalid.hog" to "BADinvalid".toByteArray(Charsets.US_ASCII)))

        assertNull(MissionZip.inspect(extended))
        assertNull(extended.inputStream().use { MissionZip.inspect(it) })
        assertNull(MissionZip.inspect(invalid))
    }

    @Test
    fun acceptsMissionWithAllOrdinaryLevelsAndMissingOptionalSecret() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("pack.mn2"))
            zip.write(
                "name = Pack\nnum_levels = 1\nlevel01.rl2\nnum_secrets = 1\nmissing.rl2,1\n".toByteArray(),
            )
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("pack.hog"))
            zip.write(hogBytes("level01.rl2"))
            zip.closeEntry()
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))
        assertEquals(listOf("level01.rl2"), scan.mission.levelNames)
        assertEquals(listOf("missing.rl2"), scan.mission.secretLevelNames)
    }

    @Test
    fun acceptsDeclaredLevelsFromValidatedHogDxaOrLooseFiles() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("missions/pack.mn2"))
            zip.write("name = Pack\nnum_levels = 3\nlevel01.rl2\nlevel02.rl2\nlevel03.rl2\n".toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("missions/pack.hog"))
            zip.write(hogBytes("level01.rl2"))
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("missions/pack.dxa"))
            zip.write(zipBytes("levels/level02.rl2"))
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("missions/level03.rl2"))
            zip.write(byteArrayOf(3))
            zip.closeEntry()
        }

        val scan = requireNotNull(MissionZip.inspect(zipFile))
        assertEquals(
            listOf("level03.rl2", "pack.dxa", "pack.hog", "pack.mn2"),
            scan.missionSets
                .single()
                .constituents
                .map { it.name }
                .sorted(),
        )
    }

    @Test
    fun rejectsTruncatedSameStemHog() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("pack.mn2"))
            zip.write("name = Pack\nnum_levels = 1\nlevel01.rl2\n".toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("pack.hog"))
            zip.write(hogBytes("level01.rl2").dropLast(1).toByteArray())
            zip.closeEntry()
        }

        assertNull(MissionZip.inspect(zipFile))
    }

    @Test
    fun importCandidateRecognizesRebirthChildZip() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("ewithin-xl.zip"))
            zip.write(byteArrayOf(1, 2, 3, 4))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("ewithin-rebirth.zip"))
            zip.write(byteArrayOf(5, 6, 7, 8))
            zip.closeEntry()
        }

        assertTrue(zipFile.inputStream().use { MissionZip.isImportCandidate(it) })
    }

    @Test
    fun importCandidateUsesSharedNestedVariantPolicy() {
        fun parentZip(childName: String): File {
            val zipFile = temporaryFolder.newMissionArchive()
            ZipOutputStream(zipFile.outputStream()).use { zip ->
                zip.putNextEntry(ZipEntry(childName))
                zip.write(byteArrayOf(1, 2, 3, 4))
                zip.closeEntry()
            }
            return zipFile
        }

        assertTrue(parentZip("mission-dos.zip").inputStream().use { MissionZip.isImportCandidate(it) })
        assertFalse(parentZip("mission-xl.zip").inputStream().use { MissionZip.isImportCandidate(it) })
    }

    @Test
    fun importCandidateIgnoresPlainZip() {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("readme.txt"))
            zip.write("hello".toByteArray())
            zip.closeEntry()
        }

        assertFalse(zipFile.inputStream().use { MissionZip.isImportCandidate(it) })
    }

    @Test
    fun importCandidateAcceptsArchiveLargerThanPreambleLimitByDefault() {
        val zipFile = temporaryFolder.newMissionArchive()
        val fillerBytes = ExtractionLimits.MAX_ZIP_PREAMBLE_BYTES + 1L
        val buffer = ByteArray(64 * 1024)
        val crc = CRC32()
        var remaining = fillerBytes
        while (remaining > 0L) {
            val count = minOf(buffer.size.toLong(), remaining).toInt()
            crc.update(buffer, 0, count)
            remaining -= count
        }
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("pack.mn2"))
            zip.write("name = Pack\nnum_levels = 1\nlevel01.rl2\n".toByteArray())
            zip.closeEntry()
            zip.putNextEntry(ZipEntry("pack.hog"))
            zip.write(hogBytes("level01.rl2"))
            zip.closeEntry()
            val filler =
                ZipEntry("padding.bin").apply {
                    method = ZipEntry.STORED
                    size = fillerBytes
                    compressedSize = fillerBytes
                    this.crc = crc.value
                }
            zip.putNextEntry(filler)
            remaining = fillerBytes
            while (remaining > 0L) {
                val count = minOf(buffer.size.toLong(), remaining).toInt()
                zip.write(buffer, 0, count)
                remaining -= count
            }
            zip.closeEntry()
        }

        assertTrue(
            zipFile.inputStream().use {
                MissionZip.isImportCandidate(it, zipFile.parentFile)
            },
        )
    }

    @Test
    fun sortsTxtFilesFirstAndUsesSingleTxtAsReadme() {
        val zipFile = createMissionZipWithDocs("SingleDoc.zip", listOf("notes.txt" to "hello"))

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("notes.txt", scan!!.constituents.first().name)
        assertEquals("notes.txt", scan.readme!!.name)
        val content = MissionZip.readTextFile(zipFile, scan.readme!!.path)
        assertEquals("hello", content.text)
    }

    @Test
    fun prefersReadmeTxtWhenMultipleTxtFilesExist() {
        val zipFile =
            createMissionZipWithDocs(
                "Uneasy4.zip",
                listOf(
                    "Uneasy4-notes.txt" to "zip prefix",
                    "README.txt" to "readme",
                    "large.txt" to "this is larger",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("README.txt", scan!!.readme!!.name)
    }

    @Test
    fun prefersZipNameTxtBeforeLargestFallback() {
        val zipFile =
            createMissionZipWithDocs(
                "Uneasy4.zip",
                listOf(
                    "Uneasy4-notes.txt" to "zip prefix",
                    "large.txt" to "this is larger",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("Uneasy4-notes.txt", scan!!.readme!!.name)
    }

    @Test
    fun usesLargestTxtWhenNoReadmeOrZipNameMatch() {
        val zipFile =
            createMissionZipWithDocs(
                "NoPrefix.zip",
                listOf(
                    "small.txt" to "tiny",
                    "large.txt" to "this is larger",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("large.txt", scan!!.readme!!.name)
    }

    @Test
    fun prefersTxtReadmeOverExternalDocuments() {
        val zipFile =
            createMissionZipWithDocs(
                "Castaway.zip",
                listOf(
                    "notes.txt" to "text wins",
                    "README.pdf" to "pdf readme",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("notes.txt", scan!!.readme!!.name)
    }

    @Test
    fun usesPdfReadmeWhenNoTxtExists() {
        val zipFile =
            createMissionZipWithDocs(
                "Castaway.zip",
                listOf(
                    "manual.pdf" to "pdf readme",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        val readmeName = scan!!.readme!!.name
        assertEquals("manual.pdf", readmeName)
        assertTrue(MissionZip.isExternalReadmeCandidate(readmeName))
        assertEquals("application/pdf", MissionZip.externalViewMimeType(readmeName))
    }

    @Test
    fun prefersReadmeNamedExternalDocumentBeforeLargestFallback() {
        val zipFile =
            createMissionZipWithDocs(
                "Castaway.zip",
                listOf(
                    "large.pdf" to "this pdf is larger",
                    "README.pdf" to "pdf",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("README.pdf", scan!!.readme!!.name)
    }

    @Test
    fun prefersZipNameWordDocumentBeforeLargestFallback() {
        val zipFile =
            createMissionZipWithDocs(
                "Castaway.zip",
                listOf(
                    "large.doc" to "this word document is larger",
                    "Castaway guide.docx" to "docx",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals("Castaway guide.docx", scan!!.readme!!.name)
        assertEquals(
            "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
            MissionZip.externalViewMimeType(scan.readme!!.name),
        )
    }

    @Test
    fun readsDocxReadmeInsideLauncher() {
        val zipFile =
            createMissionZipWithDocs(
                "po2.zip",
                emptyList(),
                listOf("po2readme.docx" to createDocxBytes("THE PLUTONIAN OUTBREAK", "Features")),
            )

        val scan = requireNotNull(MissionZip.inspect(zipFile))
        val readme = requireNotNull(scan.readme)
        val content = MissionZip.readTextFile(zipFile, readme.path)

        assertTrue(MissionZip.isInlineReadmeCandidate(readme.name))
        assertEquals(listOf("po2readme.docx"), scan.readmes.map { it.name })
        assertEquals("THE PLUTONIAN OUTBREAK\nFeatures", content.text)
        assertEquals(null, content.problem)
    }

    @Test
    fun exposesAllUsefulTextReadmesWithArchiveNamedReadmeFirst() {
        val zipFile =
            createMissionZipWithDocs(
                "phobos-e.zip",
                listOf(
                    "missions/single/phobinfo.txt" to "mission information",
                    "missions/single/phobos-e.txt" to "author notes",
                ),
            )

        val scan = requireNotNull(MissionZip.inspect(zipFile))

        assertEquals(listOf("phobos-e.txt", "phobinfo.txt"), scan.readmes.map { it.name })
        assertEquals("author notes", MissionZip.readTextFile(zipFile, scan.readmes[0].path).text)
        assertEquals("mission information", MissionZip.readTextFile(zipFile, scan.readmes[1].path).text)
    }

    @Test
    fun sortsInlineDocsBeforeExternalDocsBeforeOtherFiles() {
        val zipFile =
            createMissionZipWithDocs(
                "Castaway.zip",
                listOf(
                    "manual.pdf" to "pdf",
                    "notes.txt" to "txt",
                    "manual.rtf" to "rtf",
                ),
            )

        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        assertEquals(
            listOf("notes.txt", "manual.pdf", "manual.rtf"),
            scan!!.constituents.take(3).map { it.name },
        )
    }

    @Test
    fun includesMarkdownAndExtensionlessReadmesThroughSharedDocumentPolicy() {
        val zipFile =
            createMissionZipWithDocs(
                "Docs.zip",
                listOf("README" to "Original instructions", "changes.md" to "# Changes"),
            )
        val scan = requireNotNull(MissionZip.inspect(zipFile))
        assertEquals(listOf("README", "changes.md"), scan.readmes.map { it.path })
        assertEquals("Original instructions", MissionZip.readTextFile(zipFile, "README").text)
        assertEquals("# Changes", MissionZip.readTextFile(zipFile, "changes.md").text)
        assertTrue(scan.readmes.all { it.role == GameFileFormats.MISSION_ZIP_DOCUMENTATION })
    }

    @Test
    fun readTextFileRejectsExternalDocuments() {
        val zipFile = createMissionZipWithDocs("Castaway.zip", listOf("README.pdf" to "pdf"))
        val scan = MissionZip.inspect(zipFile)

        assertNotNull(scan)
        val content = MissionZip.readTextFile(zipFile, scan!!.readme!!.path)

        assertEquals("This document needs an external viewer", content.problem)
    }

    private fun createMissionZip(
        missionName: String,
        missionText: String,
    ): File {
        val zipFile = temporaryFolder.newMissionArchive()
        val stem = missionName.substringBeforeLast('.')
        val mission = MissionDescriptorPolicy.parse(missionName, missionText)
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("$stem.dxa"))
            zip.write(byteArrayOf(1, 2, 3, 4))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("$stem.hog"))
            zip.write(hogBytes(*(mission.levelNames + mission.secretLevelNames).toTypedArray()))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry(missionName))
            zip.write(missionText.toByteArray())
            zip.closeEntry()
        }
        return zipFile
    }

    private fun createMission7z(
        missionName: String,
        missionText: String,
        extraEntries: List<Pair<String, String>> = emptyList(),
    ): File {
        val archive = temporaryFolder.newMissionArchive(".7z")
        val stem = missionName.substringBeforeLast('.')
        val mission = MissionDescriptorPolicy.parse(missionName, missionText)
        SevenZOutputFile(archive).use { sevenZ ->
            sevenZ.writeEntry("$stem.dxa", byteArrayOf(1, 2, 3, 4))
            sevenZ.writeEntry("$stem.hog", hogBytes(*(mission.levelNames + mission.secretLevelNames).toTypedArray()))
            sevenZ.writeEntry(missionName, missionText.toByteArray())
            for ((name, text) in extraEntries) {
                sevenZ.writeEntry(name, text.toByteArray())
            }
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

    private fun createMissionZipWithDocs(
        filename: String,
        docs: List<Pair<String, String>>,
        binaryDocs: List<Pair<String, ByteArray>> = emptyList(),
    ): File {
        val zipFile = File(temporaryFolder.newFolder(), filename)
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            zip.putNextEntry(ZipEntry("Uneasy4.dxa"))
            zip.write(byteArrayOf(1, 2, 3, 4))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.hog"))
            zip.write(hogBytes("Uneasy4.rl2"))
            zip.closeEntry()

            zip.putNextEntry(ZipEntry("Uneasy4.mn2"))
            zip.write("name = Uneasy 4\nnum_levels = 1\nUneasy4.rl2\n".toByteArray())
            zip.closeEntry()

            for ((name, text) in docs) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(text.toByteArray())
                zip.closeEntry()
            }
            for ((name, bytes) in binaryDocs) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        return zipFile
    }

    private fun createDocxBytes(vararg paragraphs: String): ByteArray =
        ByteArrayOutputStream().use { output ->
            ZipOutputStream(output).use { zip ->
                zip.putNextEntry(ZipEntry("[Content_Types].xml"))
                zip.write(
                    """
                    <?xml version="1.0" encoding="UTF-8"?>
                    <Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
                      <Default Extension="xml" ContentType="application/xml"/>
                    </Types>
                    """.trimIndent().toByteArray(),
                )
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("word/document.xml"))
                val body = paragraphs.joinToString("") { "<w:p><w:r><w:t>$it</w:t></w:r></w:p>" }
                zip.write(
                    """
                    <?xml version="1.0" encoding="UTF-8"?>
                    <w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">
                      <w:body>$body</w:body>
                    </w:document>
                    """.trimIndent().toByteArray(),
                )
                zip.closeEntry()
            }
            output.toByteArray()
        }

    private fun createDescentMaximumStyleZip(): File {
        val entries = descentMaximumEntries() + ("max_f.txt" to "readme".toByteArray())
        return createArchiveZip(entries)
    }

    private fun descentMaximumEntries(): List<Pair<String, ByteArray>> =
        listOf(
            "max_f.hog" to hogBytes("psx01.rl2", "psxs1a.rl2"),
            "max_f.mn2" to
                """
                name = Descent Maximum (fixed)
                type = normal
                num_levels = 1
                psx01.rl2
                num_secrets = 1
                psxs1a.rl2,1
                """.trimIndent().toByteArray(),
            "maxlnk_f.hog" to hogBytes("psxlink1.rl2"),
            "maxlnk_f.mn2" to
                """
                name = Descent Max Anarchy (fix)
                type = anarchy
                num_levels = 1
                psxlink1.rl2
                """.trimIndent().toByteArray(),
        )

    private fun createArchiveZip(entries: List<Pair<String, ByteArray>>): File {
        val zipFile = temporaryFolder.newMissionArchive()
        ZipOutputStream(zipFile.outputStream()).use { zip ->
            for ((name, bytes) in entries) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        return zipFile
    }

    private fun createArchive7z(entries: List<Pair<String, ByteArray>>): File {
        val archive = temporaryFolder.newMissionArchive(".7z")
        SevenZOutputFile(archive).use { sevenZ ->
            for ((name, bytes) in entries) sevenZ.writeEntry(name, bytes)
        }
        return archive
    }

    private fun inspectExtractedEntries(entries: List<Pair<String, ByteArray>>): MissionZip.ScanResult? {
        val root = temporaryFolder.newFolder()
        val files =
            entries.map { (name, bytes) ->
                File(root, name).apply {
                    parentFile?.mkdirs()
                    writeBytes(bytes)
                }
                MissionZipExtractedFile(name, name, bytes.size.toLong())
            }
        return MissionZip.inspectExtracted(
            MissionZipExtractionRecord(
                ownerFilename = "descent-maximum.zip",
                ownerSizeBytes = entries.sumOf { it.second.size.toLong() },
                ownerLastModifiedMs = 0,
                rootDir = root,
                files = files,
            ),
        )
    }

    private fun hogBytes(vararg names: String): ByteArray {
        val output = ByteArrayOutputStream()
        output.write("DHF".toByteArray(Charsets.US_ASCII))
        for (name in names) {
            val encoded = name.toByteArray(Charsets.US_ASCII)
            require(encoded.size <= 13)
            output.write(encoded.copyOf(13))
            output.write(byteArrayOf(1, 0, 0, 0))
            output.write(0)
        }
        return output.toByteArray()
    }

    private fun zipBytes(vararg names: String): ByteArray {
        val output = ByteArrayOutputStream()
        ZipOutputStream(output).use { zip ->
            for (name in names) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(0)
                zip.closeEntry()
            }
        }
        return output.toByteArray()
    }
}
