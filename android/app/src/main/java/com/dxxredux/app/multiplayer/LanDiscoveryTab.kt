package com.dxxredux.app.multiplayer

import android.Manifest
import android.app.Activity
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Card
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import com.dxxredux.app.BuildInfo
import com.dxxredux.app.Button
import com.dxxredux.app.ModManager
import com.dxxredux.app.OutlinedButton
import com.dxxredux.app.TextButton
import com.dxxredux.app.VisualReplacementPolicy
import com.dxxredux.app.formatBinarySize
import com.dxxredux.app.lobby.LobbyService
import com.dxxredux.app.tvFocusBorder
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.net.Inet4Address
import java.net.NetworkInterface
import com.dxxredux.app.NavigationAlertDialog as AlertDialog

// Address caching for LAN dialogs -- see RecentAddressPrefs.kt
private val LanIpsPrefs = RecentAddressPrefs.LAN_IPS

/** Once-per-process default IP prefix derived from the device's own IPv4 address. */
private var defaultIpPrefix: String? = null
private var defaultIpPrefixInitialized = false

private fun Context.hasLanPermission(): Boolean =
    Build.VERSION.SDK_INT < 33 ||
        ContextCompat.checkSelfPermission(this, Manifest.permission.NEARBY_WIFI_DEVICES) ==
        PackageManager.PERMISSION_GRANTED

private fun getDefaultIpPrefix(): String {
    if (!defaultIpPrefixInitialized) {
        defaultIpPrefixInitialized = true
        val ips = getLocalIpAddresses()
        if (ips.isNotEmpty()) {
            val parts = ips[0].split(".")
            if (parts.size == 4) {
                defaultIpPrefix = "${parts[0]}.${parts[1]}.${parts[2]}."
            }
        }
    }
    return defaultIpPrefix ?: ""
}

@Composable
fun LanDiscoveryTab(
    callsign: String,
    onLaunchGame: (GameLaunchInfo) -> Unit,
    onLaunchRequested: (String) -> Unit,
    lanJoinRequest: LanJoinRequest? = null,
    onLanJoinConsumed: () -> Unit = {},
    onInvitationScanned: ((String) -> Unit)? = null,
) {
    val joinedLobby by LobbyService.joinedLobby.collectAsState()
    val context = LocalContext.current
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val currentCallsign by rememberUpdatedState(callsign)

    DisposableEffect(lifecycle, context) {
        val observer =
            LifecycleEventObserver { _, event ->
                when (event) {
                    Lifecycle.Event.ON_PAUSE -> LobbyService.notifyAppBackgrounded()
                    Lifecycle.Event.ON_RESUME -> LobbyService.notifyAppResumed(context, currentCallsign)
                    else -> Unit
                }
            }
        lifecycle.addObserver(observer)
        onDispose { lifecycle.removeObserver(observer) }
    }

    if (joinedLobby != null) {
        LanJoinedLobbyView(callsign, onLaunchGame)
    } else {
        LanDiscoveryView(
            callsign,
            onLaunchGame,
            onLaunchRequested,
            lanJoinRequest,
            onLanJoinConsumed,
            onInvitationScanned,
        )
    }
}

