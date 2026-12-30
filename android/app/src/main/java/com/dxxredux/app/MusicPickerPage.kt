package com.dxxredux.app

import android.content.Context
import android.net.Uri
import android.util.Log
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import com.dxxredux.app.NavigationAlertDialog as AlertDialog
import com.dxxredux.app.NavigationDropdownMenu as DropdownMenu

// Native numeric music types are centralized in SaveMetadataLabels.kt
private const val MUSIC_MODE_MIDI = "midi"
private const val MUSIC_MODE_CD = "cd"
private const val MUSIC_MODE_FILES = "files"

private const val TAG = "DXX-MusicPicker"

internal fun inaccessibleCdSourceFiles(
    filesDir: File,
    source: AudioSourceManager.AudioSource,
    resolveLocalFile: (String) -> File? = { resolveCdAudioSourceFile(filesDir, it) },
    canAccessUri: (uri: String, useFileDescriptor: Boolean) -> Boolean,
): List<String> =
    buildList {
        val bins =
            source.binContentUris.ifEmpty {
                source.binPaths
            }
        val cue = source.cuePath
        (bins.map { "BIN" to it } + listOf("CUE" to cue)).forEach { (kind, path) ->
            val accessible =
                if (path.startsWith("content://")) {
                    canAccessUri(path, true)
                } else {
                    resolveLocalFile(path)?.isFile == true
                }
            if (!accessible) add("$kind: $path")
        }
    }

internal data class CdPreviewTrack(
    val displayName: String,
    val audioTrackOrdinal: Int,
    val physicalTrackNumber: Int?,
)

internal fun buildCdPreviewTracks(
    source: AudioSourceManager.AudioSource,
    firstDisplayTrackNumber: Int,
): List<CdPreviewTrack> =
    (0 until source.audioTrackCount).map { index ->
        val physicalTrackNumber = source.audioTrackNumbers.getOrNull(index)
        val matchedName = physicalTrackNumber?.let(source.trackNames::get).usableTrackName()
        CdPreviewTrack(
            displayName = matchedName ?: "Track ${firstDisplayTrackNumber + index}",
            audioTrackOrdinal = index + 1,
            physicalTrackNumber = physicalTrackNumber,
        )
    }

