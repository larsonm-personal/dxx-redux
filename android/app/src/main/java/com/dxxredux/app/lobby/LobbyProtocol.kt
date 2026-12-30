package com.dxxredux.app.lobby

import com.dxxredux.app.BuildInfo
import com.dxxredux.app.VisualReplacementPolicy
import com.dxxredux.app.multiplayer.MissionCompatibilityStatus
import com.dxxredux.app.multiplayer.MissionRequirement
import com.dxxredux.app.multiplayer.MissionStatusReport
import com.dxxredux.app.multiplayer.NetworkConstants
import org.json.JSONObject

// LAN lobby discovery protocol. JSON-over-UDP on port 42400.
// Host broadcasts ANNOUNCE; clients send JOIN/LEAVE; host sends PLAYER_LIST/START.
// All messages carry a lobby_id (UUID string) so multiple hosts on one network
// are disambiguated. The host is authoritative for the player list.

// Outbound message types (sent by host or client)

const val MSG_ANNOUNCE = "ANNOUNCE"
const val MSG_JOIN = "JOIN"
const val MSG_LEAVE = "LEAVE"
const val MSG_PLAYER_LIST = "PLAYER_LIST"
const val MSG_READY = "READY"
const val MSG_START = "START"
const val MSG_PREPARE = "PREPARE"
const val MSG_START_CANCEL = "START_CANCEL"
const val MSG_PING = "PING"
const val MSG_PONG = "PONG"
const val MSG_JOIN_ACK = "JOIN_ACK"
const val MSG_JOIN_REJECT = "JOIN_REJECT"
const val MSG_QUERY = "QUERY" // ask a host what lobby they're running; host replies with ANNOUNCE
const val MSG_CHAT = "CHAT" // lobby chat message (relayed through host)
const val MSG_KICK = "KICK" // host kicks a player from the lobby
const val MSG_MISSION_STATUS = "MISSION_STATUS"
const val MSG_MISSION_TRANSFER_REQUEST = "MISSION_TRANSFER_REQUEST"
const val MSG_MISSION_TRANSFER_GRANT = "MISSION_TRANSFER_GRANT"
const val LAN_LOBBY_PROTOCOL_VERSION = 2

/** A single player in a LAN lobby. */
data class LanPlayer(
    val callsign: String,
    val address: String,
    val clientId: String? = null,
    val ready: Boolean = false,
    val connected: Boolean = true,
    val disconnectedAtMs: Long? = null,
    val lastSeenMs: Long = System.currentTimeMillis(),
    val missionStatus: MissionStatusReport? = null,
)

/** Parsed LAN lobby announcement (received from a host broadcast). */
data class LanLobbyAnnounce(
    val lobbyId: String,
    val callsign: String,
    val game: String,
    val mission: String,
    val mode: String,
    val playerCount: Int,
    val maxPlayers: Int,
    val hostAddress: String = "",
    val build: String = "",
    // "lobby" when in lobby, "in_game" when game is running
    val status: String = "lobby",
    val difficulty: Int = -1,
    val levelNum: Int = -1,
    // Game engine port the host is listening on (default ENGINE_PORT;
    // HOST_PROXY_PORT after host migration with proxy)
    val hostPort: Int = NetworkConstants.ENGINE_PORT,
    val hostClientId: String? = null,
    val restrictNonCoopFovToBase: Boolean = false,
    val stockVisualsEnforced: Boolean = false,
    val omittedVisualModCount: Int = 0,
    val omittedVisualTextureCount: Int = 0,
    val omittedVisualModNames: List<String> = emptyList(),
    val missionRequirement: MissionRequirement? = null,
    val saveCompatibilityWarning: String? = null,
)

internal fun announceFromJson(
    json: JSONObject,
    lobbyId: String,
    senderAddr: String,
): LanLobbyAnnounce =
    LanLobbyAnnounce(
        lobbyId = lobbyId,
        callsign = json.optString("callsign", "Unknown"),
        game = json.optString("game", "d2"),
        mission = json.optString("mission", ""),
        mode = json.optString("mode", ""),
        playerCount = json.optInt("player_count", 1),
        maxPlayers = json.optInt("max_players", 4),
        hostAddress = senderAddr,
        build = json.optString("build", ""),
        status = json.optString("status", "lobby"),
        difficulty = json.optInt("difficulty", -1),
        levelNum = json.optInt("level_num", -1),
        hostPort = json.optInt("host_port", NetworkConstants.ENGINE_PORT),
        hostClientId = json.optString("host_client_id", "").takeIf { it.isNotBlank() },
        restrictNonCoopFovToBase = json.optBoolean("restrict_noncoop_fov_to_base", false),
        stockVisualsEnforced = json.optBoolean(VisualReplacementPolicy.STOCK_VISUALS_ENFORCED, false),
        omittedVisualModCount = json.optInt(VisualReplacementPolicy.OMITTED_VISUAL_MOD_COUNT, 0),
        omittedVisualTextureCount = json.optInt(VisualReplacementPolicy.OMITTED_VISUAL_TEXTURE_COUNT, 0),
        omittedVisualModNames = VisualReplacementPolicy.namesFromJson(json),
        saveCompatibilityWarning = json.optString("save_compatibility_warning").takeIf { it.isNotBlank() },
        missionRequirement = missionRequirementFromJson(json.optJSONObject("mission_requirement")),
    )

