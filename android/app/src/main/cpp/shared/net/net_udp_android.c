#include "net_udp_android.h"
#include "net_udp_launch_admission.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __ANDROID__
#include <time.h>
#include "android_crash_handler.h"
#include "android_log.h"
#include "net_udp_reconnect_auth.h"
#include "net_udp_reconnect_jni.h"
#endif

#include "strutil.h"
#include "multi.h"
#include "player.h"
#include "game.h"

#ifdef __ANDROID__
int android_net_udp_secure_token(void)
{
	/* Keep zero reserved for absent session/attempt state */
	for (int i = 0; i < 4; ++i) {
		int token = 0;
		if (!android_net_udp_reconnect_random((uint8_t *) &token, sizeof(token))) return 0;
		if (token) return token;
	}
	return 0;
}

/* Reliable retry expiry can precede the once-per-second liveness check */
int android_net_udp_handle_silent_host_timeout(fix64 now, fix64 timeout)
{
	const int master = multi_who_is_master();
	if (!(Game_mode & GM_MULTI_COOP) || Network_status != NETSTAT_PLAYING ||
	    multi_i_am_master() || is_observer() || master < 0 || master >= N_players ||
	    Players[master].connected == CONNECT_DISCONNECTED ||
	    Netgame.players[master].LastPacketTime <= 0 ||
	    now - Netgame.players[master].LastPacketTime < timeout)
		return 0;
	debug_log(DLOG_NETWORK,
	          "[MPDIAG] reliable timeout defers to cooperative host loss: master=%d age_ms=%lld",
	          master, (long long) ((now - Netgame.players[master].LastPacketTime) * 1000 / F1_0));
	multi_disconnect_player(master);
	return 1;
}

#define ANDROID_NET_UDP_RECONNECT_PENDING_SECONDS 10

typedef struct android_net_udp_pending_reconnect {
	android_net_udp_reconnect_route_proof route_proof;
	UDP_sequence_packet request;
} android_net_udp_pending_reconnect;

static android_net_udp_reconnect_identity
    android_net_udp_player_identities[MAX_PLAYERS + 4];
static android_net_udp_reconnect_identity android_net_udp_local_identity;
static uint64_t android_net_udp_request_floor, android_net_udp_request_visit;
static uint32_t android_net_udp_request_attempt;

void android_net_udp_auth_retire_request(void)
{
	android_net_udp_request_floor = 0;
}

int android_net_udp_auth_accept_dump(uint64_t counter)
{
	return android_net_udp_reconnect_counter_in_window(counter, android_net_udp_request_floor,
	                                                   android_net_udp_local_identity.request_counter);
}

uint64_t android_net_udp_auth_player_counter(int player)
{
	return player >= 0 && player < MAX_PLAYERS + 4 ? android_net_udp_player_identities[player].request_counter : 0;
}
static android_net_udp_pending_reconnect
    android_net_udp_pending_reconnects[MAX_PLAYERS];
static int android_net_udp_local_player_num = -1;
static android_net_udp_reconnect_admission
    android_net_udp_verification_admission;

typedef struct android_net_udp_verification {
	const ubyte *public_key;
	size_t public_key_len;
	const ubyte *message;
	size_t message_len;
	const ubyte *signature;
	size_t signature_len;
} android_net_udp_verification;

static int android_net_udp_auth_verify(void *context)
{
	const android_net_udp_verification *verification =
	    (const android_net_udp_verification *) context;

	const int verified = android_net_udp_reconnect_verify(
	    verification->public_key, verification->public_key_len,
	    verification->message, verification->message_len,
	    verification->signature, verification->signature_len);
#ifndef NDEBUG
	if (!verified) debug_log_force(DLOG_NETWORK, "[STARTUP-AUTH] signature_rejected");
#endif
	return verified;
}

static void android_net_udp_auth_route_bytes(
    const struct _sockaddr *route_addr,
    ubyte route[6])
{
	const struct sockaddr_in *address =
	    (const struct sockaddr_in *) route_addr;

	memcpy(route, &address->sin_addr.s_addr, 4);
	memcpy(route + 4, &address->sin_port, 2);
}

static size_t android_net_udp_auth_build_request_message(
    const UDP_sequence_packet *request, unsigned int game_token,
    ubyte *message, size_t message_size)
{
	ubyte payload[CALLSIGN_LEN + 1 + 5 + 12 + 1];
	size_t offset = 0;

	if (!request)
		return 0;
	memcpy(payload + offset, request->player.callsign, CALLSIGN_LEN + 1);
	offset += CALLSIGN_LEN + 1;
	payload[offset++] = request->player.connected;
	payload[offset++] = request->player.rank;
	payload[offset++] = request->player.color;
	payload[offset++] = request->player.missilecolor;
	payload[offset++] = request->player.observer;
	PUT_INTEL_INT(payload + offset, request->join_attempt);
	offset += 4;
	for (unsigned i = 0; i < 8; ++i) payload[offset++] = (ubyte) (request->join_visit >> (8 * i));
	offset = android_net_udp_launch_admission_bind_purpose(request->type, payload, offset, sizeof(payload));
	if (!offset) return 0;
	return android_net_udp_reconnect_build_request_message(
	    game_token, &request->reconnect_identity, payload, offset,
	    message, message_size);
}

uint64_t android_net_udp_read_u64_le(const ubyte *source)
{
	uint64_t value = 0;
	int i;

	for (i = 0; i < 8; i++)
		value |= (uint64_t) source[i] << (i * 8);
	return value;
}