@Composable
fun MusicPickerPage(
    filesDir: File,
    game: String,
    controllerFocusActive: Boolean = true,
    sectionTarget: String? = null,
    onBack: () -> Unit,
) {
    BackHandler(onBack = onBack)

    val ctx = LocalContext.current
    val prefs = ctx.getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE)
    val scrollState = rememberScrollState()
    val scope = rememberCoroutineScope()
    val initialFocus = remember { FocusRequester() }
    RequestLauncherControllerFocus(initialFocus, controllerFocusActive && sectionTarget == null)

    val launchSource by produceState(MUSIC_MODE_MIDI, game, filesDir) {
        value = withContext(Dispatchers.IO) { ctx.readMusicPrefsForLaunch(game).source }
    }
    var selectedMode by remember(game, filesDir) { mutableStateOf<String?>(null) }
    val musicMode = selectedMode ?: if (launchSource == "mission") MUSIC_MODE_MIDI else launchSource

    // Redbook source management
    val audioSrcManager = remember { AudioSourceManager.forActiveSet(filesDir) }
    var audioSources by remember { mutableStateOf(audioSrcManager.getSources()) }

    LaunchedEffect(audioSources) {
        withContext(Dispatchers.IO) {
            LauncherDebugLog.log(
                "music-settings registry=${audioSrcManager.registryFile()} sources=${audioSources.size}",
            )
            audioSources.forEach { source ->
                val missing =
                    inaccessibleCdSourceFiles(filesDir, source, audioSrcManager::resolveSourceFile) { uri, fd ->
                        canAccessSafUri(ctx, Uri.parse(uri), useFileDescriptor = fd)
                    }
                LauncherDebugLog.log(
                    "music-settings source=${source.id} enabled=${source.enabled} " +
                        "tracks=${source.audioTrackCount} inaccessible=${missing.joinToString(" | ")} " +
                        "original_cue=${source.cueContentUri}",
                )
            }
        }
    }

    // Custom audio set management
    val customMgr = remember { CustomAudioSetManager.forActiveSet(filesDir) }
    var customSets by remember { mutableStateOf(customMgr.getSets()) }

    // Track list preview dialog
    var showTrackPreview by remember { mutableStateOf(false) }

    // Audio file import state
    val mainHandler = remember { android.os.Handler(android.os.Looper.getMainLooper()) }
    var importingFiles by remember { mutableStateOf(false) }
    var importProgressLabel by remember { mutableStateOf("") }
    var importProgressBytes by remember { mutableLongStateOf(0L) }
    var importProgressTotal by remember { mutableLongStateOf(0L) }
    var storageFailureMessage by remember { mutableStateOf<String?>(null) }
    var showAddToSetDialog by remember { mutableStateOf(false) }
    var pendingUris by remember { mutableStateOf<List<Uri>>(emptyList()) }

    val audioFilePicker =
        rememberLauncherForActivityResult(
            ActivityResultContracts.OpenMultipleDocuments(),
        ) { uris ->
            if (uris.isNotEmpty()) {
                pendingUris = uris
                showAddToSetDialog = true
            }
        }

    fun saveMusicMode(mode: String) {
        val existing = NativePilotPreferences.readMusicPrefsForAll(game, filesDir.absolutePath)
        val updated =
            NativePilotPreferences.writeMusicPrefsToAll(
                filesDir.absolutePath,
                mode,
                mode == "mission",
                existing.playOrder,
                existing.volume,
            )
        if (updated < 0) {
            Toast.makeText(ctx, "Could not save the music source", Toast.LENGTH_LONG).show()
            return
        }
        selectedMode = mode
        prefs.edit().putString("music_mode", mode).apply()
    }

    Surface(
        modifier = Modifier.fillMaxSize(),
        color = MaterialTheme.colorScheme.background,
    ) {
        SettingsPageColumn("Music", initialFocus, onBack) {
            Spacer(modifier = Modifier.height(12.dp))

            // Mode selector
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                FilterChip(
                    selected = musicMode == MUSIC_MODE_MIDI,
                    onClick = { saveMusicMode(MUSIC_MODE_MIDI) },
                    label = { Text("MIDI") },
                    modifier =
                        Modifier
                            .weight(
                                1f,
                            ).settingsSectionTarget(SettingsSections.MUSIC_MIDI, sectionTarget)
                            .tvFocusBorder(),
                )
                FilterChip(
                    selected = musicMode == MUSIC_MODE_CD,
                    onClick = { saveMusicMode(MUSIC_MODE_CD) },
                    label = { Text("CD Audio") },
                    modifier =
                        Modifier
                            .weight(
                                1f,
                            ).settingsSectionTarget(SettingsSections.MUSIC_CD, sectionTarget)
                            .tvFocusBorder(),
                )
                FilterChip(
                    selected = musicMode == MUSIC_MODE_FILES,
                    onClick = { saveMusicMode(MUSIC_MODE_FILES) },
                    label = { Text("Audio Files") },
                    modifier =
                        Modifier
                            .weight(
                                1f,
                            ).settingsSectionTarget(SettingsSections.MUSIC_FILES, sectionTarget)
                            .tvFocusBorder(),
                )
            }

            Spacer(modifier = Modifier.height(12.dp))

            Box(modifier = Modifier.weight(1f)) {
                Column(
                    modifier =
                        Modifier
                            .fillMaxSize()
                            .verticalScroll(scrollState),
                ) {
                    when (musicMode) {
                        MUSIC_MODE_MIDI -> {
                            MidiSection(filesDir)
                        }

                        MUSIC_MODE_CD -> {
                            CdAudioSection(
                                audioSrcManager = audioSrcManager,
                                audioSources = audioSources,
                                onSourcesChanged = { audioSources = audioSrcManager.getSources() },
                                onShowTrackPreview = { showTrackPreview = true },
                            )
                        }

                        MUSIC_MODE_FILES -> {
                            AudioFilesSection(
                                customMgr = customMgr,
                                customSets = customSets,
                                onSetsChanged = { customSets = customMgr.getSets() },
                                onAddSet = {
                                    audioFilePicker.launch(
                                        arrayOf(
                                            "audio/mpeg",
                                            "audio/ogg",
                                            "audio/flac",
                                            "audio/*",
                                            "application/zip",
                                            "application/x-7z-compressed",
                                            "application/octet-stream",
                                        ),
                                    )
                                },
                                onShowTrackPreview = { showTrackPreview = true },
                                importingFiles = importingFiles,
                                importProgressLabel = importProgressLabel,
                                importProgressBytes = importProgressBytes,
                                importProgressTotal = importProgressTotal,
                            )
                        }
                    }
                }
                SharedScrollArrows(scrollState)
            }
        }
    }

    // Add-to-set dialog for audio file import
    if (showAddToSetDialog) {
        AddToSetDialog(
            existingSets = customSets,
            defaultName = "Set ${customSets.size + 1}",
            selectedUris = pendingUris,
            onDismiss = {
                showAddToSetDialog = false
                pendingUris = emptyList()
            },
            onConfirm = { targetSetId, newName, copyToStorage ->
                showAddToSetDialog = false
                val uris = pendingUris
                pendingUris = emptyList()
                scope.launch {
                    importingFiles = true
                    importProgressLabel = ""
                    importProgressBytes = 0L
                    importProgressTotal = 0L
                    try {
                        importAudioFiles(ctx, customMgr, newName, uris, targetSetId, copyToStorage) {
                            label,
                            copied,
                            total,
                            ->
                            mainHandler.post {
                                importProgressLabel = label
                                importProgressBytes = copied
                                importProgressTotal = total
                            }
                        }
                        customSets = customMgr.getSets()
                    } catch (e: InsufficientStorageException) {
                        storageFailureMessage = ImportStorageGuard.messageForFailure(e)
                    } finally {
                        importingFiles = false
                        importProgressLabel = ""
                        importProgressBytes = 0L
                        importProgressTotal = 0L
                    }
                }
            },
        )
    }

    storageFailureMessage?.let { message ->
        StorageFailureDialog(message = message, onDismiss = { storageFailureMessage = null })
    }

    // Track preview dialog
    if (showTrackPreview) {
        TrackPreviewDialog(
            musicMode = musicMode,
            audioSources = audioSources,
            customMgr = customMgr,
            onDismiss = { showTrackPreview = false },
        )
    }
}

// ── Mode sections ──────────────────────────────────────────────────

/**
 * Reusable dialog for importing audio files into a new or existing set.
 * Used by both the Music tab picker and the game file picker in SetupActivity.
 *
 * @param existingSets current sets (empty = force "Create new set")
 * @param defaultName pre-filled name for new sets
 * @param selectedUris URIs being imported (used to detect archive-only imports)
 * @param onDismiss called when dialog is cancelled
 * @param onConfirm called with (targetSetId or null for new, setName, copyToStorage)
 */
