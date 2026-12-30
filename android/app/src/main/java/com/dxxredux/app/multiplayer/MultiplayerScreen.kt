package com.dxxredux.app.multiplayer

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.Card
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.dxxredux.app.BuildConfig
import com.dxxredux.app.Button
import com.dxxredux.app.OutlinedButton
import com.dxxredux.app.TextButton
import com.dxxredux.app.VisualReplacementPolicy
import com.dxxredux.app.lobby.LobbyService
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonPrimitive
import com.dxxredux.app.NavigationAlertDialog as AlertDialog

internal fun initialMultiplayerNav(onlineEnabled: Boolean): MultiplayerNav =
    if (onlineEnabled) MultiplayerNav.BROWSER else MultiplayerNav.LAN

@Composable
fun MultiplayerScreen(
    onBack: () -> Unit,
    onLaunchGame: (GameLaunchInfo) -> Unit,
    onLaunchRequested: (String) -> Unit,
    lanJoinRequest: LanJoinRequest? = null,
    onLanJoinConsumed: () -> Unit = {},
    onInvitationScanned: ((String) -> Unit)? = null,
) {
    val state by MatchmakingStateHolder.state.collectAsState()

    val destination =
        if (state.nav == MultiplayerNav.BROWSER) initialMultiplayerNav(BuildConfig.ONLINE_MATCHMAKING) else state.nav
    when (destination) {
        MultiplayerNav.LOBBY -> {
            BackHandler {
                MatchmakingService.leaveLobby()
                MatchmakingStateHolder.update { it.copy(nav = MultiplayerNav.BROWSER) }
            }
            if (state.currentLobby != null) {
                LobbyScreen(onLaunchGame, onLaunchRequested)
            } else {
                LaunchedEffect(Unit) {
                    MatchmakingStateHolder.update {
                        if (it.nav == MultiplayerNav.LOBBY && it.currentLobby == null) {
                            it.copy(nav = MultiplayerNav.BROWSER)
                        } else {
                            it
                        }
                    }
                }
            }
        }

        MultiplayerNav.FRIENDS -> {
            BackHandler {
                MatchmakingStateHolder.update { it.copy(nav = MultiplayerNav.BROWSER) }
            }
            FriendsContent(state, onBack)
        }

        MultiplayerNav.LAN -> {
            BackHandler {
                if (LobbyService.joinedLobby.value != null) {
                    LobbyService.leaveLanLobby(state.callsign)
                } else {
                    onBack()
                }
            }
            LanContent(
                state,
                onBack,
                onLaunchGame,
                onLaunchRequested,
                lanJoinRequest,
                onLanJoinConsumed,
                onInvitationScanned,
            )
        }

        MultiplayerNav.BROWSER -> {
            BackHandler(onBack = onBack)
            ServerBrowserContent(state, onBack)
        }
    }
}

private class CallsignSelectionState(
    val callsignOptions: List<String>,
    val selectedCallsign: String,
    val onSelect: (String) -> Unit,
    val persistSelected: () -> String?,
    val persistCallsign: (String) -> String?,
)

