#ifndef DXX_ROUTE_CONFIRMATION_H
#define DXX_ROUTE_CONFIRMATION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROUTE_CONFIRMATION_CANONICAL_SEED             1u
#define ROUTE_CONFIRMATION_FIXED_HZ                   60
#define ROUTE_CONFIRMATION_MAX_OBJECTIVES             96
#define ROUTE_CONFIRMATION_MAX_FLIGHT_CROSSINGS       128
#define ROUTE_CONFIRMATION_MAX_FLIGHT_PREREQUISITES   24
#define ROUTE_CONFIRMATION_MAX_FLIGHT_DEATHS          8
#define ROUTE_CONFIRMATION_MAX_PRIOR_REACTORS         8
#define ROUTE_CONFIRMATION_MAX_GUIDED_WALLS           10
#define ROUTE_CONFIRMATION_DEFAULT_TIME_LIMIT_SECONDS 180u

struct object;
struct vms_vector;

enum route_confirmation_status {
	ROUTE_CONFIRMATION_IDLE = 0,
	ROUTE_CONFIRMATION_RUNNING = 1,
	ROUTE_CONFIRMATION_CONFIRMED = 2,
	ROUTE_CONFIRMATION_PARTIAL = 3,
	ROUTE_CONFIRMATION_FAILED = 4,
	ROUTE_CONFIRMATION_TIMEOUT = 5,
	ROUTE_CONFIRMATION_UNSUPPORTED = 6
};

typedef struct route_confirmation_objective_result {
	int route_step_index;
	int kind;
	int activation_kind;
	/* level_metadata_route_recovery_kind; recovery never completes its parent */
	int is_switch_restorer;
	int restored_wall_num;
	int trigger_num;
	int64_t completed_ticks;
	unsigned int completed_frame;
	char label[64];
} route_confirmation_objective_result;

typedef struct route_confirmation_rng_stream {
	unsigned int state;
	unsigned int call_count;
} route_confirmation_rng_stream;

typedef struct route_confirmation_rng_boundary {
	route_confirmation_rng_stream simulation;
	route_confirmation_rng_stream effects;
} route_confirmation_rng_boundary;

typedef struct route_confirmation_crossing {
	int from, side, to;
	unsigned int frame;
	int trigger, boost_before, boost_after, boost_speed;
	int action_value, target_segment, target_side;
	int trigger_operated_before, trigger_operated_after;
} route_confirmation_crossing;

typedef struct route_confirmation_carried_key {
	int robot_object, robot_signature, robot_segment;
	int key_object, key_signature, key_segment, powerup;
	int first_shields, last_shields;
	unsigned int player_hits, death_frame, drop_frame;
} route_confirmation_carried_key;

typedef struct route_confirmation_prerequisite {
	int kind, trigger, source_segment, source_side, object, signature;
	int target_segment, target_side, unlock_only;
	unsigned int activation_frame, effect_frame;
	int acquired_key_flag;
	int firing_segment;
	unsigned int shot_frame;
	int shot_weapon, shot_aim[3], shot_impact[3], shot_during_approach;
	int target_wall_flags_before, target_wall_flags_after;
	int wait_wall_type_before, wait_wall_type_after, wait_countdown_before, wait_countdown_after;
	unsigned int crossing_frame;
	int crossing_destination;
	int pickup_powerup;
	int pickup_flags_before, pickup_flags_after, pickup_shields_before, pickup_shields_after;
	int pickup_ammo_index, pickup_ammo_before, pickup_ammo_after;
	int pickup_energy_before, pickup_energy_after;
	route_confirmation_carried_key carried_key;
	int pickup_primary_flags_before, pickup_primary_flags_after;
	int guided_wall_count;
	struct {
		int segment, side, unlock_only;
	} guided_walls[ROUTE_CONFIRMATION_MAX_GUIDED_WALLS];
} route_confirmation_prerequisite;

typedef struct route_confirmation_flight_death {
	unsigned int frame, respawn_frame;
	int segment, lives, key_flags;
	int respawn_segment, respawn_lives, respawn_key_flags;
} route_confirmation_flight_death;

typedef struct route_confirmation_player_damage {
	unsigned int frame;
	int segment, shields_before, shields_after;
	int source_object, source_signature, source_type, source_id, source_segment;
} route_confirmation_player_damage;

typedef struct route_confirmation_blastable_wall {
	int wall, segment, side, hitpoints_before, hitpoints_after;
	unsigned int first_hit_frame, player_hits, passable_frame, crossing_frame;
} route_confirmation_blastable_wall;

typedef struct route_confirmation_projectile_damage {
	unsigned int first_damage_frame, last_damage_frame, damage_hits, lethal_damage_frame, launch_frame;
	int projectile_object, projectile_signature, weapon_id;
	struct {
		unsigned int damage_frame, launch_frame;
		int projectile_object, projectile_signature, weapon_id, shields_before, shields_after;
	} largest_impact;
} route_confirmation_projectile_damage;

typedef struct route_confirmation_prior_reactor {
	int object, signature, remaining_objectives;
	route_confirmation_projectile_damage projectile_damage;
} route_confirmation_prior_reactor;