@Composable
fun AddToSetDialog(
    existingSets: List<CustomAudioSetManager.AudioSet>,
    defaultName: String,
    selectedUris: List<Uri> = emptyList(),
    onDismiss: () -> Unit,
    onConfirm: (targetSetId: String?, newName: String, copyToStorage: Boolean) -> Unit,
) {
    // "Create new set" is index 0, existing sets follow
    val createNewIdx = 0
    var selectedIdx by remember { mutableIntStateOf(createNewIdx) }
    var newName by remember { mutableStateOf(defaultName) }
    var dropdownExpanded by remember { mutableStateOf(false) }

    // Archives (zip/7z/dxa) must always be extracted -- only show "copy" for raw audio
    val ctx = LocalContext.current
    val hasRawAudio =
        remember(selectedUris) {
            selectedUris.any { uri ->
                val name = customAudioDisplayName(ctx, uri) ?: ""
                isCustomAudioFile(name)
            }
        }
    var copyToStorage by remember { mutableStateOf(true) }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Import Audio Files") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (existingSets.isNotEmpty()) {
                    // Destination selector
                    Text("Add to:", fontSize = 13.sp)
                    Box {
                        OutlinedButton(
                            onClick = { dropdownExpanded = true },
                            modifier = Modifier.fillMaxWidth(),
                            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 8.dp),
                        ) {
                            Text(
                                if (selectedIdx == createNewIdx) {
                                    "Create new set"
                                } else {
                                    existingSets[selectedIdx - 1].label
                                },
                                modifier = Modifier.weight(1f),
                                fontSize = 13.sp,
                            )
                            Icon(Icons.Filled.KeyboardArrowDown, "Expand", Modifier.size(16.dp))
                        }
                        DropdownMenu(
                            expanded = dropdownExpanded,
                            onDismissRequest = { dropdownExpanded = false },
                        ) {
                            DropdownMenuItem(
                                text = { Text("Create new set") },
                                onClick = {
                                    selectedIdx = createNewIdx
                                    dropdownExpanded = false
                                },
                            )
                            existingSets.forEachIndexed { i, set ->
                                DropdownMenuItem(
                                    text = { Text("${set.label} (${set.files.size} files)") },
                                    onClick = {
                                        selectedIdx = i + 1
                                        dropdownExpanded = false
                                    },
                                )
                            }
                        }
                    }
                }
                // Name field (only when creating new)
                if (selectedIdx == createNewIdx) {
                    OutlinedTextField(
                        value = newName,
                        onValueChange = { newName = it },
                        singleLine = true,
                        label = { Text("Set name") },
                        modifier = Modifier.fillMaxWidth().dpadTextFieldNavigation(),
                    )
                }
                // Copy checkbox -- only for raw audio; archives always extract
                if (hasRawAudio) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.clickable { copyToStorage = !copyToStorage },
                    ) {
                        Checkbox(
                            checked = copyToStorage,
                            onCheckedChange = { copyToStorage = it },
                            modifier = Modifier.size(20.dp).tvFocusBorder(),
                        )
                        Spacer(modifier = Modifier.width(8.dp))
                        Text("Copy individual tracks to app storage", fontSize = 13.sp)
                    }
                    if (!copyToStorage) {
                        Text(
                            "Keep individual tracks in their original locations for playback. " +
                                "Tracks inside archives are always copied",
                            fontSize = 11.sp,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        },
        confirmButton = {
            val canConfirm = selectedIdx != createNewIdx || newName.isNotBlank()
            TextButton(
                onClick = {
                    val targetId = if (selectedIdx == createNewIdx) null else existingSets[selectedIdx - 1].id
                    val name = newName.trim().ifEmpty { defaultName }
                    onConfirm(targetId, name, copyToStorage)
                },
                enabled = canConfirm,
            ) { Text("OK") }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text("Cancel") }
        },
    )
}