internal fun LanLobbyAnnounce.toAnnouncePacket(queryReply: Boolean = false): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_ANNOUNCE)
    if (queryReply) json.put("query_reply", true)
    json.put("protocol_version", LAN_LOBBY_PROTOCOL_VERSION)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    json.put("game", game)
    json.put("mission", mission)
    missionRequirement?.let { json.put("mission_requirement", it.toJson()) }
    json.put("mode", mode)
    saveCompatibilityWarning?.let { json.put("save_compatibility_warning", it) }
    json.put("player_count", playerCount)
    json.put("max_players", maxPlayers)
    json.put("build", BuildInfo.GIT_COMMIT_COUNT)
    json.put("status", status)
    if (difficulty >= 0) json.put("difficulty", difficulty)
    if (levelNum >= 0) json.put("level_num", levelNum)
    if (hostPort != NetworkConstants.ENGINE_PORT) json.put("host_port", hostPort)
    if (!hostClientId.isNullOrBlank()) json.put("host_client_id", hostClientId)
    json.put("restrict_noncoop_fov_to_base", restrictNonCoopFovToBase)
    VisualReplacementPolicy.putJsonFields(
        json,
        stockVisualsEnforced,
        omittedVisualModCount,
        omittedVisualTextureCount,
        omittedVisualModNames,
    )
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a JSON JOIN packet for sending to the host. */
fun buildJoin(
    lobbyId: String,
    callsign: String,
    clientId: String? = null,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_JOIN)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    if (!clientId.isNullOrBlank()) json.put("client_id", clientId)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a JOIN_ACK packet (sent by host back to joiner on success). */
fun buildJoinAck(
    lobbyId: String,
    game: String,
    mission: String,
    mode: String,
    maxPlayers: Int,
    hostCallsign: String? = null,
    hostClientId: String? = null,
    stockVisualsEnforced: Boolean = false,
    omittedVisualModCount: Int = 0,
    omittedVisualTextureCount: Int = 0,
    omittedVisualModNames: List<String> = emptyList(),
    missionRequirement: MissionRequirement? = null,
    saveCompatibilityWarning: String? = null,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_JOIN_ACK)
    json.put("protocol_version", LAN_LOBBY_PROTOCOL_VERSION)
    json.put("lobby_id", lobbyId)
    json.put("game", game)
    json.put("mission", mission)
    missionRequirement?.let { json.put("mission_requirement", it.toJson()) }
    json.put("mode", mode)
    saveCompatibilityWarning?.let { json.put("save_compatibility_warning", it) }
    json.put("max_players", maxPlayers)
    json.put("build", BuildInfo.GIT_COMMIT_COUNT)
    if (!hostCallsign.isNullOrBlank()) json.put("host_callsign", hostCallsign)
    if (!hostClientId.isNullOrBlank()) json.put("host_client_id", hostClientId)
    VisualReplacementPolicy.putJsonFields(
        json,
        stockVisualsEnforced,
        omittedVisualModCount,
        omittedVisualTextureCount,
        omittedVisualModNames,
    )
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a JOIN_REJECT packet (sent by host when lobby is full or invalid). */
fun buildJoinReject(
    lobbyId: String,
    reason: String,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_JOIN_REJECT)
    json.put("lobby_id", lobbyId)
    json.put("reason", reason)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a JSON LEAVE packet. */
fun buildLeave(
    lobbyId: String,
    callsign: String,
    clientId: String? = null,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_LEAVE)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    if (!clientId.isNullOrBlank()) json.put("client_id", clientId)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a JSON READY packet. */
fun buildReady(
    lobbyId: String,
    callsign: String,
    ready: Boolean,
    clientId: String? = null,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_READY)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    json.put("ready", ready)
    if (!clientId.isNullOrBlank()) json.put("client_id", clientId)
    return json.toString().toByteArray(Charsets.UTF_8)
}

