package com.dxxredux.app

import java.io.File
import java.io.InputStream
import java.util.Locale
import java.util.zip.ZipEntry
import java.util.zip.ZipInputStream

object MissionZip {
    const val KIND = "mission_zip"
    const val CATEGORY_LEVELS = "levels"
    const val DURABLE_EXTRACT_THRESHOLD_BYTES = 10L * 1024L * 1024L
    const val SMALL_IN_MEMORY_LIMIT_BYTES = 100L * 1024L * 1024L
    const val SMALL_NESTED_ARCHIVE_LIMIT_BYTES = 32L * 1024L * 1024L

    data class Constituent(
        val path: String,
        val name: String,
        val role: String,
        val sizeBytes: Long,
        val compressedSizeBytes: Long?,
        val archiveEntries: Set<String>? = null,
    )

    data class ScanResult(
        val constituents: List<Constituent>,
        val mission: ParsedMissionDescriptor,
        val missionSets: List<MissionSet>,
        val variantSelection: MissionVariantSelection? = null,
        val game: String,
        val category: String = CATEGORY_LEVELS,
        val totalSizeBytes: Long,
        val importMode: String,
        val readmes: List<Constituent> = emptyList(),
        val archiveFormat: String = "zip",
    ) {
        val readme: Constituent? get() = readmes.firstOrNull()

        val effectiveMissionSets: List<MissionSet>
            get() {
                val excludedPaths =
                    variantSelection
                        ?.excluded
                        ?.map { it.missionPath.lowercase(Locale.US) }
                        ?.toSet()
                        ?: return missionSets
                return missionSets.filterNot { it.mission.path.lowercase(Locale.US) in excludedPaths }
            }
    }

    data class MissionSet(
        val mission: ParsedMissionDescriptor,
        val constituents: List<Constituent>,
        val activationError: String = "",
    )

    data class MissionVariant(
        val label: String,
        val missionPath: String,
    )

    data class MissionVariantSelection(
        val selected: MissionVariant,
        val excluded: List<MissionVariant>,
    )

    data class TextFileContent(
        val text: String,
        val truncated: Boolean,
        val problem: String? = null,
    )

    fun inspect(file: File): ScanResult? {
        if (!file.isFile) return null
        ArchiveFiles.open(file).use { archive ->
            val inventory = Inventory(file.length())
            for (entry in archive.entries) {
                if (entry.isDirectory) {
                    inventory.addDirectory(entry.path)
                } else {
                    inventory.addFile(entry.path, entry.sizeBytes, entry.compressedSizeBytes) {
                        archive.openInputStream(entry)
                    }
                }
            }
            return inventory.toScanResult(
                file.name.substringBeforeLast('.'),
                archive.format,
                requiresExtraction = archive.requiresExtraction,
            )
        }
    }

    fun inspect(input: InputStream): ScanResult? =
        inspectStream(input).toScanResult(zipStem = null, archiveFormat = "zip")

    internal fun inspectExtracted(
        record: MissionZipExtractionRecord,
        onRejectedMission: (String) -> Unit = {},
        includeIncompleteMissions: Boolean = false,
    ): ScanResult? {
        val inventory = Inventory(record.ownerSizeBytes)
        for (file in record.files) {
            val path = normalizeArchivePath(file.entryPath).takeIf { it.isNotBlank() } ?: continue
            inventory.addFile(path, file.sizeBytes, null) {
                val diskFile = File(record.rootDir, file.relativePath.replace('/', File.separatorChar))
                diskFile.takeIf { it.isFile }?.inputStream()
            }
        }
        return inventory
            .toScanResult(
                record.ownerFilename.substringBeforeLast('.'),
                record.archiveFormat.ifBlank { "zip" },
                onRejectedMission,
                includeIncompleteMissions,
            )?.copy(importMode = record.importMode.ifBlank { "extracted_bundle" })
    }

    fun isImportCandidate(
        input: InputStream,
        stagingDirectory: File? = null,
        maxSourceBytes: Long = ExtractionLimits.MAX_ZIP_SOURCE_BYTES,
    ): Boolean {
        val inventory = inspectStream(input, stagingDirectory, maxSourceBytes)
        val nested = inventory.constituents.filter { GameFileFormats.extensionOf(it.name) == "zip" }
        val choice = selectPreferredMissionVariant(nested) { missionVariantForArchiveFilename(it.name) }
        return choice?.preference?.supportedByRedux == true ||
            playableMissionSets(sortedConstituents(inventory.constituents), inventory.missions).isNotEmpty()
    }