@Composable
private fun rememberCallsignSelectionState(state: MatchmakingState): CallsignSelectionState {
    val context = LocalContext.current
    val savedCallsign = remember { CallsignPrefs.load(context) }
    val pilotCallsigns =
        remember {
            val fsm = com.dxxredux.app.FileSetManager(context.filesDir)
            MultiplayerCallsigns.scan(context.filesDir, fsm.getSetDir(fsm.getActive()))
        }
    val preferredCallsign = if (state.callsign == "Player") savedCallsign else state.callsign
    var pendingNewCallsign by remember {
        mutableStateOf(
            savedCallsign.takeIf { saved ->
                MultiplayerCallsigns.isValidNewCallsign(saved) &&
                    pilotCallsigns.none { it.equals(saved, ignoreCase = true) }
            },
        )
    }
    val callsignOptions =
        remember(pilotCallsigns, pendingNewCallsign) {
            MultiplayerCallsigns.mergePendingCallsign(pilotCallsigns, pendingNewCallsign)
        }
    var callsign by remember {
        mutableStateOf(
            MultiplayerCallsigns.pickInitialCallsign(preferredCallsign, callsignOptions),
        )
    }

    LaunchedEffect(savedCallsign) {
        if (state.callsign == "Player" && savedCallsign != state.callsign) {
            MatchmakingStateHolder.update { it.copy(callsign = savedCallsign) }
        }
    }

    LaunchedEffect(preferredCallsign, callsignOptions) {
        if (callsign.isBlank() || callsignOptions.none { it.equals(callsign, ignoreCase = true) }) {
            callsign = MultiplayerCallsigns.pickInitialCallsign(preferredCallsign, callsignOptions)
        }
    }

    fun persistCallsign(input: String): String? {
        val selected = MultiplayerCallsigns.sanitizeNewCallsign(input)
        if (selected.isBlank()) return null
        if (pilotCallsigns.none { it.equals(selected, ignoreCase = true) }) {
            pendingNewCallsign = selected
        }
        callsign = selected
        CallsignPrefs.save(context, selected)
        MatchmakingStateHolder.update { it.copy(callsign = selected) }
        return selected
    }

    return CallsignSelectionState(
        callsignOptions = callsignOptions,
        selectedCallsign = callsign,
        onSelect = { callsign = it },
        persistSelected = { persistCallsign(callsign) },
        persistCallsign = ::persistCallsign,
    )
}