internal fun buildJoinedLobbyHeartbeat(
    lobbyId: String,
    callsign: String,
    clientId: String?,
    ready: Boolean,
    missionStatus: MissionStatusReport?,
    nowMs: Long = System.currentTimeMillis(),
): List<ByteArray> =
    buildList {
        add(buildJoin(lobbyId, callsign, clientId))
        missionStatus?.let { add(buildMissionStatus(lobbyId, callsign, clientId, it)) }
        add(buildReady(lobbyId, callsign, ready, clientId))
        add(buildPing(lobbyId, callsign, clientId, nowMs))
    }

/** Build a PLAYER_LIST packet (sent by host to all players). */
fun buildPlayerList(
    lobbyId: String,
    players: List<LanPlayer>,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_PLAYER_LIST)
    json.put("lobby_id", lobbyId)
    val arr = org.json.JSONArray()
    for (p in players) {
        val pj = JSONObject()
        pj.put("callsign", p.callsign)
        pj.put("address", p.address)
        if (!p.clientId.isNullOrBlank()) pj.put("client_id", p.clientId)
        pj.put("ready", p.ready)
        pj.put("connected", p.connected)
        p.missionStatus?.let { pj.put("mission_status", it.toJson()) }
        arr.put(pj)
    }
    json.put("players", arr)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a START packet (sent by host to all players). */
fun buildStart(
    lobbyId: String,
    hostAddress: String,
    hostPort: Int,
    game: String,
    mission: String,
    mode: String,
    difficulty: Int,
    levelNum: Int = 1,
    maxPlayers: Int = 4,
    coopQol: Boolean = true,
    duplicateEnergyShields: Boolean = false,
    fullDeathSpew: Boolean = true,
    coopBriefings: Boolean = false,
    allowSecretWarps: Boolean = false,
    playerSpewNoExpire: Boolean = true,
    clientsCanRequestRewind: Boolean = false,
    restrictNonCoopFovToBase: Boolean = false,
    stockVisualsEnforced: Boolean = false,
    omittedVisualModCount: Int = 0,
    omittedVisualTextureCount: Int = 0,
    omittedVisualModNames: List<String> = emptyList(),
    missionRequirement: MissionRequirement? = null,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_START)
    json.put("lobby_id", lobbyId)
    json.put("host_address", hostAddress)
    json.put("host_port", hostPort)
    json.put("game", game)
    json.put("mission", mission)
    missionRequirement?.let { json.put("mission_requirement", it.toJson()) }
    json.put("mode", mode)
    json.put("difficulty", difficulty)
    json.put("level_num", levelNum)
    json.put("max_players", maxPlayers)
    json.put("coop_qol", coopQol)
    json.put("duplicate_energy_shields", duplicateEnergyShields)
    json.put("full_death_spew", fullDeathSpew)
    json.put("coop_briefings", coopBriefings)
    json.put("allow_secret_warps", allowSecretWarps)
    json.put("player_spew_no_expire", playerSpewNoExpire)
    json.put("clients_can_request_rewind", clientsCanRequestRewind)
    json.put("restrict_noncoop_fov_to_base", restrictNonCoopFovToBase)
    VisualReplacementPolicy.putJsonFields(
        json,
        stockVisualsEnforced,
        omittedVisualModCount,
        omittedVisualTextureCount,
        omittedVisualModNames,
    )
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build an identified PING packet from a joined client to its host. */
fun buildPing(
    lobbyId: String,
    callsign: String,
    clientId: String?,
    timestampMs: Long = System.currentTimeMillis(),
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_PING)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    if (!clientId.isNullOrBlank()) json.put("client_id", clientId)
    json.put("ts", timestampMs)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a PONG packet. */
fun buildPong(
    lobbyId: String,
    origTs: Long,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_PONG)
    json.put("lobby_id", lobbyId)
    json.put("ts", origTs)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a QUERY packet (ask a host what lobby they're running). */
fun buildQuery(): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_QUERY)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a CHAT packet (client sends to host; host relays to all). */
fun buildChat(
    lobbyId: String,
    callsign: String,
    text: String,
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_CHAT)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    json.put("text", text)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Build a KICK packet (sent by host to a player). */
fun buildKick(
    lobbyId: String,
    callsign: String,
    reason: String = "",
): ByteArray {
    val json = JSONObject()
    json.put("type", MSG_KICK)
    json.put("lobby_id", lobbyId)
    json.put("callsign", callsign)
    if (reason.isNotEmpty()) json.put("reason", reason)
    return json.toString().toByteArray(Charsets.UTF_8)
}