enum route_confirmation_advice_status {
	ROUTE_ADVICE_NO_TARGET,
	ROUTE_ADVICE_PENDING,
	ROUTE_ADVICE_UNAVAILABLE,
	ROUTE_ADVICE_READY
};

#define ROUTE_CONFIRMATION_MAX_ADVICE 24
typedef struct route_confirmation_flight_advice {
	unsigned int frame;
	int progression, companion, companion_command, actor, actor_segment, pilot_segment, status;
	int kind, activation, segment, side, wall, trigger, object, key_flag, approach;
	int executor_planned, executor_agrees, executor_followed_advice;
	int executor_segment, executor_side, executor_trigger, executor_object;
	int executor_key_flag, repeated_after_effect;
	unsigned int crossing_frame;
	int crossing_from, crossing_side, crossing_to;
} route_confirmation_flight_advice;

typedef struct route_confirmation_summary {
	int status;
	unsigned int seed;
	int fixed_hz;
	unsigned int frame_count;
	int64_t elapsed_ticks;
	int reactor_countdown_observed;
	int64_t reactor_destroyed_ticks;
	int reactor_countdown_ticks;
	int objective_count;
	int current_route_step_index;
	int current_kind;
	int current_activation_kind;
	route_confirmation_rng_boundary rng_start;
	route_confirmation_rng_boundary rng_end;
	int player_radius;
	int guidebot_radius;
	int effective_radius;
	int starts_from_current_state;
	/* -1 verifies the whole level; 0/1/2 verify only blue/red/gold pickup */
	int requested_key;
	int requested_segment;
	int requested_exit_trigger;
	int transitioned_level;
	int transitioned_key_flags;
	int start_segment;
	int start_key_flags;
	int start_position[3];
	int actor_segment;
	int actor_position[3];
	int player_flight;
	int flight_zero_thrust;
	int flight_observe_combat;
	struct {
		unsigned int launches, projectiles_damaging_robots, robot_kills, first_hit_frame;
		int64_t robot_damage_fixed;
	} flight_combat;
	int flight_actor_object;
	int flight_actor_signature;
	int flight_from_segment;
	int flight_side;
	int flight_to_segment;
	int flight_entry_blocked;
	int flight_timed_door_from, flight_timed_door_side, flight_timed_door_misses;
	unsigned int flight_timed_door_crossing_frame;
	unsigned int flight_step_started_frame;
	unsigned int flight_crossing_frame;
	int flight_destination;
	int flight_boost;
	int flight_boost_control;
	int flight_goal_segment, flight_goal_side, flight_goal_trigger;
	unsigned int flight_goal_crossing_frame;
	int flight_crossing_count, flight_crossings_omitted;
	route_confirmation_crossing flight_last_crossing, flight_activation, flight_release;
	unsigned int flight_recovery_frame;
	int flight_reactor_object, flight_reactor_signature, flight_reactor_shields;
	int flight_reactor_is_boss;
	int flight_terminal_goal;
	unsigned int flight_mission_completed_frame;
	int flight_reactor_firing_segment;
	unsigned int flight_reactor_destroyed_frame;
	unsigned int flight_reactor_lethal_damage_frame;
	unsigned int flight_reactor_first_damage_frame, flight_reactor_damage_hits;
	route_confirmation_projectile_damage flight_reactor_projectile_damage;
	int flight_prior_reactor_count, flight_prior_reactors_omitted;
	route_confirmation_prior_reactor flight_prior_reactors[ROUTE_CONFIRMATION_MAX_PRIOR_REACTORS];
	unsigned int flight_reactor_lateral_targets;
	unsigned int flight_reactor_transit_frames;
	int flight_reactor_final_shields, flight_pilot_shields_at_first_reactor_hit;
	int flight_countdown_at_start;
	unsigned int flight_escape_sprint_frames;
	unsigned int flight_afterburner_frames;
	int flight_afterburner_charge_spent;
	int flight_actor_shields, flight_actor_energy, flight_actor_flags;
	int flight_actor_lives, flight_actor_score;
	int flight_primary_weapon, flight_secondary_weapon, flight_homing_ammo;
	int flight_start_primary_weapon, flight_start_secondary_weapon, flight_start_homing_ammo;
	int flight_start_shields, flight_start_energy, flight_start_flags, flight_start_lives, flight_start_score;
	int flight_respawn_limit, flight_death_count;
	route_confirmation_flight_death flight_deaths[ROUTE_CONFIRMATION_MAX_FLIGHT_DEATHS];
	int flight_secondary_shots;
	int flight_wall_shot_contacts, flight_selected_wall_shot_contacts;
	int flight_transparent_switch_contacts, flight_opaque_switch_contacts;
	int flight_last_shot_segment, flight_last_shot_side, flight_last_shot_weapon;
	int flight_last_shot_operable;
	int flight_switch_aim_samples;
	int flight_actor_controllable;
	int flight_last_controls[6];
	int flight_last_steering_target[3], flight_last_steering_staging;
	unsigned int flight_player_damage_hits;
	route_confirmation_player_damage flight_first_player_damage, flight_last_player_damage;
	route_confirmation_blastable_wall flight_blastable_wall;
	int flight_contact_kind, flight_contact_segment, flight_contact_side;
	int flight_contact_object, flight_contact_signature, flight_contact_object_type;
	unsigned int flight_contact_frame;
	unsigned int flight_first_unplanned_crossing_frame;
	int flight_unplanned_replans;
	unsigned int flight_deferred_shield_frame;
	int flight_deferred_shield_segment, flight_deferred_shield_object, flight_deferred_shield_signature;
	unsigned int flight_portal_stall_frame;
	int flight_portal_stalls, flight_stalled_segment, flight_stalled_side, flight_stalled_destination;
	int flight_stalled_wall_segment, flight_stalled_wall_side;
	int flight_stalled_reactor_object;
	int flight_stalled_reactor_alive;
	int flight_stalled_return_segment;
	int flight_teleport_count, flight_teleport_from_segment, flight_teleport_from_side;
	int flight_teleport_trigger, flight_teleport_arrival_segment, flight_teleport_arrival_side;
	unsigned int flight_teleport_frame;
	int flight_prerequisite_count;
	int flight_advice_count, flight_advice_omitted;
	route_confirmation_flight_advice flight_advice[ROUTE_CONFIRMATION_MAX_ADVICE];
	int flight_blocked_segment, flight_blocked_side, flight_blocked_wall;
	route_confirmation_prerequisite flight_pending_prerequisite;
	route_confirmation_prerequisite flight_prerequisites[ROUTE_CONFIRMATION_MAX_FLIGHT_PREREQUISITES];
	route_confirmation_crossing flight_crossings[ROUTE_CONFIRMATION_MAX_FLIGHT_CROSSINGS];
	char problem[256];
	route_confirmation_objective_result objectives[ROUTE_CONFIRMATION_MAX_OBJECTIVES];
} route_confirmation_summary;

