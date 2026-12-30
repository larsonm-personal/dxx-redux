#ifndef DXX_ANDROID_SHARED_NET_UDP_ANDROID_H
#define DXX_ANDROID_SHARED_NET_UDP_ANDROID_H

#include <stdint.h>

#include "net_udp.h"

struct player;
typedef void (*android_net_udp_log_message_fn)(const char *message);
typedef void (*android_net_udp_send_direct_fn)(ubyte *data, int len, int to_player);
typedef void (*android_net_udp_update_address_fn)(int pnum, struct _sockaddr new_addr);
typedef void (*android_net_udp_log_connection_status_fn)(int pnum, int old_type);

#define ANDROID_NET_UDP_WELCOME_SLOT_CLOSED            -1
#define ANDROID_NET_UDP_WELCOME_SLOT_FULL              -2
#define ANDROID_NET_UDP_WELCOME_SLOT_ALREADY_CONNECTED -3
#define ANDROID_NET_UDP_AUTH_INVALID                   -2

#ifdef __ANDROID__
/* Zero means entropy acquisition failed; callers must not open a session */
int android_net_udp_secure_token(void);
void android_net_udp_auth_retire_request(void);
int android_net_udp_auth_accept_dump(uint64_t counter);
uint64_t android_net_udp_auth_player_counter(int player);
void android_net_udp_mpdiag_pkt_dump(const char *label, const ubyte *buf, int len);
int android_net_udp_handle_silent_host_timeout(fix64 now, fix64 timeout);
#endif

int android_net_udp_sockaddr_equal(const struct _sockaddr *a,
                                   const struct _sockaddr *b);
#ifdef __ANDROID__
uint64_t android_net_udp_read_u64_le(const unsigned char *source);
void android_net_udp_write_u64_le(unsigned char *destination,
                                  uint64_t value);
void android_net_udp_auth_reset(int local_player_num, int game_kind);
int android_net_udp_auth_new_generation(void);
int android_net_udp_auth_write_generation(unsigned char *destination,
                                          int destination_size);
int android_net_udp_auth_read_generation(const unsigned char *source,
                                         int source_size);
/* Read-only validation before the engine's full-info parser changes globals */
const char *android_net_udp_game_info_preflight(
    const unsigned char *data, int size, int is_sync, int known_session,
    unsigned int session_token, unsigned int player_token,
    int master_slot, int observer, uint64_t active_visit,
    int *fixed_size, const char **mission_filename);
int android_net_udp_auth_prepare_request(UDP_sequence_packet *request,
                                         unsigned int game_token);
int android_net_udp_auth_validate_request(
    const UDP_sequence_packet *request, unsigned int game_token,
    int player_count, const struct _sockaddr *route_addr, fix64 now);
void android_net_udp_auth_store_player(
    int player_num, const UDP_sequence_packet *request);
void android_net_udp_auth_move_player(int destination_player_num,
                                      int source_player_num);
void android_net_udp_auth_remove_player(int player_num, int player_count);
int android_net_udp_auth_write_player(unsigned char *destination,
                                      int player_num);
int android_net_udp_auth_read_player(const unsigned char *source,
                                     int player_num);
int android_net_udp_auth_begin_challenge(
    int player_num, const UDP_sequence_packet *request,
    unsigned int game_token, const struct _sockaddr *route_addr,
    int is_proxy, int context, fix64 now, unsigned char *packet,
    int packet_size);
int android_net_udp_auth_answer_challenge(
    const unsigned char *data, int data_len, unsigned int game_token,
    int local_player_num, unsigned char *packet, int packet_size);
int android_net_udp_auth_finish_challenge(
    const unsigned char *data, int data_len, unsigned int game_token,
    const struct _sockaddr *route_addr, int is_proxy, int context,
    fix64 now, UDP_sequence_packet *request, int *player_num);
#endif
int android_net_udp_find_player_by_identity(const char *callsign,
                                            struct _sockaddr *addr, int player_count, const struct player *players,
                                            const struct netgame_info *netgame);
int android_net_udp_select_welcome_player_slot(int existing_player_num,
                                               int n_players,
                                               int max_numplayers,
                                               int numplayers,
                                               int game_flags,
                                               fix64 now,
                                               const struct player *players,
                                               const struct netgame_info *netgame,
                                               int *network_player_added);
/* Host consent supplies team 1 or 2. Other joins leave the team vector alone */
int android_net_udp_assign_team(struct netgame_info *netgame, int player_num, int team);
int android_net_udp_prepare_observer_join(UDP_sequence_packet *sync_player,
                                          int *udp_sync_obsnum,
                                          int *network_send_objects,
                                          int *network_send_objnum,
                                          fix64 now,
                                          struct netgame_info *netgame);
void android_net_udp_prepare_reconnect_player(int player_num,
                                              const struct _sockaddr *new_addr,
                                              int is_proxy,
                                              int proxy_through,
                                              int i_am_master,
                                              struct connection_status *statuses,
                                              android_net_udp_update_address_fn update_address);
void android_net_udp_begin_welcome_sync(UDP_sequence_packet *sync_player,
                                        int player_num,
                                        uint *player_tokens,
                                        int *network_send_objects,
                                        int *network_send_objnum,
                                        fix64 now,
                                        fix64 *last_packet_time);
int android_net_udp_objnum_is_past(int objnum,
                                   int player_num,
                                   int object_owner_value,
                                   int network_send_objects,
                                   int network_send_object_mode,
                                   int network_send_objnum);
int android_net_udp_rebind_for_hosting(int *udp_socket, int *udp_bind_loopback,
                                       const char *udp_my_port, unsigned int netgame_token,
                                       void (*close_socket)(int), int (*open_socket)(int, int),
                                       android_net_udp_log_message_fn log_message);
void android_net_udp_send_p2p_reattempt_direct(unsigned int netgame_token,
                                               int player_num,
                                               const struct _sockaddr *connect_to_addr,
                                               int to_player,
                                               android_net_udp_send_direct_fn send_direct);
void android_net_udp_process_p2p_reattempt_direct(const ubyte *data,
                                                  int player_num,
                                                  int master_player_num,
                                                  int i_am_master,
                                                  int max_players,
                                                  fix64 now,
                                                  struct connection_status *statuses,
                                                  android_net_udp_log_message_fn log_message,
                                                  android_net_udp_update_address_fn update_address);
void android_net_udp_reset_proxy(int pnum,
                                 int master_player_num,
                                 int i_am_master,
                                 struct connection_status *status,
                                 android_net_udp_log_connection_status_fn log_connection_status);
void android_net_udp_reattempt_direct(int pnum,
                                      int master_player_num,
                                      int i_am_master,
                                      struct connection_status *status,
                                      fix64 now);

#endif /* DXX_ANDROID_SHARED_NET_UDP_ANDROID_H */