/** Parse a raw UDP packet into a JSONObject, or null if invalid. */
fun parsePacket(
    data: ByteArray,
    length: Int,
): JSONObject? =
    try {
        JSONObject(String(data, 0, length, Charsets.UTF_8))
    } catch (_: Exception) {
        null
    }

fun buildMissionStatus(
    lobbyId: String,
    callsign: String,
    clientId: String?,
    report: MissionStatusReport,
): ByteArray =
    JSONObject()
        .put("type", MSG_MISSION_STATUS)
        .put("lobby_id", lobbyId)
        .put("callsign", callsign)
        .apply {
            if (!clientId.isNullOrBlank()) put("client_id", clientId)
            put("mission_status", report.toJson())
        }.toString()
        .toByteArray(Charsets.UTF_8)

fun buildMissionTransferRequest(
    lobbyId: String,
    callsign: String,
    clientId: String?,
    revision: String,
    attempt: Int,
    requestId: String,
): ByteArray =
    JSONObject()
        .put("type", MSG_MISSION_TRANSFER_REQUEST)
        .put("request_id", requestId)
        .put("lobby_id", lobbyId)
        .put("callsign", callsign)
        .put("revision", revision)
        .put("attempt", attempt)
        .apply { if (!clientId.isNullOrBlank()) put("client_id", clientId) }
        .toString()
        .toByteArray(Charsets.UTF_8)

fun buildMissionTransferGrant(
    lobbyId: String,
    token: String,
    port: Int,
    revision: String,
    attempt: Int,
    requestId: String,
): ByteArray =
    JSONObject()
        .put("type", MSG_MISSION_TRANSFER_GRANT)
        .put("request_id", requestId)
        .put("lobby_id", lobbyId)
        .put("token", token)
        .put("port", port)
        .put("revision", revision)
        .put("attempt", attempt)
        .toString()
        .toByteArray(Charsets.UTF_8)

internal fun MissionRequirement.toJson(): JSONObject =
    JSONObject()
        .put("schema", schema)
        .put("revision", revision)
        .put("game", game)
        .put("mission_key", missionKey)
        .put("display_name", displayName)
        .put("kind", kind)
        .put("offer_available", offerAvailable)
        .apply {
            descriptorPath?.let { put("descriptor_path", it) }
            wrapperFilename?.let { put("wrapper_filename", it) }
            sizeBytes?.let { put("size_bytes", it) }
            sha256?.let { put("sha256", it) }
        }

internal fun missionRequirementFromJson(json: JSONObject?): MissionRequirement? {
    if (json == null) return null
    return MissionRequirement(
        schema = json.optInt("schema", 0),
        revision = json.optString("revision"),
        game = json.optString("game"),
        missionKey = json.optString("mission_key"),
        displayName = json.optString("display_name"),
        kind = json.optString("kind"),
        descriptorPath = json.optString("descriptor_path").takeIf(String::isNotBlank),
        wrapperFilename = json.optString("wrapper_filename").takeIf(String::isNotBlank),
        sizeBytes = if (json.has("size_bytes")) json.optLong("size_bytes") else null,
        sha256 = json.optString("sha256").takeIf(String::isNotBlank),
        offerAvailable = json.optBoolean("offer_available", false),
    ).takeIf(MissionRequirement::isValid)
}

internal fun MissionStatusReport.toJson(): JSONObject =
    JSONObject()
        .put("revision", revision)
        .put("status", status.name.lowercase())
        .put("verified_bytes", verifiedBytes)
        .put("total_bytes", totalBytes)
        .put("attempt", attempt)
        .put("bytes_per_second", bytesPerSecond)
        .put("game_data_warning", gameDataWarning)
        .apply {
            transferId?.let { put("transfer_id", it) }
            failureCode?.let { put("failure_code", it) }
        }

internal fun missionStatusFromJson(json: JSONObject?): MissionStatusReport? {
    if (json == null) return null
    val status =
        runCatching { MissionCompatibilityStatus.valueOf(json.optString("status").uppercase()) }.getOrNull()
            ?: return null
    return MissionStatusReport(
        revision = json.optString("revision"),
        status = status,
        verifiedBytes = json.optLong("verified_bytes", 0L),
        totalBytes = json.optLong("total_bytes", 0L),
        transferId = json.optString("transfer_id").takeIf(String::isNotBlank),
        attempt = json.optInt("attempt", 0),
        failureCode = json.optString("failure_code").takeIf(String::isNotBlank),
        bytesPerSecond = json.optLong("bytes_per_second", 0L),
        gameDataWarning = json.optBoolean("game_data_warning", false),
    )
}