void android_net_udp_write_u64_le(ubyte *destination,
                                  uint64_t value)
{
	int i;

	for (i = 0; i < 8; i++)
		destination[i] = (ubyte) (value >> (i * 8));
}

void android_net_udp_auth_reset(int local_player_num, int game_kind)
{
	int key_len;
	android_net_udp_auth_retire_request();

	memset(android_net_udp_player_identities, 0,
	       sizeof(android_net_udp_player_identities));
	memset(android_net_udp_pending_reconnects, 0,
	       sizeof(android_net_udp_pending_reconnects));
	memset(&android_net_udp_local_identity, 0,
	       sizeof(android_net_udp_local_identity));
	android_net_udp_reconnect_admission_reset(
	    &android_net_udp_verification_admission, F1_0);
	android_net_udp_local_player_num = local_player_num;
	android_net_udp_local_identity.protocol_version =
	    ANDROID_NET_UDP_RECONNECT_PROTOCOL_VERSION;
	android_net_udp_local_identity.game_kind = (ubyte) game_kind;

	key_len = android_net_udp_reconnect_get_public_key(
	    android_net_udp_local_identity.public_key,
	    sizeof(android_net_udp_local_identity.public_key));
	if (key_len <= 0 ||
	    key_len > ANDROID_NET_UDP_RECONNECT_PUBLIC_KEY_MAX)
		return;
	android_net_udp_local_identity.public_key_len = (ubyte) key_len;

	android_net_udp_reconnect_random(
	    android_net_udp_local_identity.generation_nonce,
	    sizeof(android_net_udp_local_identity.generation_nonce));

	if (local_player_num >= 0 && local_player_num < MAX_PLAYERS)
		android_net_udp_player_identities[local_player_num] =
		    android_net_udp_local_identity;
}

int android_net_udp_auth_new_generation(void)
{
	ubyte nonce[ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE];
	android_net_udp_reconnect_identity local_identity;

	if (!android_net_udp_reconnect_random(nonce, sizeof(nonce)))
		return 0;
	local_identity = android_net_udp_local_identity;
	memcpy(local_identity.generation_nonce, nonce, sizeof(nonce));
	if (!android_net_udp_reconnect_context_valid(&local_identity))
		return 0;
	android_net_udp_local_identity = local_identity;
	memset(android_net_udp_player_identities, 0,
	       sizeof(android_net_udp_player_identities));
	memset(android_net_udp_pending_reconnects, 0,
	       sizeof(android_net_udp_pending_reconnects));
	android_net_udp_reconnect_admission_reset(
	    &android_net_udp_verification_admission, F1_0);
	if (android_net_udp_local_player_num >= 0 &&
	    android_net_udp_local_player_num < MAX_PLAYERS)
		android_net_udp_player_identities
		    [android_net_udp_local_player_num] = local_identity;
	return 1;
}

int android_net_udp_auth_write_generation(unsigned char *destination,
                                          int destination_size)
{
	if (!destination ||
	    destination_size < ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE ||
	    !android_net_udp_reconnect_context_valid(
	        &android_net_udp_local_identity))
		return 0;
	memcpy(destination,
	       android_net_udp_local_identity.generation_nonce,
	       ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE);
	return ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE;
}

int android_net_udp_auth_read_generation(const unsigned char *source,
                                         int source_size)
{
	android_net_udp_reconnect_identity identity;

	if (!source ||
	    source_size < ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE)
		return 0;
	identity = android_net_udp_local_identity;
	memcpy(identity.generation_nonce, source,
	       sizeof(identity.generation_nonce));
	if (!android_net_udp_reconnect_context_valid(&identity))
		return 0;
	android_net_udp_local_identity = identity;
	android_net_udp_reconnect_admission_reset(
	    &android_net_udp_verification_admission, F1_0);
	if (android_net_udp_local_player_num >= 0 &&
	    android_net_udp_local_player_num < MAX_PLAYERS) {
		android_net_udp_player_identities
		    [android_net_udp_local_player_num]
		        .protocol_version =
		    identity.protocol_version;
		android_net_udp_player_identities
		    [android_net_udp_local_player_num]
		        .game_kind = identity.game_kind;
		memcpy(android_net_udp_player_identities
		           [android_net_udp_local_player_num]
		               .generation_nonce,
		       identity.generation_nonce,
		       sizeof(identity.generation_nonce));
	}
	return ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE;
}