@Composable
private fun ServerBrowserContent(
    state: MatchmakingState,
    onBack: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val connectFocus = remember { FocusRequester() }
    val cancelFocus = remember { FocusRequester() }
    val refreshFocus = remember { FocusRequester() }
    val lanFocus = remember { FocusRequester() }
    val serverUrlFocus = remember { FocusRequester() }
    val callsignFocus = remember { FocusRequester() }
    val recentUrls = remember { mutableStateOf(RecentAddressPrefs.SERVER_URLS.load(context)) }
    var serverUrl by remember { mutableStateOf(recentUrls.value.firstOrNull() ?: state.serverUrl) }
    val callsignSelection = rememberCallsignSelectionState(state)
    var showCreateDialog by remember { mutableStateOf(false) }
    var recentSave by remember { mutableStateOf<CoopSaveEntry?>(null) }
    var textEntryActive by remember { mutableStateOf(false) }
    var dismissResumeOffer by remember { mutableStateOf(false) }
    var pendingOnlineResume by remember { mutableStateOf<MultiplayerResumeRecord?>(null) }
    var onlineResumeListRequested by remember { mutableStateOf(false) }
    var resumeStatus by remember { mutableStateOf<String?>(null) }
    val activeGames = state.serverStatus?.activeGameList.orEmpty()
    val focusTarget = multiplayerBrowserInitialFocusTarget(state.status)
    val initialFocus =
        when (focusTarget) {
            MultiplayerBrowserInitialFocusTarget.CONNECT -> connectFocus
            MultiplayerBrowserInitialFocusTarget.CANCEL_CONNECT -> cancelFocus
            MultiplayerBrowserInitialFocusTarget.REFRESH_LOBBIES -> refreshFocus
        }

    RequestControllerInitialFocus(initialFocus, focusTarget, revealFocusOnRequest = false)
    ControllerTextEntryBackHandler(textEntryActive, initialFocus) { textEntryActive = it }

    // Auto-refresh lobby list every 5 seconds while connected
    if (state.status == ConnectionStatus.CONNECTED) {
        LaunchedEffect(Unit) {
            while (true) {
                delay(5000)
                MatchmakingService.requestLobbyList()
            }
        }
    }
    val isLandscape =
        LocalConfiguration.current.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE

    fun persistSelectedCallsign(): String? = callsignSelection.persistSelected()

    fun connectWithSelectedCallsign() {
        val selected = persistSelectedCallsign() ?: return
        RecentAddressPrefs.SERVER_URLS.add(context, serverUrl)
        recentUrls.value = RecentAddressPrefs.SERVER_URLS.load(context)
        MatchmakingService.connect(serverUrl, selected)
    }

    fun openLanWithSelectedCallsign() {
        persistSelectedCallsign() ?: return
        MatchmakingStateHolder.update { it.copy(nav = MultiplayerNav.LAN) }
    }

    fun createOnlineResumeLobby(record: MultiplayerResumeRecord) {
        val settings = record.toHostSettings()
        HostGameDefaults.save(context, settings)
        writeCoopRestoreChoice(context.filesDir, record.game, record.coopRestoreSelection())
        CoopDesyncLog.log(
            "online resume lobby create: game=${record.game} mission=${record.mission} level=${record.levelNum} " +
                "restore_slot=${record.coopRestoreSlot ?: -1} restore_level=${record.coopRestoreLevel ?: -1}",
        )
        MatchmakingService.createLobby(settings.game, settings.maxPlayers, settings.toGameInfoJson())
    }

    fun beginOnlineResume(record: MultiplayerResumeRecord) {
        val savedServerUrl = record.serverUrl ?: return
        callsignSelection.persistCallsign(record.localCallsign)
        serverUrl = savedServerUrl
        RecentAddressPrefs.SERVER_URLS.add(context, savedServerUrl)
        recentUrls.value = RecentAddressPrefs.SERVER_URLS.load(context)
        pendingOnlineResume = record
        onlineResumeListRequested = false
        resumeStatus = if (record.isHostOnlineCoop()) "Connecting to last server" else "Looking for last online host"
        if (state.status != ConnectionStatus.CONNECTED || state.serverUrl.trim() != savedServerUrl.trim()) {
            MatchmakingService.connect(savedServerUrl, record.localCallsign)
        }
    }

    LaunchedEffect(pendingOnlineResume, state.status, state.lobbies) {
        val record = pendingOnlineResume ?: return@LaunchedEffect
        if (state.status != ConnectionStatus.CONNECTED) return@LaunchedEffect
        if (record.isHostOnlineCoop()) {
            pendingOnlineResume = null
            resumeStatus = null
            createOnlineResumeLobby(record)
            return@LaunchedEffect
        }
        if (record.isClientOnlineCoop()) {
            if (!onlineResumeListRequested) {
                onlineResumeListRequested = true
                MatchmakingService.requestLobbyList()
            }
            val codedMatch = state.lobbies.firstOrNull { record.matchesOnlineLobby(it) && it.hasCode }
            val match = state.lobbies.firstOrNull { record.matchesOnlineLobby(it) && it.joinable && !it.hasCode }
            if (match != null) {
                pendingOnlineResume = null
                resumeStatus = null
                MatchmakingService.joinLobby(match.lobbyId)
            } else if (codedMatch != null) {
                resumeStatus = "Last lobby requires a code"
            } else {
                resumeStatus = "Looking for last online host"
            }
        }
    }

    Column(
        modifier =
            Modifier
                .fillMaxSize()
                .showControllerFocusOnDpad(initialFocus, focusTarget)
                .safeDrawingPadding()
                .padding(16.dp),
    ) {
        // -- Header --
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Multiplayer", style = MaterialTheme.typography.headlineMedium)
            Spacer(Modifier.weight(1f))
            OutlinedButton(onClick = onBack) { Text("Back") }
        }
        Spacer(Modifier.height(8.dp))

        val offerRecord =
            rememberResumeOffer()?.takeIf {
                it.isHostLanCoop() || it.isClientLanCoop() || it.isHostOnlineCoop() || it.isClientOnlineCoop()
            }
        if (!dismissResumeOffer && offerRecord != null) {
            MultiplayerResumeOfferCard(
                record = offerRecord,
                primaryLabel =
                    when {
                        offerRecord.isHostLanCoop() -> "Open LAN Resume"
                        offerRecord.isClientLanCoop() -> "Open LAN Search"
                        offerRecord.isHostOnlineCoop() -> "Host Last Online"
                        else -> "Find Online Host"
                    },
                onPrimary = {
                    if (offerRecord.transport == "lan") {
                        if (offerRecord.isHostLanCoop()) {
                            HostGameDefaults.save(context, offerRecord.toHostSettings())
                            writeCoopRestoreChoice(
                                context.filesDir,
                                offerRecord.game,
                                offerRecord.coopRestoreSelection(),
                            )
                            CoopDesyncLog.log(
                                "lan resume offer accepted: game=${offerRecord.game} mission=${offerRecord.mission} " +
                                    "level=${offerRecord.levelNum} restore_slot=${offerRecord.coopRestoreSlot ?: -1} " +
                                    "restore_level=${offerRecord.coopRestoreLevel ?: -1}",
                            )
                        }
                        callsignSelection.persistCallsign(offerRecord.localCallsign)
                        MatchmakingStateHolder.update {
                            it.copy(callsign = offerRecord.localCallsign, nav = MultiplayerNav.LAN)
                        }
                    } else {
                        beginOnlineResume(offerRecord)
                    }
                },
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

        // -- Connection bar --
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(
                text = "Status: ${state.status.name}",
                style = MaterialTheme.typography.bodyMedium,
                color =
                    when (state.status) {
                        ConnectionStatus.CONNECTED -> MaterialTheme.colorScheme.primary
                        ConnectionStatus.DISCONNECTED -> MaterialTheme.colorScheme.error
                        else -> MaterialTheme.colorScheme.onSurfaceVariant
                    },
            )
            state.serverStatus?.let { ss ->
                Spacer(Modifier.width(16.dp))
                Text(
                    "${ss.onlinePlayers} online, ${ss.activeGamesCount} games",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }
        Spacer(Modifier.height(8.dp))

        // -- Connect controls --
        if (state.status != ConnectionStatus.CONNECTED) {
            val isConnecting = state.status != ConnectionStatus.DISCONNECTED
            val canConnect = !isConnecting && callsignSelection.selectedCallsign.isNotBlank()

            @Composable
            fun ServerAddress(modifier: Modifier) {
                OutlinedTextField(
                    value = serverUrl,
                    onValueChange = { serverUrl = it },
                    label = { Text(if (isLandscape) "Matchmaking Server URL" else "Server URL") },
                    singleLine = true,
                    modifier =
                        modifier
                            .focusRequester(serverUrlFocus)
                            .focusProperties { down = callsignFocus }
                            .controllerTextFieldDpadExit(down = callsignFocus)
                            .controllerTextEntryFocus { textEntryActive = it },
                )
            }

            @Composable
            fun CallsignField(modifier: Modifier) {
                CallsignPickerField(
                    selectedCallsign = callsignSelection.selectedCallsign,
                    callsigns = callsignSelection.callsignOptions,
                    onSelect = callsignSelection.onSelect,
                    onCreate = { callsignSelection.persistCallsign(it) },
                    modifier =
                        modifier
                            .focusRequester(callsignFocus)
                            .focusProperties {
                                up = serverUrlFocus
                                down = connectFocus
                                if (!isLandscape) right = lanFocus
                            },
                )
            }

            @Composable
            fun ConnectButtons(modifier: Modifier = Modifier) {
                Button(
                    onClick = ::connectWithSelectedCallsign,
                    enabled = canConnect,
                    modifier =
                        modifier
                            .focusRequester(connectFocus)
                            .focusProperties {
                                up = callsignFocus
                                right = lanFocus
                            },
                ) {
                    Text("Connect")
                }
                if (isConnecting) {
                    OutlinedButton(
                        onClick = { MatchmakingService.disconnect() },
                        modifier = Modifier.focusRequester(cancelFocus).focusProperties { up = callsignFocus },
                    ) {
                        Text("Cancel")
                    }
                }
            }

            @Composable
            fun LanButton() {
                Button(
                    onClick = ::openLanWithSelectedCallsign,
                    enabled = canConnect,
                    modifier =
                        Modifier
                            .focusRequester(lanFocus)
                            .focusProperties {
                                up = callsignFocus
                                left = if (isLandscape) connectFocus else callsignFocus
                            },
                ) {
                    Text("LAN")
                }
            }

            val spacing = Arrangement.spacedBy(8.dp)
            if (isLandscape) {
                ServerAddress(Modifier.fillMaxWidth())
            } else {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = spacing) {
                    ServerAddress(Modifier.weight(1f))
                    ConnectButtons()
                }
            }
            RecentSuggestions(recentUrls.value) { serverUrl = it }
            Spacer(Modifier.height(4.dp))
            if (isLandscape) {
                CallsignField(Modifier.fillMaxWidth())
                Spacer(Modifier.height(8.dp))
                Row(horizontalArrangement = spacing) {
                    ConnectButtons(Modifier.weight(1f))
                    LanButton()
                }
            } else {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = spacing) {
                    CallsignField(Modifier.weight(1f))
                    LanButton()
                }
            }
        } else {
            // Connected state - three rows to avoid portrait crowding
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Button(
                    onClick = { MatchmakingService.requestLobbyList() },
                    modifier = Modifier.focusRequester(refreshFocus),
                ) {
                    Text("Refresh Lobbies")
                }
                Button(onClick = { showCreateDialog = true }) {
                    Text("Create Lobby")
                }
            }
            Spacer(Modifier.height(4.dp))
            OutlinedButton(onClick = { MatchmakingService.disconnect() }) {
                Text("Disconnect")
            }
            Spacer(Modifier.height(4.dp))
            Row(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                val pendingCount = state.pendingFriendRequests.size
                val friendLabel = if (pendingCount > 0) "Friends ($pendingCount)" else "Friends"
                Button(onClick = {
                    MatchmakingService.requestFriendList()
                    MatchmakingStateHolder.update { it.copy(nav = MultiplayerNav.FRIENDS) }
                }) {
                    Text(friendLabel)
                }
                Button(onClick = {
                    MatchmakingStateHolder.update { it.copy(nav = MultiplayerNav.LAN) }
                }) {
                    Text("LAN")
                }
            }
        }

        // -- Error display --
        state.errorMessage?.let { err ->
            Spacer(Modifier.height(4.dp))
            Text(err, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
        }

        // -- MOTD --
        state.motd?.let { motd ->
            Spacer(Modifier.height(4.dp))
            Text("MOTD: $motd", style = MaterialTheme.typography.bodySmall)
        }

        // -- Maintenance warning --
        state.maintenanceMessage?.let { msg ->
            Spacer(Modifier.height(4.dp))
            Text(
                msg,
                color = MaterialTheme.colorScheme.error,
                style = MaterialTheme.typography.bodySmall,
            )
        }

        Spacer(Modifier.height(12.dp))
        HorizontalDivider()
        Spacer(Modifier.height(8.dp))

        // -- Recent coop saves (scan both d1 and d2) --
        if (state.status == ConnectionStatus.CONNECTED) {
            RecentCoopGames(onCreateWithSave = { entry ->
                recentSave = entry
                CoopDesyncLog.log(
                    "recent coop save selected: game=${entry.game} mission=${entry.mission} level=${entry.level} " +
                        "slot=${entry.slot}",
                )
                showCreateDialog = true
            })
        }

        // -- Lobby list + active games --
        if (state.lobbies.isNotEmpty() || activeGames.isNotEmpty()) {
            LazyColumn(modifier = Modifier.weight(1f)) {
                if (state.lobbies.isNotEmpty()) {
                    item {
                        Text(
                            "Lobbies (${state.lobbies.size})",
                            style = MaterialTheme.typography.titleSmall,
                        )
                        Spacer(Modifier.height(4.dp))
                    }
                    items(state.lobbies, key = { it.lobbyId }) { lobby ->
                        LobbyCard(lobby)
                        Spacer(Modifier.height(4.dp))
                    }
                }
                if (activeGames.isNotEmpty()) {
                    item {
                        Spacer(Modifier.height(8.dp))
                        Text(
                            "Active Games (${activeGames.size})",
                            style = MaterialTheme.typography.titleSmall,
                        )
                        Spacer(Modifier.height(4.dp))
                    }
                    items(activeGames, key = { it.lobbyId.ifEmpty { "${it.hostCallsign}-${it.mission}" } }) { game ->
                        ActiveGameCard(game, onJoin = {
                            if (game.lobbyId.isNotEmpty()) {
                                MatchmakingService.joinLobby(game.lobbyId)
                            }
                        })
                        Spacer(Modifier.height(4.dp))
                    }
                }
            }
        } else if (state.status == ConnectionStatus.CONNECTED) {
            Text("No lobbies found.", style = MaterialTheme.typography.bodyMedium)
            Spacer(Modifier.weight(1f))
        } else {
            Spacer(Modifier.weight(1f))
        }

        // -- Network events --
        NetworkEventsPanel(state)
        Spacer(Modifier.height(4.dp))

        // -- Status log --
        StatusLog(state.statusLog)
    }

    if (showCreateDialog) {
        CreateGameDialog(
            title = "Create Lobby",
            confirmLabel = "Create",
            recentSave = recentSave,
            onCreate = { settings, missionRequirement ->
                showCreateDialog = false
                recentSave = null
                scope.launch {
                    val visualSummary = VisualReplacementPolicy.summaryForPvp(context, settings.game, settings.mode)
                    val gameInfo =
                        JsonObject(
                            settings.toGameInfoJson() +
                                missionRequirement.toGameInfoFields() +
                                VisualReplacementPolicy.gameInfoFields(visualSummary),
                        )
                    MatchmakingService.createLobby(settings.game, settings.maxPlayers, gameInfo)
                }
            },
            onDismiss = {
                showCreateDialog = false
                recentSave = null
            },
        )
    }
}

