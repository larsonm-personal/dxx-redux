/*
 * Auto-join/auto-host support for Android matchmaking integration.
 * The Kotlin launcher sets these globals via JNI before the game reaches
 * the main menu. menu.c checks them on EVENT_WINDOW_ACTIVATED and
 * triggers the appropriate network action without user interaction.
 */

#ifndef DXX_ANDROID_SHARED_NET_AUTO_NET_H
#define DXX_ANDROID_SHARED_NET_AUTO_NET_H

#ifdef ANDROID
/* Keep the saved pilot for empty, coop autosave or transient current names */
const char *auto_net_config_last_player(const char *current, const char *saved);
#endif

#ifdef __ANDROID__

/* Maximum length for a host address string (IP or hostname). */
#define AUTO_NET_ADDR_LEN 128

/* --- globals (defined in auto_net.c, set by JNI) --- */

/* Non-zero when the launcher wants an automatic join. */
extern int auto_join_pending;
/* Explicit validated launcher LAN start; never set by classic native menus */
extern int auto_net_lan_startup;
extern int auto_net_launcher_join_active;
extern int auto_net_startup_test_delay_ms;
extern int auto_net_startup_test_drop_admission;
extern int auto_net_startup_test_duplicates;
extern int auto_net_startup_test_packet_fault;
void auto_net_startup_test_hold(const char *role);
/* Host address to connect to (e.g. "127.0.0.1"). */
extern char auto_join_host_addr[AUTO_NET_ADDR_LEN];
/* Host port to connect to (e.g. 42430). */
extern int auto_join_host_port;
/* Local port for our socket (e.g. 42424). */
extern int auto_join_my_port;

/* Non-zero when the launcher wants to auto-host. */
extern int auto_host_pending;
/* Local port for the host socket. */
extern int auto_host_my_port;
/* Mission filename (e.g. "descent2"). */
extern char auto_host_mission[64];
/* Game mode (NETGAME_ANARCHY, NETGAME_COOPERATIVE, etc.). */
extern int auto_host_mode;
/* Max players (2-8). */
extern int auto_host_max_players;
/* Initial launch roster, separate from capacity reserved for late join */
extern int auto_host_start_players;
static inline int auto_net_host_start_count(int capacity)
{
	return auto_host_start_players >= 1 && auto_host_start_players <= capacity ? auto_host_start_players : capacity;
}
/* Starting level number. */
extern int auto_host_level_num;
/* Difficulty (0-4). */
extern int auto_host_difficulty;
/* Host-side coop QoL default (0/1). */
extern int auto_host_coop_qol;
/* Host-side per-player energy and shield pickup default (0/1) */
extern int auto_host_duplicate_energy_shields;
/* Host-side full death spew default (0/1) */
extern int auto_host_full_death_spew;
/* Independent host options, synchronized with the launcher and netgame */
extern int auto_host_coop_briefings;
extern int auto_host_allow_secret_warps;
/* Host-side player spew persistence default (0/1) */
extern int auto_host_player_spew_no_expire;
/* Host-side client rewind request permission default (0/1). */
extern int auto_host_clients_can_request_rewind;
extern int auto_host_observer;

/* Callsign for auto-created pilot (shared by host and join paths).
 * When non-empty and no pilot exists, a pilot with this name is created
 * automatically before the network action starts. */
extern char auto_net_callsign[10];

/* Client identity UUID (36 chars + null). Set by JNI from
 * ClientIdentity.getInstallationId() or the server's player_id.
 * Used for save-file player matching across sessions. */
#define AUTO_NET_CLIENT_ID_LEN 37
extern char auto_net_client_id[AUTO_NET_CLIENT_ID_LEN];

/* True when callsign is the launcher's transient multiplayer callsign */
int auto_net_is_transient_callsign(const char *callsign);
int auto_net_should_mirror_player_file(const char *callsign);

/* Auto-create a pilot with auto_net_callsign if no pilot exists.
 * Called from main_menu_handler before check_auto_net(). */
int auto_create_pilot(void);

/* Called from main_menu_handler on EVENT_WINDOW_ACTIVATED.
 * Returns 1 if an auto action was started (caller should not proceed
 * with normal menu logic), 0 otherwise. */
int check_auto_net(void);

#endif /* __ANDROID__ */

#endif /* DXX_ANDROID_SHARED_NET_AUTO_NET_H */