    private fun inspectStream(
        input: InputStream,
        stagingDirectory: File? = null,
        maxSourceBytes: Long = ExtractionLimits.MAX_ZIP_SOURCE_BYTES,
    ): Inventory =
        withStagedZip(input, stagingDirectory, maxSourceBytes) { zip, sourceBytes ->
            val inventory = Inventory(sourceBytes)
            while (true) {
                val entry = zip.nextEntry ?: break
                if (entry.isDirectory) {
                    inventory.addDirectory(entry.name)
                    zip.closeEntry()
                } else {
                    inventory.addStreamEntry(zip, entry)
                }
            }
            inventory
        }

    private class Inventory(
        val totalSizeBytes: Long,
    ) {
        val constituents = mutableListOf<Constituent>()
        val missions = mutableListOf<ParsedMissionDescriptor>()
        private val budget = ExtractionBudget()
        private val metadataBudget = descriptorBudget()

        fun addDirectory(path: String) {
            budget.registerEntry(0, 0, path)
        }

        fun addFile(
            path: String,
            size: Long,
            compressed: Long?,
            open: () -> InputStream?,
        ) {
            budget.registerEntry(size, compressed ?: 0, path)
            val name = leafName(path)
            val role = GameFileFormats.missionZipRoleForFile(name)
            val entries =
                if (isMissionArchiveRole(role) || role == GameFileFormats.MISSION_ZIP_DESCRIPTOR) {
                    open()?.use { readMetadata(it, path, role, size, compressed ?: -1) }
                } else {
                    null
                }
            constituents += Constituent(normalizeArchivePath(path), name, role, size, compressed, entries)
        }

        fun addStreamEntry(
            zip: ZipInputStream,
            entry: ZipEntry,
        ) {
            budget.registerEntry(entry.size, entry.compressedSize, entry.name)
            val name = leafName(entry.name)
            val role = GameFileFormats.missionZipRoleForFile(name)
            val entries = readMetadata(zip, entry.name, role, entry.size, entry.compressedSize)
            // ZIP data descriptors report the final sizes only after the entry is consumed
            zip.closeEntry()
            constituents +=
                Constituent(
                    normalizeArchivePath(entry.name),
                    name,
                    role,
                    entry.size.coerceAtLeast(0),
                    entry.compressedSize.takeIf { it >= 0 },
                    entries,
                )
        }

        private fun readMetadata(
            input: InputStream,
            path: String,
            role: String,
            size: Long,
            compressed: Long,
        ): Set<String>? {
            if (isMissionArchiveRole(role)) return MissionAssetCatalog.read(role, input, path)
            if (role == GameFileFormats.MISSION_ZIP_DESCRIPTOR) {
                val bytes =
                    input.readBytesBounded(
                        ExtractionLimits.MAX_DESCRIPTOR_BYTES,
                        path,
                        metadataBudget,
                        compressed,
                        expectedSizeBytes = size,
                    )
                missions += MissionDescriptorPolicy.parse(path, bytes)
            }
            return null
        }
    }

    private fun descriptorBudget() =
        ExtractionBudget(
            maxEntryBytes = ExtractionLimits.MAX_DESCRIPTOR_BYTES,
            maxTotalBytes = ExtractionLimits.MAX_METADATA_BYTES,
        )

    fun readTextFile(
        file: File,
        path: String,
        maxBytes: Long = 1024L * 1024L,
    ): TextFileContent = PackageDocuments.readTextFile(file, path, maxBytes)

    fun readExtractedDocument(
        file: File,
        path: String,
        maxBytes: Long = 1024L * 1024L,
    ): TextFileContent = PackageDocuments.readExtractedDocument(file, path, maxBytes)

    fun isInlineReadmeCandidate(path: String): Boolean = PackageDocuments.isInlineReadmeCandidate(path)

    fun isExternalReadmeCandidate(path: String): Boolean = PackageDocuments.isExternalReadmeCandidate(path)

    fun isReadmeCandidate(path: String): Boolean = PackageDocuments.isReadmeCandidate(path)

    fun externalViewMimeType(path: String): String = PackageDocuments.externalViewMimeType(path)