/**
 * Show up to 5 recent coop saves across both d1 and d2.
 * Tapping an entry opens CreateGameDialog pre-filled with the save's settings.
 */
@Composable
private fun RecentCoopGames(onCreateWithSave: (CoopSaveEntry) -> Unit) {
    val context = LocalContext.current
    val recentSaves =
        rememberMissionLoad(context, failureMessage = "Could not load recent co-op games") {
            val clientId = ClientIdentity.getInstallationId(context)
            listOf("d1", "d2")
                .flatMap { readCoopAutosaveHistory(context.filesDir, it, clientId) }
                .sortedByDescending { it.timestamp }
                .take(5)
        }.value.orEmpty()

    if (recentSaves.isEmpty()) return

    Text("Recent Coop", style = MaterialTheme.typography.titleSmall)
    recentSaves.forEach { save ->
        val scoreStr = if (save.totalScore > 0) " ${save.totalScore}pts" else ""
        val label =
            "${save.game.uppercase()} ${save.mission} L${save.level}" +
                " - ${save.numPlayers}p - ${save.callsigns.joinToString()}" +
                "$scoreStr - ${formatTimeAgo(save.timestamp)}"
        OutlinedButton(
            onClick = { onCreateWithSave(save) },
            modifier = Modifier.fillMaxWidth(),
        ) {
            Text(label, fontSize = 11.sp, maxLines = 2)
        }
    }
    Spacer(Modifier.height(8.dp))
}