@Composable
private fun MidiSection(filesDir: File) {
    val ctx = LocalContext.current
    val preferences = remember(ctx) { ctx.getSharedPreferences("dxx_prefs", Context.MODE_PRIVATE) }
    val scope = rememberCoroutineScope()

    var enumResult by remember { mutableStateOf<MidiEnumerationBridge.EnumerationResult?>(null) }
    var enumerating by remember { mutableStateOf(false) }
    var archiveSources by remember { mutableStateOf(emptyMap<String, MusicEditorArchiveSource>()) }
    val stageManager = remember(ctx) { MissionZipMusicStageManager(ctx.cacheDir) }
    var selectedSource by remember { mutableStateOf<MidiEnumerationBridge.SourceInfo?>(null) }
    var previewAutoPlay by remember { mutableStateOf(false) }
    var previewTrack by remember { mutableStateOf<MidiEnumerationBridge.TrackInfo?>(null) }
    var previewSource by remember { mutableStateOf<MidiEnumerationBridge.SourceInfo?>(null) }

    // Initialize the renderer and enumerate on first composition
    LaunchedEffect(Unit) {
        enumerating = true
        withContext(Dispatchers.IO) {
            MidiPreviewBridge.init(ctx)
            val setDir = FileSetManager(filesDir).let { it.getSetDir(it.getActive()) }
            val nativeResult = MidiEnumerationBridge.enumerateTracks(setDir.absolutePath)
            val imported = loadMusicEditorArchiveSources(ModManager(filesDir, ctx, setDir))
            archiveSources = imported.associateBy { it.info.id }
            enumResult =
                nativeResult.copy(
                    sources = orderedMidiEditorSources(nativeResult.sources + imported.map { it.info }),
                )
        }
        enumerating = false
        // Missing sources fall back without overwriting the user's saved choice
        selectedSource =
            preferredMidiEditorSource(
                enumResult?.sources.orEmpty(),
                preferences.getString(PREF_MIDI_EDITOR_SOURCE, null),
            )
    }

    Text(
        "MIDI music from game data and imported levels/mods, played using the sound profile below",
        fontSize = 13.sp,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )

    SoundfontSelector()

    Spacer(modifier = Modifier.height(8.dp))

    if (enumerating) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
            Spacer(modifier = Modifier.width(8.dp))
            Text("Scanning game files...", fontSize = 12.sp)
        }
        return
    }

    val sources = enumResult?.sources ?: emptyList()
    if (sources.isEmpty()) {
        Text(
            if (enumResult?.complete == false) {
                "MIDI scan failed for one or more HOG files. Check diagnostics and re-import game data."
            } else {
                "No MIDI tracks found. Import game data files first."
            },
            fontSize = 12.sp,
            color =
                if (enumResult?.complete == false) {
                    MaterialTheme.colorScheme.error
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant
                },
        )
        return
    }

    if (enumResult?.complete == false) {
        Text(
            "Some HOG files could not be scanned; the list below is incomplete.",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.error,
        )
        Spacer(modifier = Modifier.height(8.dp))
    }

    // Source selector dropdown
    var sourceExpanded by remember { mutableStateOf(false) }
    Box(modifier = Modifier.fillMaxWidth()) {
        OutlinedButton(
            onClick = { sourceExpanded = !sourceExpanded },
            modifier = Modifier.fillMaxWidth().tvFocusBorder(),
        ) {
            Text(
                selectedSource?.let { "${it.label} (${it.tracks.size} tracks)" } ?: "Select source",
                fontSize = 13.sp,
                modifier = Modifier.weight(1f),
            )
            Icon(
                if (sourceExpanded) Icons.Filled.KeyboardArrowUp else Icons.Filled.KeyboardArrowDown,
                contentDescription = if (sourceExpanded) "Collapse sources" else "Expand sources",
                modifier = Modifier.size(18.dp),
            )
        }
        DropdownMenu(expanded = sourceExpanded, onDismissRequest = { sourceExpanded = false }) {
            sources.forEach { src ->
                DropdownMenuItem(
                    text = {
                        Text(
                            "${src.label} (${src.tracks.size} tracks)",
                            fontSize = 13.sp,
                        )
                    },
                    onClick = {
                        selectedSource = src
                        preferences.edit().putString(PREF_MIDI_EDITOR_SOURCE, src.id).apply()
                        sourceExpanded = false
                    },
                )
            }
        }
    }

    Spacer(modifier = Modifier.height(8.dp))

    // Track list
    val currentSource = selectedSource
    if (currentSource != null && currentSource.tracks.isNotEmpty()) {
        Text(
            "${currentSource.tracks.size} tracks",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(modifier = Modifier.height(4.dp))

        currentSource.tracks.forEachIndexed { idx, track ->
            Surface(
                modifier =
                    Modifier
                        .fillMaxWidth()
                        .clickable {
                            previewAutoPlay = false
                            previewTrack = track
                            previewSource = currentSource
                        },
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.3f),
                shape = MaterialTheme.shapes.small,
            ) {
                Row(
                    modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        "${idx + 1}.",
                        fontSize = 12.sp,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.width(28.dp),
                    )
                    Text(
                        archiveSources[currentSource.id]?.tracks?.get(track.filename)?.displayName
                            ?: track.metadata?.display_name?.takeIf { it.isNotBlank() } ?: track.filename,
                        fontSize = 13.sp,
                        modifier = Modifier.weight(1f),
                    )
                    if (track.duration_ms > 0) {
                        val s = track.duration_ms / 1000
                        Text(
                            "%d:%02d".format(s / 60, s % 60),
                            fontSize = 12.sp,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
            Spacer(modifier = Modifier.height(2.dp))
        }
    }

    // Preview dialog
    if (previewTrack != null && previewSource != null) {
        val queue = previewSource!!.tracks
        val onSkip: ((Int) -> Unit)? =
            if (queue.size > 1) {
                { direction ->
                    val index = queue.indexOf(previewTrack)
                    queue.getOrNull(index + direction)?.let {
                        previewAutoPlay = true
                        previewTrack = it
                    }
                }
            } else {
                null
            }
        val dismissPreview = {
            previewTrack = null
            previewSource = null
        }
        androidx.compose.runtime.key(previewSource!!.id, previewTrack!!.filename) {
            val archiveSource = archiveSources[previewSource!!.id]
            val archiveTrack = archiveSource?.tracks?.get(previewTrack!!.filename)
            if (archiveSource != null && archiveTrack != null) {
                MidiBytesPreviewDialog(
                    autoPlay = previewAutoPlay,
                    onSkip = onSkip,
                    title = "MIDI Preview",
                    trackName = archiveTrack.displayName,
                    detailLines = listOf("Source: ${archiveSource.info.label}"),
                    isHmp = GameFileFormats.isHmpExtension(archiveTrack.extension),
                    loadBytes = { stageManager.readMidiTrackBytes(archiveSource.catalog, archiveTrack) },
                    loadMetadata = {
                        stageManager.readMidiTrackBytes(archiveSource.catalog, archiveTrack)?.let {
                            MidiMetadataBridge.parse(
                                it,
                                GameFileFormats.isHmpExtension(archiveTrack.extension),
                                archiveTrack.sourceRelativeName,
                            )
                        }
                    },
                    onDismiss = dismissPreview,
                )
            } else {
                MidiTrackPreviewDialog(
                    autoPlay = previewAutoPlay,
                    onSkip = onSkip,
                    track = previewTrack!!,
                    source = previewSource!!,
                    onDismiss = dismissPreview,
                )
            }
        }
    }
}

@Composable
private fun MidiTrackPreviewDialog(
    track: MidiEnumerationBridge.TrackInfo,
    source: MidiEnumerationBridge.SourceInfo,
    onDismiss: () -> Unit,
    autoPlay: Boolean = false,
    onSkip: ((Int) -> Unit)? = null,
) {
    val detailLines =
        buildList {
            add("Source: ${source.label}")
            if (track.duration_ms > 0) add("Duration: ${formatPreviewTime(track.duration_ms)}")
        }
    MidiBytesPreviewDialog(
        autoPlay = autoPlay,
        onSkip = onSkip,
        title = "MIDI Preview",
        trackName = track.filename,
        detailLines = detailLines,
        isHmp = GameFileFormats.isHmpExtension(GameFileFormats.extensionOf(track.filename)),
        loadBytes = { MidiPreviewBridge.readHogEntry(source.hog, track.filename) },
        hogPath = source.hog,
        loadMetadata = { track.metadata },
        onDismiss = onDismiss,
    )
}

@Composable
private fun CdAudioSection(
    audioSrcManager: AudioSourceManager,
    audioSources: List<AudioSourceManager.AudioSource>,
    onSourcesChanged: () -> Unit,
    onShowTrackPreview: () -> Unit,
) {
    val ctx = LocalContext.current
    val filesDir = ctx.filesDir
    Text(
        "Redbook CD audio from disc images (BIN/CUE or GOG/INST).",
        fontSize = 13.sp,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    Spacer(modifier = Modifier.height(8.dp))

    if (audioSources.isEmpty()) {
        Text(
            "No audio sources registered. Import disc images from the " +
                "main setup screen using the file picker.",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(start = 4.dp),
        )
    } else {
        // Confirmation dialog state for source removal
        var removeConfirmId by remember { mutableStateOf<String?>(null) }
        val removeConfirmLabel = audioSources.firstOrNull { it.id == removeConfirmId }?.discLabel

        // Source info dialog state
        var infoSource by remember { mutableStateOf<AudioSourceManager.AudioSource?>(null) }

        if (removeConfirmId != null && removeConfirmLabel != null) {
            val filesDir = LocalContext.current.filesDir
            val ctx = LocalContext.current
            val removeSource = audioSources.firstOrNull { it.id == removeConfirmId }
            val isSafSource = removeSource?.let(::hasSafLinkedCdContent) == true
            val managedArtifacts =
                removeSource?.let { src -> getManagedInternalArtifactPaths(filesDir, listOf(src)) } ?: emptySet()
            val filesInManagedStorage = managedArtifacts.any { File(it).exists() }
            val generatedFilesInManagedStorage =
                managedArtifacts.any { path ->
                    val file = File(path)
                    file.exists() && isGeneratedMergedStorageArtifact(file)
                }
            AlertDialog(
                onDismissRequest = { removeConfirmId = null },
                title = { Text("Remove source") },
                text = {
                    Column {
                        Text("Remove \"$removeConfirmLabel\"?")
                        Spacer(modifier = Modifier.height(8.dp))
                        Text(
                            when {
                                isSafSource -> {
                                    "Source reference will be removed. Original files on external storage are not affected"
                                }

                                generatedFilesInManagedStorage -> {
                                    "Generated audio files in import storage will be deleted. Re-import from original source to restore"
                                }

                                filesInManagedStorage -> {
                                    "Local helper or imported audio files will be deleted. Original files outside app storage are not affected"
                                }

                                else -> {
                                    "The BIN/CUE disc files will remain on disk"
                                }
                            },
                            fontSize = 11.sp,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                },
                confirmButton = {
                    TextButton(onClick = {
                        val src =
                            removeSource ?: run {
                                removeConfirmId = null
                                return@TextButton
                            }
                        audioSrcManager.removeSource(src.id, ctx)
                        removeConfirmId = null
                        onSourcesChanged()
                    }) { Text(if (filesInManagedStorage) "Delete" else "Remove") }
                },
                dismissButton = {
                    TextButton(onClick = { removeConfirmId = null }) { Text("Cancel") }
                },
            )
        }

        // Source info dialog
        infoSource?.let { src ->
            val filesDir = LocalContext.current.filesDir
            AlertDialog(
                onDismissRequest = { infoSource = null },
                title = { Text("Source Info", fontSize = 16.sp) },
                text = {
                    val infoScroll = rememberScrollState()
                    Box(modifier = Modifier.heightIn(max = 400.dp)) {
                        Column(
                            modifier = Modifier.verticalScroll(infoScroll),
                            verticalArrangement = Arrangement.spacedBy(4.dp),
                        ) {
                            Text(src.discLabel, fontSize = 13.sp, fontWeight = FontWeight.Medium)
                            Text("Audio tracks: ${src.audioTrackCount}", fontSize = 12.sp)
                            Text("Total tracks: ${src.trackCount}", fontSize = 12.sp)
                            if (hasSafLinkedCdContent(src)) {
                                Text("Source: SAF reference (not copied)", fontSize = 12.sp)
                                Text("CUE: ${src.cuePath} (local copy)", fontSize = 12.sp)
                                Text("BIN: ${src.binPaths.joinToString(", ")}", fontSize = 12.sp)
                            } else {
                                val localBinContentUris = src.binContentUris.filter(::isLocalCdContentPath)
                                val binPaths =
                                    localBinContentUris
                                        .takeIf { it.isNotEmpty() }
                                        ?: src.binPaths.map { resolveCdAudioSourceFile(filesDir, it).absolutePath }
                                Text(
                                    "CUE: ${resolveCdAudioSourceFile(filesDir, src.cuePath).absolutePath}",
                                    fontSize = 12.sp,
                                )
                                Text(
                                    "BIN: ${binPaths.joinToString(", ")}",
                                    fontSize = 12.sp,
                                )
                            }
                            if (src.discId != "unknown") {
                                Text("Disc ID: ${src.discId}", fontSize = 12.sp)
                            }
                            val matched = src.trackNames.values.count { it.usableTrackName() != null }
                            if (matched > 0) {
                                Text(
                                    "$matched/${src.audioTrackCount} tracks identified",
                                    fontSize = 12.sp,
                                    color = MaterialTheme.colorScheme.primary,
                                )
                            }
                        }
                        SharedScrollArrows(infoScroll)
                    }
                },
                confirmButton = {
                    TextButton(onClick = { infoSource = null }) { Text("Close") }
                },
            )
        }

        Text(
            "Audio Sources:",
            fontSize = 13.sp,
            fontWeight = FontWeight.SemiBold,
            modifier = Modifier.padding(bottom = 4.dp),
        )
        audioSources.forEachIndexed { index, src ->
            val inaccessible by produceState<List<String>>(emptyList(), src) {
                value =
                    withContext(Dispatchers.IO) {
                        inaccessibleCdSourceFiles(filesDir, src, audioSrcManager::resolveSourceFile) { uri, fd ->
                            canAccessSafUri(ctx, Uri.parse(uri), useFileDescriptor = fd)
                        }
                    }
            }
            if (inaccessible.isNotEmpty()) {
                Text(
                    "${src.discLabel}: unavailable files. Reimport the source to restore access.\n" +
                        inaccessible.joinToString("\n"),
                    fontSize = 12.sp,
                    color = MaterialTheme.colorScheme.error,
                )
            }
            AudioSourceRow(
                src = src,
                index = index,
                total = audioSources.size,
                onToggle = { checked ->
                    audioSrcManager.setEnabled(src.id, checked)
                    onSourcesChanged()
                },
                onMove = { target ->
                    audioSrcManager.swapOrder(src.id, audioSources[target].id)
                    onSourcesChanged()
                },
                onRemove = { removeConfirmId = src.id },
                onInfo = { infoSource = src },
            )
        }

        Spacer(modifier = Modifier.height(8.dp))
        OutlinedButton(
            onClick = onShowTrackPreview,
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp),
            modifier = Modifier.height(32.dp),
        ) {
            Text("Preview Track List", fontSize = 12.sp)
        }
    }
}

@Composable
private fun AudioFilesSection(
    customMgr: CustomAudioSetManager,
    customSets: List<CustomAudioSetManager.AudioSet>,
    onSetsChanged: () -> Unit,
    onAddSet: () -> Unit,
    onShowTrackPreview: () -> Unit,
    importingFiles: Boolean,
    importProgressLabel: String,
    importProgressBytes: Long,
    importProgressTotal: Long,
) {
    Text(
        "Custom audio files (MP3, OGG, FLAC) used as jukebox music.",
        fontSize = 13.sp,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    Spacer(modifier = Modifier.height(8.dp))

    // Delete confirmation dialog state
    var removeConfirmId by remember { mutableStateOf<String?>(null) }
    val removeConfirmSet = customSets.firstOrNull { it.id == removeConfirmId }

    // Set info dialog state
    var infoSet by remember { mutableStateOf<CustomAudioSetManager.AudioSet?>(null) }

    if (removeConfirmId != null && removeConfirmSet != null) {
        val copiedCount = removeConfirmSet.files.size - removeConfirmSet.referencedUris.size
        val refCount = removeConfirmSet.referencedUris.size
        val hasOnlyRefs = copiedCount <= 0
        AlertDialog(
            onDismissRequest = { removeConfirmId = null },
            title = { Text(if (hasOnlyRefs) "Remove set" else "Delete set") },
            text = {
                Column {
                    if (hasOnlyRefs) {
                        Text("Remove \"${removeConfirmSet.label}\"? ($refCount referenced files will be unlinked)")
                    } else if (refCount > 0) {
                        Text("Remove \"${removeConfirmSet.label}\"?")
                        Spacer(modifier = Modifier.height(4.dp))
                        Text(
                            "$copiedCount copied file(s) will be deleted. $refCount referenced file(s) will be unlinked",
                            fontSize = 11.sp,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    } else {
                        Text("Delete \"${removeConfirmSet.label}\" and its ${removeConfirmSet.files.size} audio files?")
                    }
                    Spacer(modifier = Modifier.height(8.dp))
                    Text(
                        if (hasOnlyRefs) {
                            "Source reference will be removed. Original files on external storage are not affected"
                        } else {
                            "Extracted audio files in app storage will be deleted. Re-import from original source to restore"
                        },
                        fontSize = 11.sp,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            },
            confirmButton = {
                TextButton(onClick = {
                    customMgr.removeSet(removeConfirmId!!, deleteFiles = true)
                    removeConfirmId = null
                    onSetsChanged()
                }) { Text(if (hasOnlyRefs) "Remove" else "Delete") }
            },
            dismissButton = {
                TextButton(onClick = { removeConfirmId = null }) { Text("Cancel") }
            },
        )
    }

    // Set info dialog
    infoSet?.let { set ->
        AlertDialog(
            onDismissRequest = { infoSet = null },
            title = { Text("Set Info", fontSize = 16.sp) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(set.label, fontSize = 13.sp, fontWeight = FontWeight.Medium)
                    Text("Files: ${set.files.size}", fontSize = 12.sp)
                    val matched = set.trackNames.values.count { it.usableTrackName() != null }
                    if (matched > 0) {
                        Text(
                            "$matched/${set.files.size} tracks identified",
                            fontSize = 12.sp,
                            color = MaterialTheme.colorScheme.primary,
                        )
                    }
                    if (set.files.isNotEmpty()) {
                        Spacer(modifier = Modifier.height(4.dp))
                        Text("Files:", fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
                        set.files.sorted().forEach { f ->
                            val name =
                                set.trackNames[f].usableTrackName() ?: set.embeddedTrackNames[f].usableTrackName()
                            val label = name?.let { "$f - $it" } ?: f
                            Text(label, fontSize = 10.sp)
                        }
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = { infoSet = null }) { Text("Close") }
            },
        )
    }

    if (customSets.isEmpty() && !importingFiles) {
        Text(
            "No audio file sets added. Tap \"Add Set\" to import audio files.",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(start = 4.dp),
        )
    }

    customSets.forEachIndexed { index, set ->
        Row(
            modifier =
                Modifier
                    .fillMaxWidth()
                    .padding(start = 4.dp, bottom = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Checkbox(
                checked = set.enabled,
                onCheckedChange = { checked ->
                    customMgr.setEnabled(set.id, checked)
                    onSetsChanged()
                },
                modifier = Modifier.size(20.dp).tvFocusBorder(),
            )
            Spacer(modifier = Modifier.width(6.dp))
            Text(
                text = "${set.label} (${set.files.size} files)",
                fontSize = 12.sp,
                color =
                    if (set.enabled) {
                        MaterialTheme.colorScheme.onSurface
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    },
                modifier = Modifier.weight(1f).clickable { infoSet = set },
            )
            LoadOrderButtons(
                index = index,
                total = customSets.size,
                onMove = { target ->
                    customMgr.swapOrder(set.id, customSets[target].id)
                    onSetsChanged()
                },
                onRemove = { removeConfirmId = set.id },
            )
        }
    }

    if (importingFiles) {
        Column(modifier = Modifier.padding(start = 4.dp, top = 4.dp, end = 4.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                CircularProgressIndicator(modifier = Modifier.size(16.dp), strokeWidth = 2.dp)
                Spacer(modifier = Modifier.width(8.dp))
                Text("Importing files...", fontSize = 12.sp)
            }
            if (importProgressLabel.isNotEmpty()) {
                Spacer(modifier = Modifier.height(4.dp))
                Text(importProgressLabel, fontSize = 11.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Spacer(modifier = Modifier.height(4.dp))
            if (importProgressTotal > 0L) {
                val progress = (importProgressBytes.toFloat() / importProgressTotal.toFloat()).coerceIn(0f, 1f)
                LinearProgressIndicator(progress = { progress }, modifier = Modifier.fillMaxWidth().height(4.dp))
            } else {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth().height(4.dp))
            }
        }
    }

    Spacer(modifier = Modifier.height(8.dp))
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        OutlinedButton(
            onClick = onAddSet,
            contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp),
            modifier = Modifier.height(32.dp),
            enabled = !importingFiles,
        ) {
            Text("Add Set", fontSize = 12.sp)
        }
        if (customSets.isNotEmpty()) {
            OutlinedButton(
                onClick = onShowTrackPreview,
                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp),
                modifier = Modifier.height(32.dp),
            ) {
                Text("Preview Track List", fontSize = 12.sp)
            }
        }
    }
}

// ── Track preview dialog ───────────────────────────────────────────

@Composable
private fun TrackPreviewDialog(
    musicMode: String,
    audioSources: List<AudioSourceManager.AudioSource>,
    customMgr: CustomAudioSetManager,
    onDismiss: () -> Unit,
) {
    val closeFocus = remember { FocusRequester() }
    val title =
        if (musicMode == MUSIC_MODE_CD) "CD Audio Track Order" else "Audio File Playlist"

    var previewAutoPlay by remember { mutableStateOf(false) }

    // Track info tap state
    var infoTrack by remember { mutableStateOf<CustomAudioSetManager.TrackDetail?>(null) }

    // CD track tap state for mini player
    data class CdTrackInfo(
        val name: String,
        val audioTrackIdx: Int,
        val source: AudioSourceManager.AudioSource,
    )
    var cdPreviewTrack by remember { mutableStateOf<CdTrackInfo?>(null) }

    data class TrackRow(
        val display: String,
        val sourceLabel: String,
        val detail: CustomAudioSetManager.TrackDetail?,
        val cdInfo: CdTrackInfo? = null,
    )

    val tracks: List<TrackRow> =
        if (musicMode == MUSIC_MODE_CD) {
            val sources = audioSources.filter { it.enabled }
            if (sources.isEmpty()) {
                listOf(TrackRow("(no sources enabled)", "", null))
            } else {
                var trackNum = 1
                sources.flatMap { src ->
                    val sourceTracks = buildCdPreviewTracks(src, trackNum)
                    trackNum += sourceTracks.size
                    sourceTracks.map { track ->
                        val info = CdTrackInfo(track.displayName, track.audioTrackOrdinal, src)
                        TrackRow(track.displayName, src.discLabel, null, info)
                    }
                }
            }
        } else {
            val detailed = customMgr.getDetailedTrackList()
            if (detailed.isEmpty()) {
                listOf(TrackRow("(no files)", "", null))
            } else {
                detailed.map { d ->
                    TrackRow(d.matchedName ?: d.embeddedName ?: d.filename, d.setLabel, d)
                }
            }
        }

    AlertDialog(
        modifier = Modifier.repeatVerticalDpadFocus(closeFocus),
        onDismissRequest = onDismiss,
        title = { Text(title, fontSize = 16.sp) },
        text = {
            val dialogScroll = rememberScrollState()
            Box(modifier = Modifier.heightIn(max = 400.dp)) {
                Column(modifier = Modifier.verticalScroll(dialogScroll)) {
                    Text(
                        "Tap a track to open playback controls",
                        fontSize = 12.sp,
                        modifier = Modifier.padding(bottom = 8.dp),
                    )
                    tracks.forEachIndexed { i, row ->
                        Row(
                            modifier =
                                Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = 48.dp)
                                    .then(
                                        when {
                                            row.cdInfo != null -> {
                                                Modifier.clickable {
                                                    previewAutoPlay = false
                                                    cdPreviewTrack =
                                                        row.cdInfo
                                                }
                                            }

                                            row.detail != null -> {
                                                Modifier.clickable {
                                                    previewAutoPlay = false
                                                    infoTrack = row.detail
                                                }
                                            }

                                            else -> {
                                                Modifier
                                            }
                                        },
                                    ).padding(vertical = 6.dp),
                        ) {
                            Text(
                                "${i + 1}.",
                                fontSize = 11.sp,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.width(28.dp),
                            )
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    row.display,
                                    fontSize = 14.sp,
                                )
                                if (row.sourceLabel.isNotEmpty()) {
                                    Text(
                                        row.sourceLabel,
                                        fontSize = 11.sp,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                            }
                        }
                    }
                }
                SharedScrollArrows(dialogScroll)
            }
        },
        confirmButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.focusRequester(closeFocus)) { Text("Close") }
        },
    )

    // Track info sub-dialog (audio files) with mini player
    infoTrack?.let { track ->
        val queue = tracks.mapNotNull { it.detail }
        androidx.compose.runtime.key(track.setId, track.filename) {
            AudioFileDetailDialog(
                autoPlay = previewAutoPlay,
                onSkip =
                    if (queue.size > 1) {
                        { direction ->
                            queue.getOrNull(queue.indexOf(infoTrack) + direction)?.let {
                                previewAutoPlay = true
                                infoTrack = it
                            }
                        }
                    } else {
                        null
                    },
                track = track,
                onDismiss = { infoTrack = null },
            )
        }
    }

    // CD track mini player dialog
    cdPreviewTrack?.let { info ->
        val queue = tracks.mapNotNull { it.cdInfo }
        androidx.compose.runtime.key(info) {
            CdTrackDetailDialog(
                autoPlay = previewAutoPlay,
                onSkip =
                    if (queue.size > 1) {
                        { direction ->
                            queue.getOrNull(queue.indexOf(cdPreviewTrack) + direction)?.let {
                                previewAutoPlay = true
                                cdPreviewTrack = it
                            }
                        }
                    } else {
                        null
                    },
                trackName = info.name,
                audioTrackIdx = info.audioTrackIdx,
                source = info.source,
                onDismiss = { cdPreviewTrack = null },
            )
        }
    }
}

// ── CD track detail dialog with mini player ────────────────────────

@Composable
private fun CdTrackDetailDialog(
    trackName: String,
    audioTrackIdx: Int,
    source: AudioSourceManager.AudioSource,
    onDismiss: () -> Unit,
    autoPlay: Boolean = false,
    onSkip: ((Int) -> Unit)? = null,
) {
    val ctx = LocalContext.current
    val media =
        rememberNativePreviewSession(trackName, autoPlay, CdPreviewBridge, onSkip) { generation ->
            try {
                val started =
                    withContext(Dispatchers.IO) {
                        CdPreviewBridge.start(ctx, source, audioTrackIdx, generation)
                    }
                if (!started) {
                    LauncherDebugLog.log(
                        "launcher-cd-preview-open-fail disc=${source.discLabel} track=$audioTrackIdx reason=start-false",
                    )
                    Toast.makeText(ctx, "Could not open this CD audio track", Toast.LENGTH_LONG).show()
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: SecurityException) {
                LauncherDebugLog.log(
                    "launcher-cd-preview-open-fail disc=${source.discLabel} track=$audioTrackIdx reason=security",
                )
                Log.w(TAG, "CD preview lost SAF permission for ${source.discLabel}", e)
                Toast
                    .makeText(
                        ctx,
                        "This CD audio source no longer has file access. Re-import it from the folder or file picker",
                        Toast.LENGTH_LONG,
                    ).show()
            } catch (e: Exception) {
                LauncherDebugLog.log(
                    "launcher-cd-preview-open-fail disc=${source.discLabel} track=$audioTrackIdx reason=open-exception",
                )
                Log.e(TAG, "CD preview open failed for ${source.discLabel}", e)
                Toast.makeText(ctx, "Could not open this CD audio track", Toast.LENGTH_LONG).show()
            }
        }

    PreviewPlayerDialog("Track Preview", media, onDismiss) {
        Text(trackName, fontSize = 14.sp, fontWeight = FontWeight.Medium)
        Text(
            "Disc: ${source.discLabel}",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(
            "Track $audioTrackIdx",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        val durationMs = media.playback.durationMs
        if (durationMs > 0) {
            Text(
                "Duration: ${formatPreviewTime(durationMs)}",
                fontSize = 12.sp,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

// ── Audio file detail dialog with mini player ──────────────────────

@Composable
private fun AudioFileDetailDialog(
    track: CustomAudioSetManager.TrackDetail,
    onDismiss: () -> Unit,
    autoPlay: Boolean = false,
    onSkip: ((Int) -> Unit)? = null,
) {
    val context = LocalContext.current
    val linked = track.referencedUri?.let(Uri::parse)
    val lines =
        buildList {
            add(AudioFilePreviewLine("File: ${track.filename}"))
            add(AudioFilePreviewLine("Set: ${track.setLabel}"))
            add(
                AudioFilePreviewLine(
                    if (linked ==
                        null
                    ) {
                        "Path: ${track.file.relativeToOrSelf(context.filesDir)}"
                    } else {
                        "Linked file: $linked"
                    },
                    small = true,
                ),
            )
            if (track.matchedName != null) {
                val detail =
                    buildString {
                        append("Matched: ${track.matchedName}")
                        if (track.trackNum != null) append(" (Track ${track.trackNum})")
                        if (track.confidence != null) append(" [${"%d".format((track.confidence * 100).toInt())}%]")
                    }
                add(AudioFilePreviewLine(detail, primary = true))
            } else if (track.embeddedName != null) {
                add(AudioFilePreviewLine("Embedded: ${track.embeddedName}", primary = true))
            } else {
                add(AudioFilePreviewLine("No fingerprint match", small = true))
            }
        }
    AudioFilePreviewDialog(
        autoPlay = autoPlay,
        onSkip = onSkip,
        title = "Track Info",
        audioFile = track.file,
        linkedUri = linked,
        lines = lines,
        loadMetadata = {
            val extension = GameFileFormats.extensionOf(track.filename)
            val metadata =
                if (linked == null) {
                    AudioTagMetadataBridge.parsePath(track.file, extension)
                } else {
                    context.contentResolver.withAudioFile(linked) { AudioTagMetadataBridge.parsePath(it, extension) }
                }
            metadata
                ?.let(::audioTagMetadataPrintout)
                ?.map { AudioFilePreviewLine(it) }
                ?: emptyList()
        },
        onDismiss = onDismiss,
    )
}