@Composable
private fun LanJoinedLobbyView(
    callsign: String,
    onLaunchGame: (GameLaunchInfo) -> Unit,
) {
    val joinedLobby by LobbyService.joinedLobby.collectAsState()
    val players by LobbyService.hostedLobbyPlayers.collectAsState()
    val lanLaunchEvent by LobbyService.lanLaunchEvent.collectAsState()
    val isHosting by LobbyService.isHosting.collectAsState()
    val chatMessages by LobbyService.chatMessages.collectAsState()
    val diagnostics by LobbyService.diagnostics.collectAsState()
    val info = joinedLobby ?: return
    val readyFocus = remember { FocusRequester() }

    RequestControllerInitialFocus(readyFocus, revealFocusOnRequest = false)

    // Consume LAN launch events
    LaunchedEffect(lanLaunchEvent) {
        val launchInfo = lanLaunchEvent ?: return@LaunchedEffect
        LobbyService.clearLaunchEvent()
        onLaunchGame(launchInfo)
    }

    Column(
        modifier =
            Modifier
                .fillMaxSize()
                .showControllerFocusOnDpad(readyFocus),
    ) {
        // Header
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("LAN Lobby", style = MaterialTheme.typography.titleSmall)
            Spacer(Modifier.weight(1f))
            OutlinedButton(onClick = { LobbyService.leaveLanLobby(callsign) }) {
                Text("Leave")
            }
        }
        Spacer(Modifier.height(8.dp))

        if (diagnostics.isNotEmpty()) {
            Text(
                diagnostics,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
            Spacer(Modifier.height(8.dp))
        }

        info.saveCompatibilityWarning?.let {
            Text("Host cannot start: $it", color = MaterialTheme.colorScheme.error)
        }

        // Lobby info
        Text(
            "${info.mission} -- ${info.mode} (${info.game})",
            style = MaterialTheme.typography.bodyMedium,
        )
        Text(
            "Host: ${info.hostAddr}",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        VisualReplacementPolicy
            .noticeText(
                info.stockVisualsEnforced,
                info.omittedVisualModCount,
                info.omittedVisualModNames,
            )?.let {
                Text(
                    it,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.primary,
                )
            }
        if (info.hostBuild.isNotEmpty() && info.hostBuild != BuildInfo.GIT_COMMIT_COUNT) {
            Text(
                "Warning: host build (${info.hostBuild}) differs from yours (${BuildInfo.GIT_COMMIT_COUNT})",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        }
        MissionStatusIndicator(info.missionStatus, Modifier.fillMaxWidth())
        val offeredMission = info.missionRequirement?.takeIf { it.isWrapper && it.offerAvailable }
        if (offeredMission != null && info.missionStatus?.status != MissionCompatibilityStatus.MATCH) {
            Text(
                "Host offer: ${offeredMission.wrapperFilename} - " +
                    "${formatBinarySize(offeredMission.sizeBytes ?: 0L)} - " +
                    "SHA-256 ${offeredMission.sha256?.take(12)}...",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        if (info.missionStatus?.status == MissionCompatibilityStatus.INSTALLED_DISABLED) {
            OutlinedButton(
                onClick = { LobbyService.enableMatchingMission() },
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text("Enable matching installed mission")
            }
        }
        val canDownload =
            info.missionRequirement?.offerAvailable == true &&
                info.missionStatus?.status in
                setOf(
                    MissionCompatibilityStatus.MISSING,
                    MissionCompatibilityStatus.SIZE_MISMATCH,
                    MissionCompatibilityStatus.HASH_MISMATCH,
                    MissionCompatibilityStatus.FAILED_RESUMABLE,
                )
        if (canDownload) {
            Button(
                onClick = { LobbyService.requestMissionDownload() },
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    if (info.missionStatus?.status == MissionCompatibilityStatus.FAILED_RESUMABLE) {
                        "Resume mission download"
                    } else {
                        "Download mission from host"
                    },
                )
            }
        } else if (info.missionStatus?.status in
            setOf(
                MissionCompatibilityStatus.MISSING,
                MissionCompatibilityStatus.SIZE_MISMATCH,
                MissionCompatibilityStatus.HASH_MISMATCH,
            )
        ) {
            Text(
                "The host is not offering this mission for download",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        }
        Spacer(Modifier.height(12.dp))

        // Player list
        Text(
            "Players (${players.size}/${info.maxPlayers})",
            style = MaterialTheme.typography.titleSmall,
        )
        Spacer(Modifier.height(4.dp))
        LazyColumn(modifier = Modifier.weight(0.5f)) {
            items(players, key = { it.callsign }) { player ->
                val isSelf = player.callsign == callsign
                val displayName =
                    if (isSelf) "${player.callsign} (self)" else player.callsign
                val displayedMissionStatus =
                    missionStatusForPlayerDisplay(isSelf, info.missionStatus, player.missionStatus)
                Card(modifier = Modifier.fillMaxWidth()) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.padding(12.dp),
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(displayName, style = MaterialTheme.typography.bodyMedium)
                            MissionStatusIndicator(displayedMissionStatus)
                        }
                        Text(
                            if (!player.connected) {
                                "Reconnecting"
                            } else if (player.ready) {
                                "Ready"
                            } else {
                                "Not Ready"
                            },
                            style = MaterialTheme.typography.bodySmall,
                            color =
                                if (!player.connected) {
                                    MaterialTheme.colorScheme.error
                                } else if (player.ready) {
                                    MaterialTheme.colorScheme.primary
                                } else {
                                    MaterialTheme.colorScheme.onSurfaceVariant
                                },
                        )
                        if (isHosting && !isSelf) {
                            Spacer(Modifier.width(8.dp))
                            TextButton(
                                onClick = { LobbyService.kickPlayer(player.callsign) },
                            ) {
                                Text("Kick", fontSize = 12.sp)
                            }
                        }
                    }
                }
                Spacer(Modifier.height(4.dp))
            }
        }

        // Chat
        ChatArea(
            messages = chatMessages,
            onSend = { LobbyService.sendChat(callsign, it) },
            modifier = Modifier.weight(0.5f),
            textEntryFallbackFocusRequester = readyFocus,
        )

        Spacer(Modifier.height(8.dp))

        // Ready toggle
        val myReady = players.find { it.callsign == callsign }?.ready ?: false
        val myMissionMatches =
            info.missionStatus?.status == MissionCompatibilityStatus.MATCH ||
                players.find { it.callsign == callsign }?.missionStatus?.status == MissionCompatibilityStatus.MATCH
        Button(
            onClick = {
                LobbyService.setReady(info.lobbyId, info.hostAddr, callsign, !myReady)
            },
            modifier =
                Modifier
                    .fillMaxWidth()
                    .focusRequester(readyFocus),
            enabled = myReady || myMissionMatches,
        ) {
            Text(if (myReady) "Unready" else "Ready")
        }
    }
}

internal fun missionStatusForPlayerDisplay(
    isSelf: Boolean,
    localStatus: MissionStatusReport?,
    hostStatus: MissionStatusReport?,
): MissionStatusReport? = if (isSelf) localStatus ?: hostStatus else hostStatus

@Composable
private fun LanDiscoveryView(
    callsign: String,
    onLaunchGame: (GameLaunchInfo) -> Unit,
    onLaunchRequested: (String) -> Unit,
    lanJoinRequest: LanJoinRequest?,
    onLanJoinConsumed: () -> Unit,
    onInvitationScanned: ((String) -> Unit)?,
) {
    val context = LocalContext.current
    val isLandscape =
        LocalConfiguration.current.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
    val discoveredLobbies by LobbyService.discoveredLobbies.collectAsState()
    val isHosting by LobbyService.isHosting.collectAsState()
    val isDiscovering by LobbyService.isDiscovering.collectAsState()
    val hostedPlayers by LobbyService.hostedLobbyPlayers.collectAsState()
    val chatMessages by LobbyService.chatMessages.collectAsState()
    val lanLaunchEvent by LobbyService.lanLaunchEvent.collectAsState()
    val diagnostics by LobbyService.diagnostics.collectAsState()
    val broadcastFailing by LobbyService.broadcastFailing.collectAsState()
    val saveWarning by LobbyService.hostedSaveWarning.collectAsState()
    val saveChecking by LobbyService.hostedSaveChecking.collectAsState()
    val actionFocus = remember { FocusRequester() }
    val coroutineScope = rememberCoroutineScope()

    var showHostDialog by remember { mutableStateOf(false) }
    var showJoinByIpDialog by remember { mutableStateOf(false) }
    var manualJoinStatus by remember { mutableStateOf("") }
    var manualJoinJob by remember { mutableStateOf<Job?>(null) }
    var pendingQrAddress by rememberSaveable { mutableStateOf<String?>(null) }
    var lastJoinAddress by rememberSaveable { mutableStateOf<String?>(null) }
    var scanError by remember { mutableStateOf<String?>(null) }
    var resumed by remember { mutableStateOf(false) }
    var hostedSettings by remember { mutableStateOf(HostGameDefaults.load(context)) }
    var hostedVisualSummary by remember { mutableStateOf(ModManager.VisualReplacementSummary()) }
    var dismissResumeOffer by remember { mutableStateOf(false) }
    var resumeStatus by remember { mutableStateOf<String?>(null) }
    val offerRecord = rememberResumeOffer()?.takeIf { it.isHostLanCoop() || it.isClientLanCoop() }
    val recentIps = remember { mutableStateOf(LanIpsPrefs.load(context)) }
    var permissionGranted by remember(context) { mutableStateOf(context.hasLanPermission()) }
    var afterPermission by remember { mutableStateOf<(() -> Unit)?>(null) }
    var permissionPermanentlyDenied by remember { mutableStateOf(false) }
    val localIpLabel = remember { getLocalIpLabel() }
    val focusTarget = lanDiscoveryInitialFocusTarget(permissionGranted)
    val lanActionHasInitialFocus = focusTarget == LanDiscoveryInitialFocusTarget.PRIMARY_ACTION

    RequestControllerInitialFocus(actionFocus, focusTarget, revealFocusOnRequest = false)

    fun ensureDiscovery(name: String) {
        if (!LobbyService.isDiscovering.value) LobbyService.startDiscovery(context, name)
    }

    val permissionLauncher =
        rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            val action = afterPermission
            afterPermission = null
            permissionGranted = granted
            permissionPermanentlyDenied =
                !granted && Build.VERSION.SDK_INT >= 33 &&
                (context as? Activity)?.shouldShowRequestPermissionRationale(
                    Manifest.permission.NEARBY_WIFI_DEVICES,
                ) ==
                false
            if (granted) action?.invoke()
        }

    fun withLanPermission(action: () -> Unit) {
        if (permissionGranted || Build.VERSION.SDK_INT < 33) {
            action()
        } else {
            afterPermission = action
            permissionLauncher.launch(Manifest.permission.NEARBY_WIFI_DEVICES)
        }
    }

    fun joinAddress(hostAddr: String) {
        showJoinByIpDialog = false
        lastJoinAddress = hostAddr
        LanIpsPrefs.add(context, hostAddr)
        recentIps.value = LanIpsPrefs.load(context)
        manualJoinStatus = "Looking for a lobby or running game at $hostAddr..."
        manualJoinJob?.cancel()
        manualJoinJob =
            coroutineScope.launch {
                try {
                    val found =
                        withContext(Dispatchers.IO) {
                            LobbyService.tryJoinLobbyByIp(hostAddr, callsign, probeEngine = true)
                        }
                    manualJoinStatus = if (found) "" else LobbyService.diagnostics.value
                } finally {
                    if (manualJoinJob == currentCoroutineContext()[Job]) manualJoinJob = null
                }
            }
    }

    val scanner =
        rememberLauncherForActivityResult(ScanContract()) { result ->
            if (result.originalIntent?.getBooleanExtra(
                    com.google.zxing.client.android.Intents.Scan.MISSING_CAMERA_PERMISSION,
                    false,
                ) ==
                true
            ) {
                scanError = "Camera permission is needed to scan. You can also use Join by IP."
            }
            result.contents?.let { contents ->
                val address = LanInvitation.parse(contents, LanHostAddresses.broadcastAddresses())
                if (address == null) {
                    scanError = "This is not a Descent LAN invitation"
                } else if (onInvitationScanned != null) {
                    onInvitationScanned(address)
                } else {
                    pendingQrAddress = address
                }
            }
        }

    fun scanQr() {
        if (!context.packageManager.hasSystemFeature(PackageManager.FEATURE_CAMERA_ANY)) {
            scanError = "No camera is available. Use Join by IP instead."
            return
        }
        scanner.launch(
            ScanOptions().apply {
                setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                setPrompt("Scan a Descent LAN invitation")
                setBeepEnabled(false)
                setOrientationLocked(false)
                setBarcodeImageEnabled(false)
                addExtra(com.google.zxing.client.android.Intents.Scan.SHOW_MISSING_CAMERA_PERMISSION_DIALOG, false)
            },
        )
    }

    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle, context) {
        val observer =
            LifecycleEventObserver { _, event ->
                if (event == Lifecycle.Event.ON_RESUME) {
                    resumed = true
                    permissionGranted = context.hasLanPermission()
                    if (permissionGranted) permissionPermanentlyDenied = false
                }
                if (event == Lifecycle.Event.ON_PAUSE) resumed = false
            }
        lifecycle.addObserver(observer)
        onDispose {
            lifecycle.removeObserver(observer)
            manualJoinJob?.cancel()
        }
    }
    LaunchedEffect(permissionGranted) {
        if (permissionGranted) ensureDiscovery(callsign)
    }
    LaunchedEffect(
        lanJoinRequest?.id,
        pendingQrAddress,
        resumed,
        permissionGranted,
        isDiscovering,
        isHosting,
        callsign,
    ) {
        val address = lanJoinRequest?.address ?: pendingQrAddress ?: return@LaunchedEffect
        if (!resumed || callsign.isBlank() || isHosting) return@LaunchedEffect
        if (!permissionGranted) return@LaunchedEffect
        if (!isDiscovering) {
            ensureDiscovery(callsign)
            return@LaunchedEffect
        }
        LobbyService.notifyAppResumed(context, callsign)
        pendingQrAddress = null
        if (lanJoinRequest != null) onLanJoinConsumed()
        joinAddress(address)
    }

    if (scanError != null) {
        AlertDialog(
            onDismissRequest = { scanError = null },
            title = { Text("Read QR code") },
            text = { Text(scanError.orEmpty()) },
            confirmButton = {
                TextButton(onClick = {
                    scanError = null
                    scanQr()
                }) { Text("Scan again") }
            },
            dismissButton = { TextButton(onClick = { scanError = null }) { Text("Cancel") } },
        )
    }

    suspend fun hostGame(
        hostCallsign: String,
        settings: HostGameSettings,
        requirement: MissionRequirement,
    ) {
        val visuals = VisualReplacementPolicy.summaryForPvp(context, settings.game, settings.mode)
        hostedSettings = settings
        hostedVisualSummary = visuals
        ensureDiscovery(hostCallsign)
        withContext(Dispatchers.IO) {
            LobbyService.hostLobby(
                hostCallsign,
                settings.game,
                requirement.missionKey,
                settings.mode,
                settings.maxPlayers,
                missionRequirement = requirement,
                restrictNonCoopFovToBase = settings.restrictNonCoopFovToBase,
                stockVisualsEnforced = visuals.hasOmittedVisuals,
                omittedVisualModCount = visuals.omittedModCount,
                omittedVisualTextureCount = visuals.omittedTextureCount,
                omittedVisualModNames = visuals.omittedModNames,
            )
        }
    }

    fun resumeGame(record: MultiplayerResumeRecord) {
        val resumeCallsign = record.localCallsign
        CallsignPrefs.save(context, resumeCallsign)
        MatchmakingStateHolder.update { it.copy(callsign = resumeCallsign) }
        if (record.isHostLanCoop()) {
            coroutineScope.launch {
                val mission = MissionCatalog.load(context, record.game).find(record.mission, record.mode)
                if (mission == null) {
                    resumeStatus = "Last mission not found"
                    return@launch
                }
                val settings = record.prepareHostResume(context)
                if (settings == null) {
                    resumeStatus = "Could not prepare the saved game"
                    return@launch
                }
                val requirement = MissionScanner.requirement(record.game, mission, offerDownload = true)
                hostGame(resumeCallsign, settings, requirement)
            }
            return
        }
        val hostAddr = record.lanHostAddr ?: return
        ensureDiscovery(resumeCallsign)
        resumeStatus = "Looking for last host"
        coroutineScope.launch(Dispatchers.IO) {
            val foundLobby =
                LobbyService.tryJoinLobbyByIp(hostAddr, resumeCallsign, timeoutMs = 1500L) { announce ->
                    record.matchesLanResumeHost(announce)
                }
            withContext(Dispatchers.Main) {
                resumeStatus = if (foundLobby) null else "Last host not found"
            }
        }
    }

    // Consume LAN launch events (from host Start or joiner receiving START)
    LaunchedEffect(lanLaunchEvent) {
        val info = lanLaunchEvent ?: return@LaunchedEffect
        LobbyService.clearLaunchEvent()
        onLaunchGame(info)
    }

    LazyColumn(
        modifier =
            Modifier
                .fillMaxSize()
                .showControllerFocusOnDpad(actionFocus, focusTarget),
    ) {
        // -- Discovered lobbies --
        if (!isHosting) {
            item {
                OutlinedButton(onClick = ::scanQr, modifier = Modifier.fillMaxWidth()) {
                    Text("Read QR code")
                }
                if ((lanJoinRequest != null || pendingQrAddress != null) && !permissionGranted) {
                    Text("Invitation ready. Grant Nearby Wi-Fi permission below to join.")
                }
                Spacer(Modifier.height(4.dp))
            }
        }
        // Keep results first so the common single-game LAN path is immediately joinable
        if (isDiscovering) {
            item {
                Text(
                    "Scanning for LAN games...",
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                Spacer(Modifier.height(4.dp))
                Text(
                    "Local Network Games (${discoveredLobbies.size})",
                    style = MaterialTheme.typography.titleSmall,
                )
                Spacer(Modifier.height(4.dp))
            }

            if (discoveredLobbies.isNotEmpty()) {
                items(
                    discoveredLobbies,
                    key = { it.announce.lobbyId },
                ) { lobby ->
                    LanLobbyCard(lobby, callsign)
                    Spacer(Modifier.height(4.dp))
                }
            }
        }

        if (!isLandscape && !isHosting) {
            item {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    if (localIpLabel != null) {
                        Text(
                            localIpLabel,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f),
                        )
                    } else {
                        Spacer(Modifier.weight(1f))
                    }
                    OutlinedButton(
                        onClick = { showJoinByIpDialog = true },
                        contentPadding = PaddingValues(horizontal = 10.dp, vertical = 0.dp),
                        modifier = Modifier.height(32.dp),
                    ) {
                        Text("Join by IP", style = MaterialTheme.typography.bodySmall)
                    }
                }
                Spacer(Modifier.height(8.dp))
            }
        }

        if (!permissionGranted) {
            item {
                // Permission request card
                Card(modifier = Modifier.fillMaxWidth()) {
                    Column(modifier = Modifier.padding(16.dp)) {
                        Text(
                            "LAN discovery requires the Nearby Wi-Fi Devices permission.",
                            style = MaterialTheme.typography.bodyMedium,
                        )
                        Spacer(Modifier.height(8.dp))
                        if (permissionPermanentlyDenied) {
                            Text(
                                "Permission was denied. Please enable it in app settings.",
                                style = MaterialTheme.typography.bodySmall,
                            )
                            Spacer(Modifier.height(8.dp))
                            Button(
                                onClick = {
                                    val intent =
                                        Intent(
                                            Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                                            Uri.fromParts("package", context.packageName, null),
                                        )
                                    context.startActivity(intent)
                                },
                                modifier = Modifier.focusRequester(actionFocus),
                            ) {
                                Text("Open Settings")
                            }
                        } else {
                            Button(
                                onClick = { withLanPermission { ensureDiscovery(callsign) } },
                                modifier = Modifier.focusRequester(actionFocus),
                            ) {
                                Text("Grant Permission")
                            }
                        }
                    }
                }
                Spacer(Modifier.height(8.dp))
            }
        }

        // -- Action buttons --
        if (!dismissResumeOffer && offerRecord != null && !isHosting) {
            item {
                MultiplayerResumeOfferCard(
                    record = offerRecord,
                    primaryLabel = if (offerRecord.isHostLanCoop()) "Host Last Coop" else "Find Last Host",
                    onPrimary = { withLanPermission { resumeGame(offerRecord) } },
                    onDismiss = { dismissResumeOffer = true },
                )
                resumeStatus?.let {
                    Spacer(Modifier.height(4.dp))
                    Text(
                        it,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                Spacer(Modifier.height(8.dp))
            }
        }

        item {
            val focus = if (lanActionHasInitialFocus) Modifier.focusRequester(actionFocus) else Modifier
            if (isHosting) {
                OutlinedButton(
                    onClick = {
                        LobbyService.stopHosting()
                        hostedVisualSummary = ModManager.VisualReplacementSummary()
                    },
                    modifier = Modifier.fillMaxWidth().then(focus),
                ) {
                    Text("Stop Hosting")
                }
            } else {
                Row(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Button(
                        onClick = { withLanPermission { showHostDialog = true } },
                        modifier = Modifier.weight(1f).then(focus),
                    ) {
                        Text("Host LAN Game")
                    }
                    if (isDiscovering) {
                        OutlinedButton(onClick = { LobbyService.stopDiscovery() }, modifier = Modifier.weight(1f)) {
                            Text("Stop Scanning")
                        }
                    } else {
                        Button(
                            onClick = { withLanPermission { ensureDiscovery(callsign) } },
                            modifier = Modifier.weight(1f),
                        ) {
                            Text("Start Scanning")
                        }
                    }
                }
                if (isLandscape) {
                    Spacer(Modifier.height(8.dp))
                    OutlinedButton(onClick = { showJoinByIpDialog = true }, modifier = Modifier.fillMaxWidth()) {
                        Text("Join by IP")
                    }
                }
            }

            Spacer(Modifier.height(12.dp))
        }

        // -- Hosted lobby info --
        if (isHosting) {
            item {
                Text("Your Hosted Lobby", style = MaterialTheme.typography.titleSmall)
                localIpLabel?.let {
                    Text(it, style = MaterialTheme.typography.bodySmall)
                }
                Spacer(Modifier.height(4.dp))
                Card(modifier = Modifier.fillMaxWidth()) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        LanHostQr()
                        Column(modifier = Modifier.padding(12.dp)) {
                            Text(
                                "Players (${hostedPlayers.size}):",
                                style = MaterialTheme.typography.bodyMedium,
                            )
                            for (p in hostedPlayers) {
                                val displayName =
                                    if (p.callsign == callsign) "${p.callsign} (self)" else p.callsign
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    modifier = Modifier.padding(vertical = 2.dp),
                                ) {
                                    Column(modifier = Modifier.weight(1f)) {
                                        Text(displayName, style = MaterialTheme.typography.bodyMedium)
                                        MissionStatusIndicator(p.missionStatus)
                                    }
                                    Text(
                                        if (!p.connected) {
                                            "Reconnecting"
                                        } else if (p.ready) {
                                            "Ready"
                                        } else {
                                            "Not Ready"
                                        },
                                        style = MaterialTheme.typography.bodySmall,
                                        color =
                                            if (!p.connected) {
                                                MaterialTheme.colorScheme.error
                                            } else if (p.ready) {
                                                MaterialTheme.colorScheme.primary
                                            } else {
                                                MaterialTheme.colorScheme.onSurfaceVariant
                                            },
                                    )
                                }
                            }
                        }
                    }
                    VisualReplacementPolicy.noticeText(hostedVisualSummary)?.let {
                        Spacer(Modifier.height(4.dp))
                        Text(
                            it,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.primary,
                        )
                    }
                }
                Spacer(Modifier.height(8.dp))
                if (hostedSettings.mode == "coop") {
                    CoopRestoreSelectionSummary(hostedSettings.game, hostedSettings.levelNum)
                }
                if (saveChecking) Text("Checking save...")
                saveWarning?.let { Text(it, color = MaterialTheme.colorScheme.error) }
                if (saveWarning !=
                    null
                ) {
                    TextButton(onClick = { LobbyService.refreshHostedSaveWarning() }) { Text("Retry") }
                }
                Button(
                    onClick = {
                        val settings = hostedSettings
                        onLaunchRequested(settings.game)
                        coroutineScope.launch(Dispatchers.IO) {
                            LobbyService.startGame(
                                settings.difficulty,
                                settings.levelNum,
                                coopQol = settings.coopQol,
                                duplicateEnergyShields = settings.duplicateEnergyShields,
                                fullDeathSpew = settings.fullDeathSpew,
                                coopBriefings = settings.coopBriefings,
                                allowSecretWarps = settings.allowSecretWarps,
                                playerSpewNoExpire = settings.playerSpewNoExpire,
                                clientsCanRequestRewind = settings.clientsCanRequestRewind,
                                restrictNonCoopFovToBase = settings.restrictNonCoopFovToBase,
                            )
                        }
                    },
                    modifier = Modifier.fillMaxWidth(),
                    enabled =
                        !saveChecking && saveWarning == null && hostedPlayers.size >= 2 &&
                            hostedPlayers.all {
                                it.connected && it.ready &&
                                    it.missionStatus?.status == MissionCompatibilityStatus.MATCH
                            },
                ) {
                    Text("Start Game")
                }
                Spacer(Modifier.height(8.dp))
                ChatArea(
                    messages = chatMessages,
                    onSend = { LobbyService.sendChat(callsign, it) },
                    // This sits inside the host's scrollable lobby content, where weight cannot
                    // claim the remaining viewport height. Keep enough room for recent messages
                    // without making the common two-player lobby taller than the screen.
                    modifier = Modifier.fillMaxWidth().height(140.dp),
                    textEntryFallbackFocusRequester = actionFocus,
                )
                Spacer(Modifier.height(12.dp))
                HorizontalDivider()
                Spacer(Modifier.height(8.dp))
            }
        }

        if (manualJoinStatus.isNotEmpty()) {
            item {
                Text(manualJoinStatus)
                if (manualJoinJob != null) {
                    TextButton(onClick = {
                        manualJoinJob?.cancel()
                        manualJoinJob = null
                        manualJoinStatus = ""
                    }) { Text("Cancel") }
                } else if (lastJoinAddress != null) {
                    Row {
                        TextButton(onClick = { pendingQrAddress = lastJoinAddress }) { Text("Retry") }
                        TextButton(onClick = { showJoinByIpDialog = true }) { Text("Edit address") }
                    }
                }
            }
        }

        // Diagnostics status line
        if (diagnostics.isNotEmpty()) {
            item {
                Spacer(Modifier.height(8.dp))
                Text(
                    diagnostics,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error,
                )
                if (broadcastFailing) {
                    Spacer(Modifier.height(4.dp))
                    OutlinedButton(
                        onClick = {
                            val intent =
                                Intent(
                                    Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                                    Uri.fromParts("package", context.packageName, null),
                                )
                            context.startActivity(intent)
                        },
                    ) {
                        Text("Open App Settings")
                    }
                }
            }
        }
    }

    if (showHostDialog) {
        CreateGameDialog(
            title = "Host LAN Game",
            confirmLabel = "Host",
            missionDownloadSupported = true,
            onCreate = { settings, requirement ->
                showHostDialog = false
                coroutineScope.launch { hostGame(callsign, settings, requirement) }
            },
            onDismiss = { showHostDialog = false },
        )
    }

    if (showJoinByIpDialog) {
        JoinByIpDialog(
            recentIps = recentIps.value,
            onJoin = {
                pendingQrAddress = it
                showJoinByIpDialog = false
            },
            onDismiss = { showJoinByIpDialog = false },
        )
    }
}