int route_confirmation_start(void);
int route_confirmation_start_from_current_state(void);
int route_confirmation_configure_key_goal(const char *key);
int route_confirmation_configure_segment_goal(const char *segment);
int route_confirmation_commit_player_position(void);
int route_confirmation_configure_exit_goal(const char *trigger);
int route_confirmation_configure_player_flight(int enabled, int zero_thrust,
                                               const char *destination, const char *difficulty, int boost, int boost_control, const char *respawns, int observe_combat);
int route_confirmation_player_flight_difficulty(void);
int route_confirmation_configure_advice_observer(int mode);
int route_confirmation_configure_player_prefix(const char *count);
int route_confirmation_finish_player_prefix(void);
void route_confirmation_note_player_crossing(const struct object *player, int from, int side, int to, int after_trigger);
void route_confirmation_note_player_teleport(const struct object *player, int trigger, int segment, int side);
void route_confirmation_note_player_collision(const struct object *player, int fate, int segment, int side, int object);
void route_confirmation_note_player_damage(const struct object *player, const struct object *source, int before, int after);
void route_confirmation_note_player_pickup(const struct object *player, const struct object *pickup, int shields_before, int energy_before,
                                           int flags_before, int ammo_before, int primary_flags_before);
void route_confirmation_note_robot_damage(const struct object *robot, int killer_object, const struct object *projectile, int shields_before);
void route_confirmation_note_key_drop(const struct object *robot, const struct object *pickup);
void route_confirmation_note_player_wall_shot(const struct object *weapon, int segment, int side, int blew_up, const struct vms_vector *impact);
void route_confirmation_note_blastable_wall_damage(const struct object *weapon, int segment, int side, int wall, int before, int after);
void route_confirmation_note_weapon_created(const struct object *weapon, const struct object *immediate_parent);
void route_confirmation_note_reactor_damage(const struct object *player, const struct object *reactor, const struct object *projectile, int shields_before);
int route_confirmation_native_mission_end(int destination);
int route_confirmation_secret_return_pending(void);
int route_confirmation_handle_requested_exit_trigger(int objnum, int trigger);
int route_confirmation_run_exit_transition(void);
int route_confirmation_set_time_limit_seconds(unsigned int seconds);
/* Test-only speed variation; null selects the canonical 160 percent */
int route_confirmation_configure_speed(const char *percent);
int route_confirmation_speed_percent(void);
void route_confirmation_scale_path_velocity(const struct object *objp, struct vms_vector *velocity);
void route_confirmation_prepare_frame_time(void);
void route_confirmation_before_frame(void);
void route_confirmation_after_frame(void);
void route_confirmation_stop(void);
int route_confirmation_is_terminal(void);
/* Only the scripted actor needs exact, one-way objective endpoints */
int route_confirmation_controls_companion(const struct object *objp);
int route_confirmation_drive_companion(struct object *objp);
int route_confirmation_handle_exit_trigger(int objnum);
int route_confirmation_handle_final_boss_endlevel(void);
const route_confirmation_summary *route_confirmation_get_summary(void);
const char *route_confirmation_status_name(int status);

#ifdef __cplusplus
}
#endif

#endif