const char *android_net_udp_game_info_preflight(
    const unsigned char *data, int size, int is_sync, int known_session,
    unsigned int session_token, unsigned int player_token,
    int master_slot, int observer, uint64_t active_visit,
    int *fixed_size, const char **mission_filename)
{
	/* Mirrors net_udp_send_game_info in both engines. These are serialized
	 * field widths, not sizeof(netgame_info), which includes local state */
	const int player_bytes = CALLSIGN_LEN + 1 + 4 + 37 +
	                         ANDROID_NET_UDP_RECONNECT_PLAYER_AUTH_SIZE + 1 +
	                         (is_sync && Netgame.RetroProtocol ? sizeof(struct _sockaddr) : 0);
	const int players_offset = 7;
	const int game_name_offset = players_offset + (MAX_PLAYERS + 4) * player_bytes;
	const int mission_title_offset = game_name_offset + NETGAME_NAME_LEN + 1;
	const int mission_name_offset = mission_title_offset + MISSION_NAME_LEN + 1;
	const int level_offset = mission_name_offset + 9;
	const int team_name_offset = level_offset + 4 + 9 + 4 + 10;
	const int locations_offset = team_name_offset + 2 * (CALLSIGN_LEN + 1);
	/* Keep this expanded form visibly tied to the serialized layout. */
	const int expected_level_offset = 7 + (MAX_PLAYERS + 4) * player_bytes +
	                                  NETGAME_NAME_LEN + 1 + MISSION_NAME_LEN + 1 + 9;
	const int settings_offset = level_offset + 4 + 9 + 4 + 10 +
	                            2 * (CALLSIGN_LEN + 1) +
	                            MAX_PLAYERS * (4 + MAX_PLAYERS * 2 + 2 + 2 + 4 + 1) +
	                            6 + 20 + 2;
	const int settings_bytes = android_net_udp_local_identity.game_kind ==
	                                   ANDROID_NET_UDP_RECONNECT_GAME_D2
	                               ? 36 /* Includes D2 GuidebotRouting before briefing options */
	                               : 31;
	const int master_offset = settings_offset + settings_bytes;
	const int token_offset = master_offset + 1 + (is_sync ? 4 : 0);
	const int generation_offset = token_offset + 4;
	const int visit_offset = generation_offset + ANDROID_NET_UDP_RECONNECT_GENERATION_SIZE;
#ifdef DXX_BUILD_DESCENT_II
	/* D2 appends the asset owner's fixed identity; D1 wire layout is unchanged */
	const int asset_bytes = D1_IN_D2_NET_ASSET_SIZE;
#else
	const int asset_bytes = 0;
#endif
	android_net_udp_reconnect_identity identity = android_net_udp_local_identity;
	uint32_t received_session;
	uint64_t received_visit;
	int i;

#ifdef DXX_BUILD_DESCENT_II
	*fixed_size = visit_offset + 8 + asset_bytes;
	if (!net_udp_read_mission_filename(data, size, *fixed_size, mission_name_offset, mission_filename))
#else
	(void) fixed_size;
	(void) mission_filename;
	if (!data || size != visit_offset + 8 + asset_bytes)
#endif
		return "full game info size incorrect";
	if (level_offset != expected_level_offset)
		return "full game info internal layout incorrect";
	for (i = 0; i < MAX_PLAYERS + 4; ++i) {
		const unsigned char *player = data + players_offset + i * player_bytes;
#ifdef DXX_BUILD_DESCENT_II
		const unsigned max_connected = CONNECT_KMATRIX_WAITING;
#else
		const unsigned max_connected = CONNECT_END_MENU;
#endif
		if (!memchr(player, '\0', CALLSIGN_LEN + 1) ||
		    player[CALLSIGN_LEN + 1] > max_connected ||
		    player[CALLSIGN_LEN + 2] > 9 ||
		    !memchr(player + CALLSIGN_LEN + 5, '\0', 37))
			return "full game info player record incorrect";
	}
	if (!memchr(data + game_name_offset, '\0', NETGAME_NAME_LEN + 1) ||
	    !memchr(data + mission_title_offset, '\0', MISSION_NAME_LEN + 1) ||
	    !memchr(data + mission_name_offset, '\0', 9) ||
	    !memchr(data + team_name_offset, '\0', CALLSIGN_LEN + 1) ||
	    !memchr(data + team_name_offset + CALLSIGN_LEN + 1, '\0', CALLSIGN_LEN + 1))
		return "full game info string unterminated";
	if (data[level_offset + 4] > NETGAME_BOUNTY || data[level_offset + 5] > 1 ||
	    data[level_offset + 6] >= NDL || data[level_offset + 7] > NETSTAT_ENDLEVEL)
		return "full game info mode or state incorrect";
	for (i = 0; i < MAX_PLAYERS; ++i) {
		const int location = GET_INTEL_INT(data + locations_offset + i * 4);
		if (location < 0 || location >= MAX_PLAYERS)
			return "full game info start location incorrect";
	}
	if (GET_INTEL_SHORT(data + settings_offset) < 1 ||
	    data[settings_offset + 2] > 1 || data[settings_offset + 3] > 1 ||
	    data[settings_offset + 4] > 1 || data[settings_offset + 5] > 1)
		return "full game info transport settings incorrect";
	/* D2 settings index 29 is GuidebotRouting: Original=0, Enhanced=1,
	 * synchronized with guidebot_routing.h and net_udp_send_game_info */
	if (settings_bytes == 36 && data[settings_offset + 29] > 1)
		return "full game info Guidebot routing incorrect";
	if (data[0] != (is_sync ? UPID_SYNC : UPID_GAME_INFO))
		return "full game info type incorrect";
	if (data[master_offset] >= MAX_PLAYERS ||
	    (known_session && data[master_offset] != master_slot))
		return "full game info master slot incorrect";
	if (data[level_offset + 8] > MAX_PLAYERS ||
	    !data[level_offset + 9] || data[level_offset + 9] > MAX_PLAYERS ||
	    data[level_offset + 10] > MAX_PLAYERS)
		return "full game info player count incorrect";
	if (is_sync && !!data[settings_offset + 3] != !!Netgame.RetroProtocol)
		return "full game info sync layout changed";
	if (is_sync && !observer && (uint32_t) GET_INTEL_INT(data + master_offset + 1) != player_token)
		return "full game info player token incorrect";
	received_session = (uint32_t) GET_INTEL_INT(data + token_offset);
	if (!received_session || (known_session && received_session != session_token))
		return "full game info session token incorrect";
	memcpy(identity.generation_nonce, data + generation_offset, sizeof(identity.generation_nonce));
	if (!android_net_udp_reconnect_context_valid(&identity) ||
	    (known_session && memcmp(identity.generation_nonce,
	                             android_net_udp_local_identity.generation_nonce,
	                             sizeof(identity.generation_nonce))))
		return "full game info generation incorrect";
	received_visit = android_net_udp_read_u64_le(data + visit_offset);
	/* Check the existing mode too: an old packet must not disable its own fence */
	if (known_session && (Netgame.gamemode == NETGAME_COOPERATIVE || data[level_offset + 4] == NETGAME_COOPERATIVE) &&
	    received_visit < active_visit)
		return "full game info world visit stale";
	return NULL;
}