    private fun Inventory.toScanResult(
        zipStem: String?,
        archiveFormat: String,
        onRejectedMission: (String) -> Unit = {},
        includeIncompleteMissions: Boolean = false,
        requiresExtraction: Boolean = archiveFormat != "zip",
    ): ScanResult? {
        val sortedConstituents = sortedConstituents(constituents)
        val missionSets =
            playableMissionSets(sortedConstituents, missions, onRejectedMission, includeIncompleteMissions)
        if (missionSets.isEmpty()) return null
        val variantSelection = selectMissionVariant(missionSets)
        val mission =
            variantSelection
                ?.selected
                ?.missionPath
                ?.let { path -> missionSets.firstOrNull { it.mission.path.equals(path, ignoreCase = true) } }
                ?.mission
                ?: missionSets.first().mission
        val game =
            missionSets
                .map { it.mission }
                .map { it.game }
                .distinct()
                .singleOrNull()
                ?: "both"
        return ScanResult(
            constituents = sortedConstituents,
            mission = mission,
            missionSets = missionSets,
            variantSelection = variantSelection,
            game = game,
            totalSizeBytes = totalSizeBytes,
            importMode =
                if (shouldStoreArchive(
                        requiresExtraction,
                        totalSizeBytes,
                        sortedConstituents,
                    )
                ) {
                    "stored_zip"
                } else {
                    "extracted_bundle"
                },
            readmes = chooseReadmes(sortedConstituents, zipStem),
            archiveFormat = archiveFormat,
        )
    }

    private fun shouldStoreArchive(
        requiresExtraction: Boolean,
        totalSizeBytes: Long,
        constituents: List<Constituent>,
    ): Boolean {
        if (requiresExtraction) return false
        if (totalSizeBytes > DURABLE_EXTRACT_THRESHOLD_BYTES) return false
        return constituents.none { isMissionArchiveRole(it.role) && it.sizeBytes > SMALL_NESTED_ARCHIVE_LIMIT_BYTES }
    }

    private fun playableMissionSets(
        constituents: List<Constituent>,
        missions: List<ParsedMissionDescriptor>,
        onRejectedMission: (String) -> Unit = {},
        includeIncompleteMissions: Boolean = false,
    ): List<MissionSet> =
        missions
            .filter {
                if (!it.valid) onRejectedMission("${it.path}: ${it.problem}")
                it.valid
            }.sortedWith(
                compareBy<ParsedMissionDescriptor> { it.path.lowercase(Locale.US) }
                    .thenBy { it.path },
            ).mapNotNull { mission ->
                val stem = leafName(mission.path).substringBeforeLast('.').lowercase(Locale.US)
                val missionDir = parentPath(mission.path)
                val requiredLevelNames =
                    mission.levelNames
                        .map { leafName(it).lowercase(Locale.US) }
                        .toSet()
                val referencedLevelNames =
                    (mission.levelNames + mission.secretLevelNames)
                        .map { leafName(it).lowercase(Locale.US) }
                        .toSet()
                val inMissionDirectory =
                    constituents.filter { constituent ->
                        constituent.path.equals(mission.path, ignoreCase = true) ||
                            (
                                parentPath(constituent.path).equals(missionDir, ignoreCase = true) &&
                                    isMissionPayload(constituent, stem, referencedLevelNames)
                            )
                    }
                val directLevels =
                    inMissionDirectory
                        .filter { it.name.lowercase(Locale.US) in referencedLevelNames }
                        .map { it.name.lowercase(Locale.US) }
                        .toSet()
                val archivedLevels =
                    inMissionDirectory
                        .filter(::isMissionArchive)
                        .flatMap { it.archiveEntries.orEmpty() }
                        .toSet()
                // The paired engines admit missions with a missing optional secret
                // level and report the failure only if that secret is selected.
                // Every ordinary level must still be present before the launcher
                // advertises the set as playable.
                val missing = requiredLevelNames - (directLevels + archivedLevels)
                if (missing.isNotEmpty()) {
                    val archives =
                        constituents
                            .filter { isMissionArchiveRole(it.role) }
                            .joinToString {
                                "${it.path} (${it.archiveEntries?.size?.toString() ?: "unreadable"} entries)"
                            }
                    onRejectedMission(
                        "${mission.path}: missing levels ${missing.joinToString()}; " +
                            "archives: ${archives.ifEmpty { "none" }}",
                    )
                    // An installed descriptor may outlive its payload. Keep it discoverable,
                    // but reject selection rather than blocking unrelated campaigns at launch
                    if (includeIncompleteMissions) {
                        return@mapNotNull MissionSet(
                            mission,
                            inMissionDirectory,
                            "${mission.displayName}: mission files are incomplete. " +
                                "Reimport this level pack. Missing levels: ${missing.joinToString()}",
                        )
                    }
                    return@mapNotNull null
                }
                MissionSet(mission, inMissionDirectory)
            }

    private data class VariantMissionSet(
        val missionSet: MissionSet,
        val preference: MissionVariantPreference?,
        val rootPath: String,
    )