@Composable
private fun LobbyCard(lobby: LobbyInfo) {
    var showCodeDialog by remember { mutableStateOf(false) }
    val isConnected =
        MatchmakingStateHolder.state
            .collectAsState()
            .value.status == ConnectionStatus.CONNECTED

    Card(modifier = Modifier.fillMaxWidth()) {
        Column(modifier = Modifier.padding(12.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(lobby.hostCallsign, style = MaterialTheme.typography.titleSmall)
                if (lobby.lobbyState == "in_progress") {
                    Spacer(Modifier.width(6.dp))
                    Text(
                        "IN GAME",
                        style = MaterialTheme.typography.labelSmall,
                        color = MaterialTheme.colorScheme.primary,
                    )
                }
                Spacer(Modifier.weight(1f))
                lobby.hostPingMs?.let { ping ->
                    Text(
                        "${ping}ms",
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Spacer(Modifier.width(8.dp))
                }
                Text(
                    "${lobby.playerCount}/${lobby.maxPlayers}",
                    style = MaterialTheme.typography.bodyMedium,
                )
            }
            val diffNames = listOf("Trainee", "Rookie", "Hotshot", "Ace", "Insane")
            val diff = lobby.gameInfo["difficulty"]?.jsonPrimitive?.intOrNull
            val level = lobby.gameInfo["level_num"]?.jsonPrimitive?.intOrNull
            val configLine =
                buildString {
                    val mission = lobby.gameInfo["mission"]?.jsonPrimitive?.content ?: ""
                    val mode = lobby.gameInfo["mode"]?.jsonPrimitive?.content ?: ""
                    append(mission)
                    if (mode.isNotEmpty()) append(" -- $mode")
                    if (diff != null) append(" / ${diffNames.getOrElse(diff) { "Diff $diff" }}")
                    // For in-progress games, show current level from server
                    val displayLevel = if (lobby.lobbyState == "in_progress") lobby.currentLevel else level
                    if (displayLevel != null) append(" / Lv $displayLevel")
                }
            Text(configLine, style = MaterialTheme.typography.bodySmall)
            VisualReplacementPolicy.noticeText(lobby.gameInfo)?.let {
                Spacer(Modifier.height(4.dp))
                Text(
                    it,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.primary,
                )
            }
            if (lobby.hasCode) {
                Text("(code required)", style = MaterialTheme.typography.bodySmall)
            }
            if (lobby.joinable && isConnected) {
                Spacer(Modifier.height(4.dp))
                Button(
                    onClick = {
                        if (lobby.hasCode) {
                            showCodeDialog = true
                        } else {
                            MatchmakingService.joinLobby(lobby.lobbyId)
                        }
                    },
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text("Join")
                }
            }
        }
    }

    if (showCodeDialog) {
        LobbyCodeDialog(
            onJoin = { code ->
                showCodeDialog = false
                MatchmakingService.joinLobby(lobby.lobbyId, code)
            },
            onDismiss = { showCodeDialog = false },
        )
    }
}

@Composable
private fun LobbyCodeDialog(
    onJoin: (String) -> Unit,
    onDismiss: () -> Unit,
) {
    var code by remember { mutableStateOf("") }
    var textEntryActive by remember { mutableStateOf(false) }
    val dismissFocus = remember { FocusRequester() }
    val dismissOrEndTextEntry =
        rememberControllerTextEntryDismiss(textEntryActive, dismissFocus, { textEntryActive = it }, onDismiss)
    RequestControllerInitialFocus(dismissFocus)
    AlertDialog(
        onDismissRequest = dismissOrEndTextEntry,
        title = { Text("Enter Lobby Code") },
        text = {
            OutlinedTextField(
                value = code,
                onValueChange = { code = it },
                label = { Text("Code") },
                singleLine = true,
                modifier =
                    Modifier
                        .fillMaxWidth()
                        .controllerTextFieldDpadExit(up = dismissFocus)
                        .controllerTextEntryFocus { textEntryActive = it },
            )
        },
        confirmButton = {
            TextButton(onClick = { onJoin(code) }, enabled = code.isNotBlank()) {
                Text("Join")
            }
        },
        dismissButton = {
            TextButton(onClick = onDismiss, modifier = Modifier.focusRequester(dismissFocus)) { Text("Cancel") }
        },
    )
}

/** Format a unix timestamp as a relative time string like "5 min ago". */
internal fun formatTimeAgo(timestampSec: Long): String {
    val now = System.currentTimeMillis() / 1000
    val delta = now - timestampSec
    return when {
        delta < 60 -> "just now"
        delta < 3600 -> "${delta / 60} min ago"
        delta < 86400 -> "${delta / 3600}h ago"
        else -> "${delta / 86400}d ago"
    }
}

@Composable
internal fun rememberResumeOffer(): MultiplayerResumeRecord? {
    val context = LocalContext.current
    return rememberMissionLoad(context, failureMessage = "Could not load the last co-op game") {
        MultiplayerResumePrefs.load(context)?.let { resolveCoopHostResumeRecord(context, it) }
    }.value
}

@Composable
internal fun CoopRestoreSelectionSummary(
    game: String,
    levelNum: Int,
) {
    val context = LocalContext.current
    val selection = remember(game, levelNum) { readCoopRestoreSelection(context.filesDir, game) } ?: return
    val label =
        when {
            selection.slot != null -> "Restore selected: save slot ${selection.slot}"
            selection.checkpointId != null -> "Restore selected: level-start checkpoint, level $levelNum"
            else -> "Start fresh at level $levelNum"
        }
    Card(modifier = Modifier.fillMaxWidth()) {
        Text(
            label,
            style = MaterialTheme.typography.bodySmall,
            modifier = Modifier.padding(8.dp),
        )
    }
    Spacer(Modifier.height(4.dp))
}

@Composable
private fun LanContent(
    state: MatchmakingState,
    onBack: () -> Unit,
    onLaunchGame: (GameLaunchInfo) -> Unit,
    onLaunchRequested: (String) -> Unit,
    lanJoinRequest: LanJoinRequest?,
    onLanJoinConsumed: () -> Unit,
    onInvitationScanned: ((String) -> Unit)?,
) {
    val context = LocalContext.current
    val isLandscape =
        LocalConfiguration.current.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
    val localIpLabel = remember { getLocalIpLabel() }
    val callsignSelection = rememberCallsignSelectionState(state)
    val joinedLobby by LobbyService.joinedLobby.collectAsState()
    val isHosting by LobbyService.isHosting.collectAsState()
    val isDiscovering by LobbyService.isDiscovering.collectAsState()
    val callsignLocked = joinedLobby != null || isHosting
    val lanCallsign = callsignSelection.selectedCallsign

    fun leaveOrBack() {
        if (LobbyService.joinedLobby.value != null) {
            LobbyService.leaveLanLobby(lanCallsign)
        } else {
            onBack()
        }
    }

    fun persistLanCallsign(input: String): String? {
        val previous = MatchmakingStateHolder.state.value.callsign
        val selected = callsignSelection.persistCallsign(input) ?: return null
        if (!callsignLocked && isDiscovering && !selected.equals(previous, ignoreCase = true)) {
            LobbyService.stopDiscovery()
            LobbyService.startDiscovery(context, selected)
        }
        return selected
    }

    Column(
        modifier =
            Modifier
                .fillMaxSize()
                .safeDrawingPadding()
                .padding(16.dp),
    ) {
        if (isLandscape) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    "LAN Games",
                    style = MaterialTheme.typography.headlineMedium,
                    modifier = Modifier.weight(1f),
                )
                OutlinedButton(
                    onClick = ::leaveOrBack,
                ) { Text("Back") }
            }
            localIpLabel?.let {
                Spacer(Modifier.height(4.dp))
                Text(
                    it,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        } else {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text("LAN Games", style = MaterialTheme.typography.headlineMedium)
                Spacer(Modifier.weight(1f))
                OutlinedButton(
                    onClick = ::leaveOrBack,
                ) { Text("Back") }
            }
        }
        Spacer(Modifier.height(8.dp))

        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            modifier = Modifier.fillMaxWidth(),
        ) {
            CallsignPickerField(
                selectedCallsign = lanCallsign,
                callsigns = callsignSelection.callsignOptions,
                onSelect = { persistLanCallsign(it) },
                onCreate = { persistLanCallsign(it) },
                enabled = !callsignLocked,
                modifier = Modifier.fillMaxWidth(),
            )
        }
        Spacer(Modifier.height(8.dp))

        LanDiscoveryTab(
            callsign = lanCallsign,
            onLaunchGame = onLaunchGame,
            onLaunchRequested = onLaunchRequested,
            lanJoinRequest = lanJoinRequest,
            onLanJoinConsumed = onLanJoinConsumed,
            onInvitationScanned = onInvitationScanned,
        )
    }
}