static long long startup_auth_clock_us(clockid_t clock)
{
	struct timespec now;
	clock_gettime(clock, &now);
	return (long long) now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

int android_net_udp_auth_prepare_request(UDP_sequence_packet *request,
                                         unsigned int game_token)
{
	ubyte message[160];
	size_t message_len;
	int signature_len;

	if (!request || !android_net_udp_local_identity.public_key_len)
		return 0;
	const long long wall_begin = startup_auth_clock_us(CLOCK_MONOTONIC);
	const long long cpu_begin = startup_auth_clock_us(CLOCK_THREAD_CPUTIME_ID);
	android_net_udp_local_identity.request_counter = android_net_udp_reconnect_next_counter();
	const long long wall_counter = startup_auth_clock_us(CLOCK_MONOTONIC);
	const long long cpu_counter = startup_auth_clock_us(CLOCK_THREAD_CPUTIME_ID);
	if (!android_net_udp_local_identity.request_counter)
		return 0;
	request->reconnect_identity = android_net_udp_local_identity;
	request->reconnect_identity.request_signature_len = 0;
	memset(request->reconnect_identity.request_signature, 0,
	       sizeof(request->reconnect_identity.request_signature));
	message_len = android_net_udp_auth_build_request_message(
	    request, game_token, message, sizeof(message));
	if (!message_len)
		return 0;
	signature_len = android_net_udp_reconnect_sign(
	    message, message_len,
	    request->reconnect_identity.request_signature,
	    sizeof(request->reconnect_identity.request_signature));
	debug_log_force(DLOG_NETWORK,
	                "[STARTUP-AUTH] counter_wall_us=%lld counter_cpu_us=%lld sign_wall_us=%lld sign_cpu_us=%lld",
	                wall_counter - wall_begin, cpu_counter - cpu_begin,
	                startup_auth_clock_us(CLOCK_MONOTONIC) - wall_counter,
	                startup_auth_clock_us(CLOCK_THREAD_CPUTIME_ID) - cpu_counter);
	if (signature_len <= 0 ||
	    signature_len > ANDROID_NET_UDP_RECONNECT_SIGNATURE_MAX)
		return 0;
	request->reconnect_identity.request_signature_len =
	    (ubyte) signature_len;
	if (!android_net_udp_request_floor || request->join_attempt != android_net_udp_request_attempt ||
	    request->join_visit != android_net_udp_request_visit) {
		android_net_udp_request_floor = request->reconnect_identity.request_counter;
		android_net_udp_request_attempt = request->join_attempt;
		android_net_udp_request_visit = request->join_visit;
	}
	android_net_udp_local_identity.request_counter =
	    request->reconnect_identity.request_counter;
	return 1;
}

int android_net_udp_auth_validate_request(
    const UDP_sequence_packet *request, unsigned int game_token,
    int player_count, const struct _sockaddr *route_addr, fix64 now)
{
	ubyte message[160];
	ubyte route[6];
	android_net_udp_verification verification;
	size_t message_len;
	int i;

	if (!request || !route_addr || request->token != game_token ||
	    !android_net_udp_reconnect_identity_valid(
	        &request->reconnect_identity) ||
	    !android_net_udp_reconnect_context_equal(
	        &android_net_udp_local_identity,
	        &request->reconnect_identity))
		return ANDROID_NET_UDP_AUTH_INVALID;
	if (player_count > MAX_PLAYERS)
		player_count = MAX_PLAYERS;
	i = android_net_udp_reconnect_find_public_key(
	    android_net_udp_player_identities, (size_t) player_count,
	    &request->reconnect_identity);
	if (i >= 0) {
		if (!android_net_udp_reconnect_counter_is_newer(
		        request->reconnect_identity.request_counter,
		        android_net_udp_player_identities[i].request_counter))
			return ANDROID_NET_UDP_AUTH_INVALID;
	}
	message_len = android_net_udp_auth_build_request_message(
	    request, game_token, message, sizeof(message));
	if (!message_len)
		return ANDROID_NET_UDP_AUTH_INVALID;
	verification.public_key = request->reconnect_identity.public_key;
	verification.public_key_len =
	    request->reconnect_identity.public_key_len;
	verification.message = message;
	verification.message_len = message_len;
	verification.signature =
	    request->reconnect_identity.request_signature;
	verification.signature_len =
	    request->reconnect_identity.request_signature_len;
	android_net_udp_auth_route_bytes(route_addr, route);
	if (!android_net_udp_reconnect_verify_admitted(
	        &android_net_udp_verification_admission, route,
	        sizeof(route), now, android_net_udp_auth_verify,
	        &verification))
		return ANDROID_NET_UDP_AUTH_INVALID;
	return i;
}

void android_net_udp_auth_store_player(
    int player_num, const UDP_sequence_packet *request)
{
	if (!request || player_num < 0 || player_num >= MAX_PLAYERS + 4)
		return;
	debug_log(DLOG_NETWORK, "[REJOIN] identity_store slot=%d old_counter=%llu new_counter=%llu",
	          player_num, (unsigned long long) android_net_udp_player_identities[player_num].request_counter,
	          (unsigned long long) request->reconnect_identity.request_counter);
	android_net_udp_player_identities[player_num] =
	    request->reconnect_identity;
	android_net_udp_player_identities[player_num].request_signature_len = 0;
	memset(android_net_udp_player_identities[player_num].request_signature,
	       0,
	       sizeof(android_net_udp_player_identities[player_num]
	                  .request_signature));
}

void android_net_udp_auth_move_player(int destination_player_num,
                                      int source_player_num)
{
	if (destination_player_num < 0 ||
	    destination_player_num >= MAX_PLAYERS + 4 ||
	    source_player_num < 0 ||
	    source_player_num >= MAX_PLAYERS + 4 ||
	    destination_player_num == source_player_num)
		return;
	android_net_udp_player_identities[destination_player_num] =
	    android_net_udp_player_identities[source_player_num];
	memset(&android_net_udp_player_identities[source_player_num], 0,
	       sizeof(android_net_udp_player_identities[0]));
}

void android_net_udp_auth_remove_player(int player_num, int player_count)
{
	int i;

	if (player_num < 0 || player_num >= player_count ||
	    player_count > MAX_PLAYERS + 4)
		return;
	for (i = player_num; i < player_count - 1; i++)
		android_net_udp_player_identities[i] =
		    android_net_udp_player_identities[i + 1];
	memset(&android_net_udp_player_identities[player_count - 1], 0,
	       sizeof(android_net_udp_player_identities[0]));
}

int android_net_udp_auth_write_player(unsigned char *destination,
                                      int player_num)
{
	const android_net_udp_reconnect_identity *identity;

	if (!destination || player_num < 0 || player_num >= MAX_PLAYERS + 4)
		return 0;
	identity = &android_net_udp_player_identities[player_num];
	return android_net_udp_reconnect_write_player_identity(
	    destination, ANDROID_NET_UDP_RECONNECT_PLAYER_AUTH_SIZE,
	    identity);
}

int android_net_udp_auth_read_player(const unsigned char *source,
                                     int player_num)
{
	android_net_udp_reconnect_identity decoded;
	android_net_udp_reconnect_identity *identity;
	int result;

	if (!source || player_num < 0 || player_num >= MAX_PLAYERS + 4)
		return 0;
	identity = &android_net_udp_player_identities[player_num];
	result = android_net_udp_reconnect_read_player_identity(
	    source, ANDROID_NET_UDP_RECONNECT_PLAYER_AUTH_SIZE, &decoded);
	if (!result)
		return 0;
	if (decoded.public_key_len) {
		if (!android_net_udp_reconnect_context_valid(&decoded) ||
		    decoded.game_kind != android_net_udp_local_identity.game_kind) {
			memset(identity, 0, sizeof(*identity));
			return result;
		}
	}
	if (identity->request_counter != decoded.request_counter ||
	    identity->public_key_len != decoded.public_key_len ||
	    (decoded.public_key_len && !android_net_udp_reconnect_public_key_equal(identity, &decoded))) {
		debug_log(DLOG_NETWORK, "[REJOIN] identity_receive slot=%d old_counter=%llu new_counter=%llu same_key=%d",
		          player_num, (unsigned long long) identity->request_counter,
		          (unsigned long long) decoded.request_counter,
		          android_net_udp_reconnect_public_key_equal(identity, &decoded));
	}
	*identity = decoded;
	return result;
}

int android_net_udp_auth_begin_challenge(
    int player_num, const UDP_sequence_packet *request,
    unsigned int game_token, const struct _sockaddr *route_addr,
    int is_proxy, int context, fix64 now, unsigned char *packet,
    int packet_size)
{
	android_net_udp_pending_reconnect *pending;
	ubyte challenge[ANDROID_NET_UDP_RECONNECT_CHALLENGE_SIZE];
	ubyte route[6];

	if (!request || !route_addr || !packet ||
	    player_num < 0 || player_num >= MAX_PLAYERS ||
	    packet_size < ANDROID_NET_UDP_RECONNECT_CHALLENGE_PACKET_SIZE)
		return 0;
	pending = &android_net_udp_pending_reconnects[player_num];
	if (!android_net_udp_reconnect_public_key_equal(
	        &android_net_udp_player_identities[player_num],
	        &request->reconnect_identity) ||
	    !android_net_udp_reconnect_context_equal(
	        &android_net_udp_player_identities[player_num],
	        &request->reconnect_identity))
		return 0;
	if (!android_net_udp_reconnect_random(
	        challenge, sizeof(challenge)))
		return 0;
	android_net_udp_auth_route_bytes(route_addr, route);
	if (!android_net_udp_reconnect_stage_route_proof(
	        &pending->route_proof,
	        android_net_udp_player_identities[player_num]
	            .request_counter,
	        request->reconnect_identity.request_counter, route,
	        sizeof(route), is_proxy, context,
	        now + F1_0 * ANDROID_NET_UDP_RECONNECT_PENDING_SECONDS,
	        challenge))
		return 0;
	pending->request = *request;

	memset(packet, 0,
	       ANDROID_NET_UDP_RECONNECT_CHALLENGE_PACKET_SIZE);
	packet[0] = UPID_RECONNECT_CHALLENGE;
	PUT_INTEL_INT(packet + 1, game_token);
	packet[5] = (ubyte) player_num;
	memcpy(packet + 6, pending->route_proof.challenge,
	       sizeof(pending->route_proof.challenge));
	return ANDROID_NET_UDP_RECONNECT_CHALLENGE_PACKET_SIZE;
}

int android_net_udp_auth_answer_challenge(
    const unsigned char *data, int data_len, unsigned int game_token,
    int local_player_num, unsigned char *packet, int packet_size)
{
	ubyte message[80];
	size_t message_len;
	int signature_len;

	if (!data || !packet ||
	    data_len != ANDROID_NET_UDP_RECONNECT_CHALLENGE_PACKET_SIZE ||
	    packet_size < ANDROID_NET_UDP_RECONNECT_PROOF_PACKET_SIZE ||
	    GET_INTEL_INT(data + 1) != game_token ||
	    data[5] >= MAX_PLAYERS)
		return 0;
	/* Joining uses a temporary slot until object sync assigns the real one.
	 * The master challenges the previously authenticated slot instead. The
	 * caller has checked the master address and session token; the proof
	 * still binds our key, session generation, slot and fresh challenge */
	if (data[5] != local_player_num && Network_status != NETSTAT_WAITING) {
		debug_log(DLOG_NETWORK,
		          "[MPDIAG] reconnect challenge slot mismatch: host=%u local=%d status=%d",
		          (unsigned) data[5], local_player_num, Network_status);
		return 0;
	}
	if (data[5] != local_player_num)
		debug_log(DLOG_NETWORK,
		          "[MPDIAG] reconnect challenge for returning slot=%u temporary=%d",
		          (unsigned) data[5], local_player_num);
	message_len = android_net_udp_reconnect_build_challenge_message(
	    game_token, data[5], &android_net_udp_local_identity,
	    data + 6, message, sizeof(message));
	if (!message_len)
		return 0;

	memset(packet, 0, ANDROID_NET_UDP_RECONNECT_PROOF_PACKET_SIZE);
	packet[0] = UPID_RECONNECT_PROOF;
	PUT_INTEL_INT(packet + 1, game_token);
	packet[5] = data[5];
	memcpy(packet + 6, data + 6,
	       ANDROID_NET_UDP_RECONNECT_CHALLENGE_SIZE);
	signature_len = android_net_udp_reconnect_sign(
	    message, message_len, packet + 39,
	    ANDROID_NET_UDP_RECONNECT_SIGNATURE_MAX);
	if (signature_len <= 0 ||
	    signature_len > ANDROID_NET_UDP_RECONNECT_SIGNATURE_MAX)
		return 0;
	packet[38] = (ubyte) signature_len;
	return ANDROID_NET_UDP_RECONNECT_PROOF_PACKET_SIZE;
}

int android_net_udp_auth_finish_challenge(
    const unsigned char *data, int data_len, unsigned int game_token,
    const struct _sockaddr *route_addr, int is_proxy, int context,
    fix64 now, UDP_sequence_packet *request, int *player_num)
{
	android_net_udp_pending_reconnect *pending;
	ubyte message[80];
	ubyte route[6];
	android_net_udp_verification verification;
	size_t message_len;
	int slot;
	int signature_len;

	if (!data || !route_addr || !request || !player_num ||
	    data_len != ANDROID_NET_UDP_RECONNECT_PROOF_PACKET_SIZE ||
	    GET_INTEL_INT(data + 1) != game_token)
		return 0;
	slot = data[5];
	if (slot < 0 || slot >= MAX_PLAYERS)
		return 0;
	pending = &android_net_udp_pending_reconnects[slot];
	signature_len = data[38];
	android_net_udp_auth_route_bytes(route_addr, route);
	if (signature_len <= 0 ||
	    signature_len > ANDROID_NET_UDP_RECONNECT_SIGNATURE_MAX ||
	    !android_net_udp_reconnect_route_claim_matches(
	        &pending->route_proof, route, sizeof(route), is_proxy,
	        context, now, data + 6) ||
	    !android_net_udp_reconnect_public_key_equal(
	        &android_net_udp_player_identities[slot],
	        &pending->request.reconnect_identity))
		return 0;
	message_len = android_net_udp_reconnect_build_challenge_message(
	    game_token, (ubyte) slot,
	    &pending->request.reconnect_identity,
	    pending->route_proof.challenge, message, sizeof(message));
	if (!message_len)
		return 0;
	verification.public_key =
	    android_net_udp_player_identities[slot].public_key;
	verification.public_key_len =
	    android_net_udp_player_identities[slot].public_key_len;
	verification.message = message;
	verification.message_len = message_len;
	verification.signature = data + 39;
	verification.signature_len = (size_t) signature_len;
	if (!android_net_udp_reconnect_verify_admitted(
	        &android_net_udp_verification_admission, route,
	        sizeof(route), now, android_net_udp_auth_verify,
	        &verification))
		return 0;
	if (!android_net_udp_reconnect_commit_route_proof(
	        &pending->route_proof,
	        &android_net_udp_player_identities[slot].request_counter))
		return 0;

	*request = pending->request;
	*player_num = slot;
	memset(pending, 0, sizeof(*pending));
	return 1;
}
#endif

#ifdef __ANDROID__
void android_net_udp_mpdiag_pkt_dump(const char *label, const ubyte *buf, int len)
{
	static char msg[4096];
	int pos;
	int i;

	crash_breadcrumb_v("pktdump: %s len=%d", label, len);
	pos = snprintf(msg, sizeof(msg), "%s len=%d ", label, len);
	for (i = 0; i < len && pos + 2 < (int) sizeof(msg); i++)
		pos += snprintf(msg + pos, sizeof(msg) - pos, "%02x", buf[i]);
	crash_breadcrumb("pktdump: hex done, calling debug_log");
	debug_log(DLOG_NETWORK, "[PKTDUMP] %s", msg);
	crash_breadcrumb("pktdump: done");
}
#endif

int android_net_udp_sockaddr_equal(const struct _sockaddr *a,
                                   const struct _sockaddr *b)
{
	const struct sockaddr_in *sa = (const struct sockaddr_in *) a;
	const struct sockaddr_in *sb = (const struct sockaddr_in *) b;

	return sa->sin_addr.s_addr == sb->sin_addr.s_addr &&
	       sa->sin_port == sb->sin_port;
}

int android_net_udp_find_player_by_identity(const char *callsign,
                                            struct _sockaddr *addr, int player_count, const struct player *players,
                                            const struct netgame_info *netgame)
{
	int i;

	for (i = 0; i < player_count; i++) {
		if (!d_stricmp(players[i].callsign, callsign) &&
		    android_net_udp_sockaddr_equal(
		        addr,
		        (struct _sockaddr *) &netgame->players[i].protocol.udp.addr))
			return i;
	}
	return -1;
}

int android_net_udp_select_welcome_player_slot(int existing_player_num,
                                               int n_players,
                                               int max_numplayers,
                                               int numplayers,
                                               int game_flags,
                                               fix64 now,
                                               const struct player *players,
                                               const struct netgame_info *netgame,
                                               int *network_player_added)
{
	int i;
	int oldest_player = -1;
	int activeplayers = 0;
	fix64 oldest_time = now;

	if (network_player_added)
		*network_player_added = 0;

	if (!players || !netgame || existing_player_num < -1 || existing_player_num >= MAX_PLAYERS ||
	    n_players < 0 || n_players > MAX_PLAYERS || max_numplayers < 1 || max_numplayers > MAX_PLAYERS ||
	    numplayers < 0 || numplayers > MAX_PLAYERS)
		return ANDROID_NET_UDP_WELCOME_SLOT_FULL;

	if (existing_player_num != -1) {
		if (players[existing_player_num].connected == CONNECT_PLAYING)
			return ANDROID_NET_UDP_WELCOME_SLOT_ALREADY_CONNECTED;
		return existing_player_num;
	}

	if (!(game_flags & NETGAME_FLAG_CLOSED) && (n_players < max_numplayers)) {
		if (network_player_added)
			*network_player_added = 1;
		return n_players;
	}

	if (game_flags & NETGAME_FLAG_CLOSED)
		return ANDROID_NET_UDP_WELCOME_SLOT_CLOSED;

	for (i = 0; i < numplayers; i++)
		if (netgame->players[i].connected)
			activeplayers++;

	if (activeplayers >= max_numplayers)
		return ANDROID_NET_UDP_WELCOME_SLOT_FULL;

	for (i = 0; i < n_players; i++) {
		if (!players[i].connected &&
		    (netgame->players[i].LastPacketTime < oldest_time)) {
			oldest_time = netgame->players[i].LastPacketTime;
			oldest_player = i;
		}
	}

	if (oldest_player == -1)
		return ANDROID_NET_UDP_WELCOME_SLOT_FULL;

	if (network_player_added)
		*network_player_added = 1;
	return oldest_player;
}

int android_net_udp_assign_team(struct netgame_info *netgame, int player_num, int team)
{
	if (!netgame || player_num < 0 || player_num >= MAX_PLAYERS) return 0;
	if (team == 1)
		netgame->team_vector &= ~(1u << player_num);
	else if (team == 2)
		netgame->team_vector |= 1u << player_num;
	else
		return 0;
	return 1;
}

int android_net_udp_prepare_observer_join(UDP_sequence_packet *sync_player,
                                          int *udp_sync_obsnum,
                                          int *network_send_objects,
                                          int *network_send_objnum,
                                          fix64 now,
                                          struct netgame_info *netgame)
{
	int obsnum = 0;

	if (!netgame || !sync_player || netgame->numobservers >= netgame->max_numobservers ||
	    netgame->numobservers >= MAX_OBSERVERS) return 0;

	while (obsnum < MAX_OBSERVERS && netgame->observers[obsnum].connected)
		obsnum++;
	if (obsnum == MAX_OBSERVERS) return 0;

	netgame->numobservers++;
	sync_player->player.connected = OBSERVER_PLAYER_ID;
	if (udp_sync_obsnum)
		*udp_sync_obsnum = obsnum;
	if (network_send_objects)
		*network_send_objects = 1;
	if (network_send_objnum)
		*network_send_objnum = -1;

	netgame->observers[obsnum].LastPacketTime = now;
	netgame->observers[obsnum].connected = 0;
	netgame->observers[obsnum].protocol.udp.addr = sync_player->player.protocol.udp.addr;
	strncpy(netgame->observers[obsnum].callsign, sync_player->player.callsign, CALLSIGN_LEN);
	netgame->observers[obsnum].callsign[CALLSIGN_LEN] = 0;
	return 1;
}

void android_net_udp_prepare_reconnect_player(int player_num,
                                              const struct _sockaddr *new_addr,
                                              int is_proxy,
                                              int proxy_through,
                                              int i_am_master,
                                              struct connection_status *statuses,
                                              android_net_udp_update_address_fn update_address)
{
#ifdef __ANDROID__
	if (!is_proxy && new_addr && update_address)
		update_address(player_num, *new_addr);

	if (statuses && i_am_master) {
		statuses[player_num].type =
		    is_proxy ? CONNT_PROXY : CONNT_DIRECT;
		if (is_proxy)
			statuses[player_num].proxy_through = proxy_through;
	}
#else
	if (new_addr && update_address)
		update_address(player_num, *new_addr);
	(void) is_proxy;
	(void) proxy_through;
	(void) i_am_master;
	(void) statuses;
#endif
}

void android_net_udp_begin_welcome_sync(UDP_sequence_packet *sync_player,
                                        int player_num,
                                        uint *player_tokens,
                                        int *network_send_objects,
                                        int *network_send_objnum,
                                        fix64 now,
                                        fix64 *last_packet_time)
{
	if (!sync_player || player_num < 0 || player_num >= MAX_PLAYERS) return;
	sync_player->player.connected = player_num;
#ifdef __ANDROID__
	/* Pending transfers publish their identity with the successful SYNC */
	if (!sync_player->join_attempt)
		android_net_udp_auth_store_player(player_num, sync_player);
#endif
	if (player_tokens)
		player_tokens[player_num] = sync_player->token;
	if (network_send_objects)
		*network_send_objects = 1;
	if (network_send_objnum)
		*network_send_objnum = -1;
	if (last_packet_time)
		*last_packet_time = now;
}

int android_net_udp_objnum_is_past(int objnum,
                                   int player_num,
                                   int object_owner_value,
                                   int network_send_objects,
                                   int network_send_object_mode,
                                   int network_send_objnum)
{
	if (!network_send_objects) return 0;
	const int obj_mode = object_owner_value != -1 && object_owner_value != player_num;
	if (obj_mode != network_send_object_mode) return obj_mode < network_send_object_mode;
	return objnum < network_send_objnum;
}

int android_net_udp_rebind_for_hosting(int *udp_socket, int *udp_bind_loopback,
                                       const char *udp_my_port, unsigned int netgame_token,
                                       void (*close_socket)(int), int (*open_socket)(int, int),
                                       android_net_udp_log_message_fn log_message)
{
	char logbuf[128];
	int port;

	if (udp_socket[0] == -1)
		return -1;
	if (!*udp_bind_loopback)
		return 0;

	port = atoi(udp_my_port);
	snprintf(logbuf, sizeof(logbuf), "rebind_for_hosting: closing loopback socket, reopening on 0.0.0.0:%d", port);
	log_message(logbuf);
	close_socket(0);
	*udp_bind_loopback = 0;
	if (open_socket(0, port) != 0) {
		snprintf(logbuf, sizeof(logbuf), "rebind_for_hosting: FAILED to reopen socket on port %d", port);
		log_message(logbuf);
		return -1;
	}
	snprintf(logbuf, sizeof(logbuf), "rebind_for_hosting: socket=%d now on 0.0.0.0:%d token=%u",
	         udp_socket[0], port, netgame_token);
	log_message(logbuf);
	return 0;
}

void android_net_udp_send_p2p_reattempt_direct(unsigned int netgame_token,
                                               int player_num,
                                               const struct _sockaddr *connect_to_addr,
                                               int to_player,
                                               android_net_udp_send_direct_fn send_direct)
{
	ubyte buf[UPID_REATTEMPT_DIRECT_SIZE];
	int len = 0;

	if (!connect_to_addr || !send_direct)
		return;

	memset(buf, 0, sizeof(buf));
	buf[len] = UPID_REATTEMPT_DIRECT;
	len++;
	PUT_INTEL_INT(buf + len, netgame_token);
	len += 4;
	buf[len] = player_num;
	len++;
	memcpy(buf + len, connect_to_addr, sizeof(*connect_to_addr));

	send_direct(buf, sizeof(buf), to_player);
}

void android_net_udp_reattempt_direct(int pnum,
                                      int master_player_num,
                                      int i_am_master,
                                      struct connection_status *status,
                                      fix64 now)
{
	if (!status)
		return;
	if (pnum == master_player_num)
		return;
	if (i_am_master)
		return;

	status->holepunch_attempts = 0;
	status->last_direct_pong = now;
}

void android_net_udp_process_p2p_reattempt_direct(const ubyte *data,
                                                  int player_num,
                                                  int master_player_num,
                                                  int i_am_master,
                                                  int max_players,
                                                  fix64 now,
                                                  struct connection_status *statuses,
                                                  android_net_udp_log_message_fn log_message,
                                                  android_net_udp_update_address_fn update_address)
{
	struct _sockaddr new_address;
	int len = 0;
	int pnum;

	len++;
	len += 4;
	pnum = data[len];
	len++;

	if (pnum == master_player_num) {
		if (log_message)
			log_message("Attempting reconnect to master, illegal.");
		return;
	}

	if (pnum == player_num) {
		if (log_message)
			log_message("Attempting reconnect to self, illegal.");
		return;
	}

	if (pnum >= max_players) {
		if (log_message)
			log_message("Attempting connection to illegal player num.");
		return;
	}

	memcpy(&new_address, data + len, sizeof(new_address));
	if (update_address)
		update_address(pnum, new_address);
	android_net_udp_reattempt_direct(pnum, master_player_num, i_am_master,
	                                 statuses ? &statuses[pnum] : NULL, now);
}

void android_net_udp_reset_proxy(int pnum,
                                 int master_player_num,
                                 int i_am_master,
                                 struct connection_status *status,
                                 android_net_udp_log_connection_status_fn log_connection_status)
{
	if (!status)
		return;
	if (pnum == master_player_num)
		return;
	if (i_am_master)
		return;
	if (log_connection_status)
		log_connection_status(pnum, status->type);
	status->type = CONNT_PROXY;
	status->proxy_through = master_player_num;
}