    private fun selectMissionVariant(missionSets: List<MissionSet>): MissionVariantSelection? {
        val variants =
            missionSets.map { missionSet ->
                val variantDir = parentPath(missionSet.mission.path)
                val preference = missionVariantForDirectoryName(leafName(variantDir))
                VariantMissionSet(missionSet, preference, parentPath(variantDir))
            }
        val selections =
            variants
                .groupBy { variant ->
                    "${variant.rootPath.lowercase(
                        Locale.US,
                    )}\u0000${leafName(variant.missionSet.mission.path).lowercase(Locale.US)}"
                }.values
                .filter { group -> group.all { it.preference != null } }
                .mapNotNull(::selectEquivalentMissionVariantGroup)
        val selection = selections.singleOrNull() ?: return null
        val selectedRoot =
            variants
                .single {
                    it.missionSet.mission.path
                        .equals(selection.selected.missionPath, ignoreCase = true)
                }.rootPath
        val auxiliaryTests =
            missionSets.mapNotNull { missionSet ->
                val missionDir = parentPath(missionSet.mission.path)
                if (!leafName(missionDir).equals("TEST", ignoreCase = true) ||
                    !parentPath(missionDir).equals(selectedRoot, ignoreCase = true) ||
                    !hasPairedMissionArchive(missionSet)
                ) {
                    return@mapNotNull null
                }
                MissionVariant("Test", missionSet.mission.path)
            }
        return selection.copy(excluded = selection.excluded + auxiliaryTests)
    }

    private fun selectEquivalentMissionVariantGroup(variants: List<VariantMissionSet>): MissionVariantSelection? {
        val preferences = variants.map { it.preference }
        if (preferences.size < 2 || preferences.size != preferences.distinct().size) return null
        if (variants.any { !hasPairedMissionArchive(it.missionSet) }) return null
        val identity = missionVariantIdentity(variants.first().missionSet.mission)
        if (variants.drop(1).any { missionVariantIdentity(it.missionSet.mission) != identity }) return null
        val choice = selectPreferredMissionVariant(variants) { it.preference } ?: return null
        val selected = choice.value
        return MissionVariantSelection(
            selected = MissionVariant(choice.preference.displayName, selected.missionSet.mission.path),
            excluded =
                variants
                    .filterNot { it === selected }
                    .map { variant ->
                        MissionVariant(requireNotNull(variant.preference).displayName, variant.missionSet.mission.path)
                    },
        )
    }

    private fun hasPairedMissionArchive(missionSet: MissionSet): Boolean {
        val mission = missionSet.mission
        val missionDir = parentPath(mission.path)
        val missionStem = leafName(mission.path).substringBeforeLast('.')
        return missionSet.constituents.any { constituent ->
            parentPath(constituent.path).equals(missionDir, ignoreCase = true) &&
                constituent.name.substringBeforeLast('.').equals(missionStem, ignoreCase = true) &&
                isMissionArchive(constituent)
        }
    }

    private fun missionVariantIdentity(mission: ParsedMissionDescriptor): List<Any?> =
        listOf(
            mission.game.lowercase(Locale.US),
            mission.type?.trim()?.lowercase(Locale.US),
            mission.displayName.trim().lowercase(Locale.US),
            mission.levelNames.map(::normalizedMissionReference),
            mission.secretLevelNames.map(::normalizedMissionReference),
            mission.secretLevelOrigins,
        )

    private fun normalizedMissionReference(path: String): String =
        normalizeArchivePath(path).trim().lowercase(Locale.US)

    private fun isMissionPayload(
        constituent: Constituent,
        missionStem: String,
        levelNames: Set<String>,
    ): Boolean =
        constituent.name.lowercase(Locale.US) in levelNames ||
            (
                constituent.name.substringBeforeLast('.').lowercase(Locale.US) == missionStem &&
                    isMissionArchive(constituent)
            )

    private fun isMissionArchive(constituent: Constituent): Boolean =
        isMissionArchiveRole(constituent.role) && constituent.archiveEntries != null

    private fun isMissionArchiveRole(role: String): Boolean =
        role == GameFileFormats.MISSION_ZIP_HOG || role == GameFileFormats.MISSION_ZIP_MOD_ARCHIVE

    private fun parentPath(path: String): String = normalizeArchivePath(path).substringBeforeLast('/', "")

    private fun sortedConstituents(constituents: List<Constituent>): List<Constituent> =
        constituents.sortedWith(
            compareBy<Constituent> { PackageDocuments.sortGroup(it.name) }
                .thenBy { it.path.lowercase(Locale.US) },
        )

    private fun chooseReadmes(
        constituents: List<Constituent>,
        zipStem: String?,
    ): List<Constituent> {
        val byPath = constituents.associateBy { it.path }
        return PackageDocuments
            .order(constituents.map { PackageDocument(it.path, it.sizeBytes) }, zipStem)
            .mapNotNull { byPath[it.path] }
    }

    private fun leafName(path: String): String = path.substringAfterLast('/').substringAfterLast('\\')
}