@Composable
private fun LanLobbyCard(
    lobby: LobbyService.DiscoveredLobby,
    myCallsign: String,
) {
    val difficulties = listOf("Trainee", "Rookie", "Hotshot", "Ace", "Insane")
    val isInGame = lobby.announce.status == "in_game"
    Card(modifier = Modifier.fillMaxWidth()) {
        Column(modifier = Modifier.padding(12.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    lobby.announce.callsign,
                    style = MaterialTheme.typography.titleSmall,
                )
                Spacer(Modifier.weight(1f))
                Text(
                    "${lobby.announce.playerCount}/${lobby.announce.maxPlayers}",
                    style = MaterialTheme.typography.bodyMedium,
                )
            }
            Text(
                "${lobby.announce.mission} -- ${lobby.announce.mode} (${lobby.announce.game})",
                style = MaterialTheme.typography.bodySmall,
            )
            VisualReplacementPolicy
                .noticeText(
                    lobby.announce.stockVisualsEnforced,
                    lobby.announce.omittedVisualModCount,
                    lobby.announce.omittedVisualModNames,
                )?.let {
                    Text(
                        it,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.primary,
                    )
                }
            if (isInGame) {
                val diffName = difficulties.getOrElse(lobby.announce.difficulty) { "?" }
                Text(
                    "In game: Level ${lobby.announce.levelNum}, $diffName",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.primary,
                )
            }
            Text(
                "Host: ${lobby.announce.hostAddress}",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            lobby.announce.saveCompatibilityWarning?.let {
                Text("Host cannot start: $it", color = MaterialTheme.colorScheme.error)
            }
            if (lobby.announce.build.isNotEmpty() && lobby.announce.build != BuildInfo.GIT_COMMIT_COUNT) {
                Text(
                    "Version mismatch (host: ${lobby.announce.build}, you: ${BuildInfo.GIT_COMMIT_COUNT})",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error,
                )
            }
            Spacer(Modifier.height(4.dp))
            Button(
                onClick = { LobbyService.joinDiscoveredLobby(lobby.announce, myCallsign) },
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(if (isInGame) "Join In-Game" else "Join")
            }
        }
    }
}