@Composable
private fun FriendsContent(
    state: MatchmakingState,
    onBack: () -> Unit,
) {
    val friendsFocus = remember { FocusRequester() }
    RequestControllerInitialFocus(friendsFocus, revealFocusOnRequest = false)
    Column(
        modifier =
            Modifier
                .fillMaxSize()
                .showControllerFocusOnDpad(friendsFocus)
                .safeDrawingPadding()
                .padding(16.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Friends", style = MaterialTheme.typography.headlineMedium)
            Spacer(Modifier.weight(1f))
            OutlinedButton(
                onClick = {
                    MatchmakingStateHolder.update { it.copy(nav = MultiplayerNav.BROWSER) }
                },
            ) { Text("Back to Lobbies") }
            Spacer(Modifier.width(8.dp))
            OutlinedButton(onClick = onBack) { Text("Back") }
        }
        Spacer(Modifier.height(8.dp))

        FriendsTab(
            friends = state.friends,
            pendingRequests = state.pendingFriendRequests,
            initialFocusRequester = friendsFocus,
        )
    }
}

@Composable
internal fun StatusLog(statusLog: List<String>) {
    HorizontalDivider()
    Spacer(Modifier.height(4.dp))
    Text("Log", style = MaterialTheme.typography.titleSmall)
    val logListState = rememberLazyListState()
    LaunchedEffect(statusLog.size) {
        if (statusLog.isNotEmpty()) {
            logListState.animateScrollToItem(statusLog.size - 1)
        }
    }
    LazyColumn(
        state = logListState,
        modifier =
            Modifier
                .height(120.dp)
                .fillMaxWidth(),
    ) {
        items(statusLog) { line ->
            Text(line, fontSize = 11.sp, fontFamily = FontFamily.Monospace, maxLines = 2)
        }
    }
}