@Composable
private fun JoinByIpDialog(
    recentIps: List<String>,
    onJoin: (hostAddr: String) -> Unit,
    onDismiss: () -> Unit,
) {
    var hostIp by remember { mutableStateOf(getDefaultIpPrefix()) }
    var textEntryActive by remember { mutableStateOf(false) }
    val dismissFocus = remember { FocusRequester() }
    val hostIpFocus = remember { FocusRequester() }
    val isValidIp = isValidIpAddress(hostIp)
    val dismissOrEndTextEntry =
        rememberControllerTextEntryDismiss(textEntryActive, dismissFocus, { textEntryActive = it }, onDismiss)

    RequestControllerInitialFocus(dismissFocus)

    AlertDialog(
        onDismissRequest = dismissOrEndTextEntry,
        title = { Text("Join by IP") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    "Enter the host's IP address to find its lobby or running game.",
                    style = MaterialTheme.typography.bodyMedium,
                )
                OutlinedTextField(
                    value = hostIp,
                    onValueChange = { hostIp = it.trim() },
                    label = { Text("Host IP Address") },
                    placeholder = { Text("192.168.1.100") },
                    singleLine = true,
                    isError = hostIp.isNotBlank() && !isValidIp,
                    modifier =
                        Modifier
                            .fillMaxWidth()
                            .focusRequester(hostIpFocus)
                            .controllerTextFieldDpadExit(up = dismissFocus, down = dismissFocus)
                            .controllerTextEntryFocus { textEntryActive = it },
                )
                RecentSuggestions(recentIps) { hostIp = it }
            }
        },
        confirmButton = {
            TextButton(
                onClick = { onJoin(hostIp) },
                enabled = isValidIp,
            ) {
                Text("Join")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.focusRequester(dismissFocus)) { Text("Cancel") }
        },
    )
}

// RecentIpSuggestions replaced by shared RecentSuggestions in RecentAddressPrefs.kt

private val ipPattern = Regex("""^\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}$""")

private fun isValidIpAddress(ip: String): Boolean =
    ip.matches(ipPattern) && ip.split(".").all { it.toIntOrNull() in 0..255 }

internal fun getLocalIpLabel(): String? {
    val localIps = getLocalIpAddresses()
    if (localIps.isEmpty()) return null
    return if (localIps.size == 1) {
        "Your IP: ${localIps[0]}"
    } else {
        "Your IPs: ${localIps.joinToString(", ")}"
    }
}

private fun getLocalIpAddresses(): List<String> =
    try {
        val interfaces = NetworkInterface.getNetworkInterfaces()?.toList() ?: emptyList()
        interfaces
            .filter { it.isUp && !it.isLoopback }
            .flatMap { it.inetAddresses.toList() }
            .filterIsInstance<Inet4Address>()
            .mapNotNull { it.hostAddress }
    } catch (_: Exception) {
        emptyList()
    }
