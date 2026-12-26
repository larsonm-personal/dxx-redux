#include "secretarea.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bm.h"
#include "cntrlcen.h"
#include "effects.h"
#include "game.h"
#include "gameseg.h"
#include "gameseq.h"
#include "fvi.h"
#include "route_collision.h"
#include "hudmsg.h"
#include "laser.h"
#include "guidebot_goal_search.h"
#include "guidebot_route_certifier.h"
#ifdef DXX_BUILD_DESCENT_II
#include "collide.h"
#include "guidebot_metadata_save_fields.h"
#include "guidebot_metadata_snapshot.h"
#endif
#include "level_metadata_scan.h"
#include "object.h"
#include "player.h"
#include "physfsx.h"
#include "polyobj.h"
#include "powerup.h"
#include "robot.h"
#include "route_snapshot_c.h"
#include "route_analysis_cache.h"
#include "route_confirmation.h"
#ifdef DXX_XL_RUNTIME
#include "doorway.h"
#include "preview.h"
#include "route_transport.h"
#include "resource_validation.h"
#include "texture_pixels.h"
#include "object_trigger.h"
#include "boss_spawn.h"
#endif
#include "secret_area_item_names.h"
#include "textures.h"
#include "segment.h"
#include "automap.h"
#include "switch.h"
#include "trigger_navigation_actions.h"
#include "wall.h"
#include "weapon.h"
#ifdef __ANDROID__
#include <stdatomic.h>
#include "android_log.h"
#include "android_level_preview.h"
#include "android_native_build_info.h"
#include "android_profile.h"
#include "state_checkpoint.h"
#include "android_route_metadata.h"
#include <unistd.h>
#endif
#ifdef DXX_BUILD_DESCENT_II
#include "ai.h"
#include "escort.h"
#include "mission.h"
#include "d1_in_d2/d1_in_d2.h"
#endif
#ifdef NETWORK
#include "multi.h"
#endif

static secret_area_state Secret_area_state;
static int Secret_area_inventory_valid;
static int Secret_area_texture_complete;
static char Secret_area_level_file[PATH_MAX];
static unsigned long long Secret_area_level_identity;
static unsigned long long Secret_area_native_d1_level_identity;
static int Secret_area_bitmap_flags[MAX_BITMAP_FILES];
static int Secret_area_texture_flags[MAX_TEXTURES];
static unsigned char Secret_area_trigger_side[SECRET_AREA_MAX_SEGMENTS][SECRET_AREA_MAX_SIDES];
static level_metadata_state Level_metadata_canonical_state;
#ifdef DXX_BUILD_DESCENT_II
static int Level_metadata_canonical_reactor;
static int Level_metadata_canonical_boss;
#endif
static route_planner_plan_summary Level_metadata_canonical_plan_summary;
static int Level_metadata_canonical_plan_summary_valid;
static level_metadata_state Level_metadata_live_route_state;
static int Level_metadata_live_route_state_valid;
static route_planner_plan_summary Level_metadata_live_plan_summary;
static int Level_metadata_live_plan_summary_valid;
static level_metadata_state Level_metadata_live_candidate_state;
static route_planner_plan_summary Level_metadata_live_candidate_summary;
static guidebot_route_validity_certificate
    Level_metadata_live_candidate_certificate;
static route_snapshot_summary Level_metadata_canonical_snapshot;
static int Level_metadata_canonical_snapshot_valid;
static unsigned long long Level_metadata_canonical_analysis_profile_hash;
static route_snapshot_summary Level_metadata_live_snapshot;
static int Level_metadata_live_snapshot_valid;
static unsigned long long Level_metadata_progression_object_audit_hash;
static int Level_metadata_progression_object_audit_hash_valid;
static unsigned long long Level_metadata_navigation_access_audit_hash;
static int Level_metadata_navigation_access_audit_hash_valid;
static int Level_metadata_route_start_objnum = -1;
static int Level_metadata_route_start_seg = -1;
static int Level_metadata_live_route_target_seg = -1;
static int Secret_area_reveal_unfound;
static int Level_metadata_objective_mode;
static int Level_metadata_expensive_planning_allowed = 1;
static int Level_metadata_defer_guidebot_accessibility;
static int Level_metadata_route_readiness = LEVEL_METADATA_READINESS_CALCULATING;
static unsigned int Level_metadata_route_revision;
#ifdef __ANDROID__
static atomic_int Level_metadata_background_result;
static int Level_metadata_pending_cache_miss_logged;
#define LEVEL_METADATA_MAX_PUBLICATION_ADOPTION_ATTEMPTS 30
#endif
static route_analysis_cache_summary Level_metadata_analysis_cache_summary;
static guidebot_route_shadow_summary Level_metadata_route_shadow_summary;
static level_metadata_state Level_metadata_shadow_route_state;
static route_planner_plan_summary Level_metadata_shadow_plan_summary;
static guidebot_route_certifier_workspace Level_metadata_route_certifier_workspace;
static guidebot_route_certifier_workspace Level_metadata_route_frontier_workspace;
static guidebot_route_certifier_summary Level_metadata_route_certifier_summary;
static guidebot_route_validity_certificate Level_metadata_live_certificate;
static guidebot_route_decision Level_metadata_published_route_decision;
static int Level_metadata_published_route_decision_valid;
static int Level_metadata_live_route_provenance;
static unsigned long long Level_metadata_route_shadow_logged_hash;
static level_metadata_live_work_summary Level_metadata_live_work_summary;
static int Level_metadata_live_route_work_pending;

#ifdef __ANDROID__
static unsigned long long level_metadata_live_work_clock_us(void *user)
{
	(void) user;
	return (unsigned long long) android_profile_monotonic_us();
}
#endif

static int level_metadata_gameplay_full_planner_allowed(void)
{
#ifdef __ANDROID__
	return 0;
#else
	return Level_metadata_expensive_planning_allowed;
#endif
}

#ifdef __ANDROID__
static void level_metadata_build_unexplored_candidate(
    const level_metadata_scan_view *view,
    const level_metadata_unexplored_route *unexplored,
    level_metadata_state *state,
    route_planner_plan_summary *summary)
{
	level_metadata_route_step *start;
	level_metadata_route_step *target;

	level_metadata_state_clear(state);
	state->route_status = LEVEL_METADATA_ROUTE_OK;
	state->route_step_count = 2;
	start = &state->route_steps[0];
	start->kind = LEVEL_METADATA_ROUTE_START;
	start->seg = view->start_segment;
	start->side = -1;
	start->wall_num = -1;
	start->trigger_num = -1;
	start->key_index = -1;
	start->key_carrier_objnum = -1;
	start->path_terminal_segment = view->start_segment;
	start->path_segment_count = 1;
	snprintf(start->label, sizeof(start->label), "%s", "Start");
	target = &state->route_steps[1];
	target->kind = LEVEL_METADATA_ROUTE_UNEXPLORED;
	target->seg = unexplored->target_seg;
	target->side = -1;
	target->wall_num = -1;
	target->trigger_num = -1;
	target->key_index = -1;
	target->key_carrier_objnum = -1;
	target->path_terminal_segment = unexplored->waypoint_seg;
	target->path_segment_count = 1;
	if (view->segment_center)
		target->activation_pos_valid = view->segment_center(
		    view->user, target->seg, target->activation_pos);
	snprintf(target->label, sizeof(target->label), "%s", "Unexplored");
	memset(summary, 0, sizeof(*summary));
	summary->endpoint_kind = ROUTE_PLANNER_ENDPOINT_UNEXPLORED;
	summary->route_step_count = state->route_step_count;
	summary->first_pending_step = 1;
	summary->first_pending_path_segment_count = 1;
	summary->first_pending_path_terminal_segment =
	    unexplored->waypoint_seg;
	summary->partial_frontier_segment = -1;
}
#endif

static void level_metadata_certify_fresh_live_plan(void)
{
	const int pending_index =
	    Level_metadata_live_plan_summary.first_pending_step;

	memset(
	    &Level_metadata_live_certificate, 0,
	    sizeof(Level_metadata_live_certificate));
	Level_metadata_live_certificate.status =
	    GUIDEBOT_ROUTE_CERTIFICATE_VALID;
	Level_metadata_live_certificate.source_trigger = -1;
	Level_metadata_live_certificate.source_wall = -1;
	Level_metadata_live_certificate.source_object = -1;
	Level_metadata_live_certificate.frontier_segment = -1;
	if (pending_index >= 0 &&
	    pending_index < Level_metadata_live_route_state.route_step_count) {
		const level_metadata_route_step *pending =
		    &Level_metadata_live_route_state.route_steps[pending_index];

		Level_metadata_live_certificate.source_trigger = pending->trigger_num;
		Level_metadata_live_certificate.source_wall = pending->wall_num;
		Level_metadata_live_certificate.source_object =
		    pending->key_carrier_objnum;
		Level_metadata_live_certificate.frontier_segment =
		    Level_metadata_live_plan_summary
		        .first_pending_path_terminal_segment;
	}
}

static void level_metadata_route_shadow_reset(void)
{
	const int enabled = Level_metadata_route_shadow_summary.enabled;

	memset(
	    &Level_metadata_route_shadow_summary, 0,
	    sizeof(Level_metadata_route_shadow_summary));
	Level_metadata_route_shadow_summary.enabled = enabled;
	guidebot_route_decision_clear(
	    &Level_metadata_route_shadow_summary.primary);
	guidebot_route_decision_clear(
	    &Level_metadata_route_shadow_summary.shadow);
	route_snapshot_clear_replay_fixture();
	Level_metadata_route_shadow_logged_hash = 0;
}

static void level_metadata_publish_live_route_decision(void)
{
	guidebot_route_decision decision;
	int valid = guidebot_route_decision_project(
	    Level_metadata_live_route_state_valid
	        ? &Level_metadata_live_route_state
	        : NULL,
	    Level_metadata_live_plan_summary_valid
	        ? &Level_metadata_live_plan_summary
	        : NULL,
	    Level_metadata_live_snapshot_valid ? &Level_metadata_live_snapshot : NULL,
	    Level_metadata_route_readiness,
	    Level_metadata_live_route_target_seg,
	    &decision);

	if (valid)
		decision.certificate = Level_metadata_live_certificate;
	if (valid != Level_metadata_published_route_decision_valid ||
	    (valid && !guidebot_route_decision_guidance_equal(
	                  &decision, &Level_metadata_published_route_decision)))
		Level_metadata_route_revision++;
	Level_metadata_published_route_decision = decision;
	Level_metadata_published_route_decision_valid = valid;
}

static int level_metadata_read_bytes(
    PHYSFS_file *file, unsigned char *buffer, PHYSFS_uint64 count)
{
	return PHYSFS_readBytes(file, buffer, count) == (PHYSFS_sint64) count;
}

static int level_metadata_skip_bytes(PHYSFS_file *file, PHYSFS_uint64 count)
{
	const PHYSFS_sint64 pos = PHYSFS_tell(file);

	return pos >= 0 && PHYSFS_seek(file, (PHYSFS_uint64) pos + count);
}

static int level_metadata_read_le16(PHYSFS_file *file, int *value)
{
	unsigned char bytes[2];

	if (!level_metadata_read_bytes(file, bytes, sizeof(bytes)))
		return 0;
	*value = bytes[0] | (bytes[1] << 8);
	return 1;
}

static int level_metadata_read_le32(PHYSFS_file *file, int *value)
{
	unsigned char bytes[4];

	if (!level_metadata_read_bytes(file, bytes, sizeof(bytes)))
		return 0;
	*value = bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) |
	         (bytes[3] << 24);
	return 1;
}

static void level_metadata_read_raw_level_name(
    const char *level_file, char name[256])
{
	const int compatible_version = 22;
	const int plvl_signature = 0x504c564c;
	PHYSFS_file *file;
	int first_signature;
	int wrapper_version;
	int minedata_offset;
	int gamedata_offset;
	int signature;
	int version;
	int length = 0;
	int newline_terminated;

	name[0] = '\0';
	if (!level_file || !level_file[0] || !(file = PHYSFS_openRead(level_file)))
		return;
	if (!level_metadata_read_le32(file, &first_signature))
		goto done;
	if (first_signature == plvl_signature) {
		if (!level_metadata_read_le32(file, &wrapper_version) ||
		    !level_metadata_read_le32(file, &minedata_offset) ||
		    !level_metadata_read_le32(file, &gamedata_offset) ||
		    !PHYSFS_seek(file, (PHYSFS_uint64) gamedata_offset))
			goto done;
	} else if (!PHYSFS_seek(file, 0))
		goto done;
	if (!level_metadata_read_le16(file, &signature) || signature != 0x6705 ||
	    !level_metadata_read_le16(file, &version) ||
	    version < compatible_version || !level_metadata_skip_bytes(file, 115))
		goto done;
#ifdef DXX_BUILD_DESCENT_II
	if (version >= 29 && !level_metadata_skip_bytes(file, 24))
		goto done;
#endif
	if (version < 14)
		goto done;
	newline_terminated = version >= 31;
	while (length < 255) {
		const int c = PHYSFSX_fgetc(file);
		if (c == EOF || c == 0 ||
		    (newline_terminated && (c == '\n' || c == '\r')))
			break;
		name[length++] = (char) c;
	}
	name[length] = '\0';
done:
	PHYSFS_close(file);
}

static int level_metadata_level_name_is_usable(const char *name)
{
	int saw_text = 0;
	const unsigned char *p;

	if (!name)
		return 0;
	for (p = (const unsigned char *) name; *p; ++p) {
		if (*p < 32 || *p >= 127)
			return 0;
		if (*p != ' ')
			saw_text = 1;
	}
	return saw_text;
}

void level_metadata_choose_level_display_name(
    const char *level_file, const char *current_level_name,
    char *display_name, int display_name_capacity)
{
	char raw_name[256];
	const char *selected;
	const char *stem;
	const char *slash;
	char file_stem[256];
	char *dot;
	int raw_usable;
	int current_usable;

	if (!display_name || display_name_capacity <= 0)
		return;
	level_metadata_read_raw_level_name(level_file, raw_name);
	raw_usable = level_metadata_level_name_is_usable(raw_name);
	current_usable = level_metadata_level_name_is_usable(current_level_name);
	if (raw_usable &&
	    (!current_usable || strlen(raw_name) > strlen(current_level_name)))
		selected = raw_name;
	else if (current_usable)
		selected = current_level_name;
	else if (raw_usable)
		selected = raw_name;
	else {
		stem = level_file ? level_file : "";
		slash = strrchr(stem, '/');
		if (!slash || (strrchr(stem, '\\') && strrchr(stem, '\\') > slash))
			slash = strrchr(stem, '\\');
		if (slash)
			stem = slash + 1;
		snprintf(file_stem, sizeof(file_stem), "%s", stem);
		dot = strrchr(file_stem, '.');
		if (dot)
			*dot = '\0';
		selected = file_stem;
	}
	snprintf(display_name, (size_t) display_name_capacity, "%s", selected);
}

static void level_metadata_apply_planned_route(
    level_metadata_state *destination,
    const level_metadata_state *route)
{
	destination->travel_distance = route->travel_distance;
	destination->travel_time_seconds = route->travel_time_seconds;
	destination->route_status = route->route_status;
	snprintf(destination->route_problem, sizeof(destination->route_problem), "%s", route->route_problem);
	snprintf(destination->route_note, sizeof(destination->route_note), "%s", route->route_note);
	destination->route_required_key_mask = route->route_required_key_mask;
	destination->route_completing_key_mask_set =
	    route->route_completing_key_mask_set;
	destination->unnecessary_key_mask = route->unnecessary_key_mask;
	destination->launch = route->launch;
	destination->route_step_count = route->route_step_count;
	memset(destination->route_steps, 0, sizeof(destination->route_steps));

	memcpy(destination->route_steps, route->route_steps,
	       sizeof(destination->route_steps[0]) * route->route_step_count);
#ifdef DXX_BUILD_DESCENT_II
	if (destination == &Level_metadata_canonical_state) {
		Level_metadata_canonical_reactor = 0;
		Level_metadata_canonical_boss = 0;
		for (int i = 1; i < route->route_step_count && i < LEVEL_METADATA_MAX_ROUTE_STEPS; ++i) {
			if (!Level_metadata_canonical_reactor && route->route_steps[i].kind == LEVEL_METADATA_ROUTE_REACTOR)
				Level_metadata_canonical_reactor = i;
			if (route->route_steps[i].kind == LEVEL_METADATA_ROUTE_BOSS &&
			    route->route_steps[i].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS)
				Level_metadata_canonical_boss = Level_metadata_canonical_boss ? -1 : i;
		}
	}
#endif
#ifdef DXX_XL_RUNTIME
	if (destination == &Level_metadata_canonical_state)
		xl_route_remember_timed_transport(route);
#endif
}

typedef struct level_metadata_game_context {
	int start_objnum;
	unsigned int fvi_count_before_recovery;
	int budget_exhausted_before_recovery;
} level_metadata_game_context;

static level_metadata_game_context Level_metadata_game_context;
static level_metadata_scan_view Level_metadata_scan_view;
static int Level_metadata_scan_view_initialized;
static level_metadata_progress_callback Level_metadata_progress_callback;
static void *Level_metadata_progress_user;
static level_metadata_cancel_callback Level_metadata_cancel_callback;
static void *Level_metadata_cancel_user;

void level_metadata_set_progress_callback(
    level_metadata_progress_callback callback, void *user)
{
	Level_metadata_progress_callback = callback;
	Level_metadata_progress_user = callback ? user : NULL;
}

void level_metadata_set_cancel_callback(
    level_metadata_cancel_callback callback, void *user)
{
	Level_metadata_cancel_callback = callback;
	Level_metadata_cancel_user = callback ? user : NULL;
}

static void level_metadata_report_progress(
    const char *stage, int completed, int total)
{
	if (Level_metadata_progress_callback)
		Level_metadata_progress_callback(
		    Level_metadata_progress_user, stage, completed, total);
}

#define LEVEL_METADATA_VISIBILITY_CACHE_INITIAL_CAPACITY 4096
#define LEVEL_METADATA_VISIBILITY_CACHE_MAX_CAPACITY     262144
#define LEVEL_METADATA_OCCUPIABILITY_CACHE_CAPACITY      65536
#define LEVEL_METADATA_FVI_CONFIRM_SPAN                  (64 * F1_0)
#define LEVEL_METADATA_ANALYSIS_FVI_LIMIT                1000000U

static unsigned int Level_metadata_analysis_fvi_count;
static unsigned int Level_metadata_analysis_fvi_limit =
    LEVEL_METADATA_ANALYSIS_FVI_LIMIT;
static int Level_metadata_persistent_cache_enabled = 1;
static int Level_metadata_analysis_budget_exhausted;
static int Level_metadata_analysis_cancelled;

static void level_metadata_analysis_budget_reset(void)
{
	Level_metadata_analysis_fvi_count = 0;
	Level_metadata_analysis_budget_exhausted = 0;
	Level_metadata_analysis_cancelled = 0;
}

static int level_metadata_route_recovery_collision_budget(void *user, int begin)
{
	level_metadata_game_context *context = (level_metadata_game_context *) user;
	if (begin) {
		/* Explicit diagnostic limits and cancellation still apply to the analysis */
		if (Level_metadata_analysis_fvi_limit != LEVEL_METADATA_ANALYSIS_FVI_LIMIT ||
		    Level_metadata_analysis_cancelled)
			return 0;
		context->fvi_count_before_recovery = Level_metadata_analysis_fvi_count;
		context->budget_exhausted_before_recovery = Level_metadata_analysis_budget_exhausted;
		level_metadata_analysis_budget_reset();
		return 1;
	}
	const int completed = !Level_metadata_analysis_budget_exhausted && !Level_metadata_analysis_cancelled;
	Level_metadata_analysis_fvi_count = context->fvi_count_before_recovery;
	Level_metadata_analysis_budget_exhausted = context->budget_exhausted_before_recovery;
	return completed;
}

static int level_metadata_analysis_consume_fvi(void)
{
	if (Level_metadata_cancel_callback &&
	    Level_metadata_cancel_callback(Level_metadata_cancel_user)) {
		Level_metadata_analysis_cancelled = 1;
		return 0;
	}
	if (Level_metadata_analysis_fvi_count >=
	    Level_metadata_analysis_fvi_limit) {
		Level_metadata_analysis_budget_exhausted = 1;
		return 0;
	}
	Level_metadata_analysis_fvi_count++;
	return 1;
}

void level_metadata_set_analysis_fvi_limit(unsigned int limit)
{
	Level_metadata_analysis_fvi_limit =
	    limit ? limit : LEVEL_METADATA_ANALYSIS_FVI_LIMIT;
}

unsigned int level_metadata_get_analysis_fvi_count(void)
{
	return Level_metadata_analysis_fvi_count;
}

void level_metadata_set_persistent_cache_enabled(int enabled)
{
	Level_metadata_persistent_cache_enabled = enabled != 0;
}

void level_metadata_set_defer_guidebot_accessibility(int defer)
{
	Level_metadata_defer_guidebot_accessibility = defer != 0;
}

static fix Level_metadata_switch_projectile_radius_override;

int level_metadata_get_weapon_projectile_radius(int weapon_id)
{
	if (weapon_id < 0 || weapon_id >= N_weapon_types)
		return 0;
	const weapon_info *weapon = &Weapon_info[weapon_id];

	if (weapon->render_type == WEAPON_RENDER_BLOB ||
	    weapon->render_type == WEAPON_RENDER_VCLIP)
		return weapon->blob_size;
	if (weapon->render_type == WEAPON_RENDER_POLYMODEL &&
	    weapon->model_num >= 0 && weapon->model_num < N_polygon_models &&
	    weapon->po_len_to_width_ratio > 0)
		return fixdiv(Polygon_models[weapon->model_num].rad,
		              weapon->po_len_to_width_ratio);
	if (weapon->render_type == WEAPON_RENDER_NONE)
		return F1_0;
	return 0;
}

int level_metadata_get_switch_projectile_radius(void)
{
	return level_metadata_get_weapon_projectile_radius(LASER_ID_L1);
}

void level_metadata_set_switch_projectile_radius_override(int radius)
{
	Level_metadata_switch_projectile_radius_override = radius;
}

static fix level_metadata_switch_projectile_radius(void)
{
	return Level_metadata_switch_projectile_radius_override > 0
	           ? Level_metadata_switch_projectile_radius_override
	           : level_metadata_get_switch_projectile_radius();
}

enum level_metadata_visibility_target_kind {
	LEVEL_METADATA_VISIBILITY_TARGET_WALL = 1,
	LEVEL_METADATA_VISIBILITY_TARGET_POSITION = 2,
	LEVEL_METADATA_VISIBILITY_TARGET_WALL_STRICT = 3,
	LEVEL_METADATA_VISIBILITY_POSITION_OCCUPIABLE = 4,
	LEVEL_METADATA_VISIBILITY_TARGET_WALL_POTENTIAL = 5,
	LEVEL_METADATA_VISIBILITY_TARGET_WALL_CONDITIONAL = 6,
	LEVEL_METADATA_VISIBILITY_DOOR_AIM_REJECTED = 7,
	LEVEL_METADATA_VISIBILITY_TARGET_WALL_CONDITIONAL_COUNTDOWN = 8,
	LEVEL_METADATA_VISIBILITY_TARGET_WALL_LINKED_DOOR = 9,
	LEVEL_METADATA_VISIBILITY_TARGET_WALL_LINKED_DOOR_COUNTDOWN = 10
};

#define LEVEL_METADATA_SWITCH_SHOT_MODEL_VERSION 3

typedef struct level_metadata_visibility_key {
	int kind;
	int from_seg;
	int from_pos[3];
	int target_id;
	int target_pos[3];
	int clearance_radius;
} level_metadata_visibility_key;

typedef struct level_metadata_visibility_entry {
	unsigned long long hash;
	level_metadata_visibility_key key;
	unsigned char used;
	unsigned char result;
} level_metadata_visibility_entry;

#define LEVEL_METADATA_VISIBILITY_CHUNK_MAGIC 0x56495343u
#define LEVEL_METADATA_VISIBILITY_CHUNK_SIZE  256

typedef struct level_metadata_visibility_chunk {
	unsigned int magic;
	unsigned int checksum;
	route_analysis_cache_key key;
	unsigned int sequence;
	unsigned int count;
	level_metadata_visibility_entry entries[LEVEL_METADATA_VISIBILITY_CHUNK_SIZE];
} level_metadata_visibility_chunk;

static level_metadata_visibility_entry *Level_metadata_visibility_entries;
static level_metadata_visibility_entry *Level_metadata_occupiability_entries;
static int Level_metadata_visibility_count;
static level_metadata_visibility_cache_summary Level_metadata_visibility_summary;
static route_analysis_cache_key Level_metadata_visibility_checkpoint_key;
static int Level_metadata_visibility_checkpoint_key_valid;
static int Level_metadata_visibility_checkpoint_loading;
static unsigned int Level_metadata_visibility_checkpoint_sequence;
static level_metadata_visibility_chunk Level_metadata_visibility_pending_chunk;

static unsigned long long level_metadata_visibility_allocated_bytes(
    int visibility_capacity,
    int occupiability_allocated)
{
	unsigned long long entries = visibility_capacity > 0
	                                 ? (unsigned int) visibility_capacity
	                                 : 0;

	if (occupiability_allocated)
		entries += LEVEL_METADATA_OCCUPIABILITY_CACHE_CAPACITY;
	return entries * sizeof(level_metadata_visibility_entry);
}

static void level_metadata_visibility_note_memory(
    unsigned long long temporary_peak_bytes)
{
	Level_metadata_visibility_summary.allocated_bytes =
	    level_metadata_visibility_allocated_bytes(
	        Level_metadata_visibility_summary.capacity,
	        Level_metadata_occupiability_entries != NULL);
	if (temporary_peak_bytes <
	    Level_metadata_visibility_summary.allocated_bytes)
		temporary_peak_bytes =
		    Level_metadata_visibility_summary.allocated_bytes;
	if (temporary_peak_bytes >
	    Level_metadata_visibility_summary.peak_allocated_bytes)
		Level_metadata_visibility_summary.peak_allocated_bytes =
		    temporary_peak_bytes;
}

#ifdef __ANDROID__
static void level_metadata_record_live_reuse_timing(
    unsigned long long elapsed_us)
{
	unsigned int index =
	    Level_metadata_analysis_cache_summary.live_reuse_sample_next;

	if (index >= ROUTE_ANALYSIS_TIMING_SAMPLE_CAPACITY)
		index = 0;
	Level_metadata_analysis_cache_summary.live_reuse_samples[index] =
	    elapsed_us;
	Level_metadata_analysis_cache_summary.live_reuse_sample_next =
	    (index + 1) % ROUTE_ANALYSIS_TIMING_SAMPLE_CAPACITY;
	if (Level_metadata_analysis_cache_summary.live_reuse_sample_count <
	    ROUTE_ANALYSIS_TIMING_SAMPLE_CAPACITY)
		Level_metadata_analysis_cache_summary.live_reuse_sample_count++;
}
#endif

static void level_metadata_visibility_checkpoint_store(
    const level_metadata_visibility_entry *entry);

typedef struct level_metadata_wall_shot_diagnostics {
	unsigned int requests;
	unsigned int cache_accepts;
	unsigned int cache_rejects;
	unsigned int invalid_inputs;
	unsigned int unoccupiable_poses;
	unsigned int target_wall_hits;
	unsigned int transparent_connected;
	unsigned int transparent_disconnected;
	unsigned int blocked_by_other_wall;
	unsigned int bad_start_points;
	unsigned int other_fates;
} level_metadata_wall_shot_diagnostics;

static level_metadata_wall_shot_diagnostics Level_metadata_wall_shot_diagnostics;

static void level_metadata_trace_wall_shot_diagnostics(void)
{
	if (!getenv("DXX_SECRET_AREA_DUMP_TRACE"))
		return;
	fprintf(stderr,
	        "SECRET-AREA-DUMP TRACE wall_shots requests=%u cache_accepts=%u "
	        "cache_rejects=%u invalid=%u unoccupiable=%u target_hits=%u "
	        "transparent_connected=%u transparent_disconnected=%u "
	        "blocked_other_wall=%u bad_start=%u other=%u\n",
	        Level_metadata_wall_shot_diagnostics.requests,
	        Level_metadata_wall_shot_diagnostics.cache_accepts,
	        Level_metadata_wall_shot_diagnostics.cache_rejects,
	        Level_metadata_wall_shot_diagnostics.invalid_inputs,
	        Level_metadata_wall_shot_diagnostics.unoccupiable_poses,
	        Level_metadata_wall_shot_diagnostics.target_wall_hits,
	        Level_metadata_wall_shot_diagnostics.transparent_connected,
	        Level_metadata_wall_shot_diagnostics.transparent_disconnected,
	        Level_metadata_wall_shot_diagnostics.blocked_by_other_wall,
	        Level_metadata_wall_shot_diagnostics.bad_start_points,
	        Level_metadata_wall_shot_diagnostics.other_fates);
	fflush(stderr);
}

static unsigned long long level_metadata_visibility_hash_int(
    unsigned long long hash,
    int value)
{
	hash ^= (unsigned int) value;
	return hash * 1099511628211ULL;
}

static unsigned long long level_metadata_visibility_hash_key(
    const level_metadata_visibility_key *key)
{
	unsigned long long hash = 14695981039346656037ULL;
	int coordinate;

	hash = level_metadata_visibility_hash_int(hash, key->kind);
	hash = level_metadata_visibility_hash_int(hash, key->from_seg);
	for (coordinate = 0; coordinate < 3; ++coordinate)
		hash = level_metadata_visibility_hash_int(hash, key->from_pos[coordinate]);
	hash = level_metadata_visibility_hash_int(hash, key->target_id);
	for (coordinate = 0; coordinate < 3; ++coordinate)
		hash = level_metadata_visibility_hash_int(hash, key->target_pos[coordinate]);
	hash = level_metadata_visibility_hash_int(hash, key->clearance_radius);
	return hash ? hash : 1;
}

static int level_metadata_visibility_key_equal(
    const level_metadata_visibility_key *left,
    const level_metadata_visibility_key *right)
{
	return memcmp(left, right, sizeof(*left)) == 0;
}

static int level_metadata_visibility_cache_resize(int capacity)
{
	level_metadata_visibility_entry *previous = Level_metadata_visibility_entries;
	int previous_capacity = Level_metadata_visibility_summary.capacity;
	level_metadata_visibility_entry *entries;
	unsigned long long temporary_peak_bytes;
	int index;

	if (capacity > LEVEL_METADATA_VISIBILITY_CACHE_MAX_CAPACITY)
		return 0;
	entries = (level_metadata_visibility_entry *) calloc(
	    (size_t) capacity, sizeof(*entries));
	if (!entries)
		return 0;
	temporary_peak_bytes = level_metadata_visibility_allocated_bytes(
	    previous_capacity + capacity,
	    Level_metadata_occupiability_entries != NULL);
	Level_metadata_visibility_entries = entries;
	Level_metadata_visibility_summary.capacity = capacity;
	Level_metadata_visibility_count = 0;
	for (index = 0; index < previous_capacity; ++index) {
		int slot;
		if (!previous[index].used)
			continue;
		slot = (int) (previous[index].hash & (unsigned long long) (capacity - 1));
		while (entries[slot].used)
			slot = (slot + 1) & (capacity - 1);
		entries[slot] = previous[index];
		Level_metadata_visibility_count++;
	}
	free(previous);
	Level_metadata_visibility_summary.entries =
	    Level_metadata_visibility_count;
	level_metadata_visibility_note_memory(temporary_peak_bytes);
	return 1;
}

static int level_metadata_visibility_cache_lookup(
    const level_metadata_visibility_key *key,
    int *result)
{
	unsigned long long hash;
	int capacity = Level_metadata_visibility_summary.capacity;
	int slot;
	int probe;

	if (!Level_metadata_visibility_entries || capacity <= 0)
		return 0;
	hash = level_metadata_visibility_hash_key(key);
	slot = (int) (hash & (unsigned long long) (capacity - 1));
	for (probe = 0; probe < capacity; ++probe) {
		const level_metadata_visibility_entry *entry =
		    &Level_metadata_visibility_entries[slot];
		if (!entry->used)
			return 0;
		if (entry->hash == hash &&
		    level_metadata_visibility_key_equal(&entry->key, key)) {
			*result = entry->result != 0;
			Level_metadata_visibility_summary.hits++;
			return 1;
		}
		slot = (slot + 1) & (capacity - 1);
	}
	return 0;
}

static void level_metadata_visibility_cache_store(
    const level_metadata_visibility_key *key,
    int result)
{
	unsigned long long hash;
	int capacity = Level_metadata_visibility_summary.capacity;
	int slot;
	int probe;

	if (capacity <= 0) {
		if (!level_metadata_visibility_cache_resize(
		        LEVEL_METADATA_VISIBILITY_CACHE_INITIAL_CAPACITY)) {
			Level_metadata_visibility_summary.bypasses++;
			return;
		}
		capacity = Level_metadata_visibility_summary.capacity;
	} else if ((Level_metadata_visibility_count + 1) * 10 > capacity * 7) {
		/* A full open-addressed table turns every absent lookup into a scan of
		 * the entire memory bound. Stop admitting entries before that cliff. */
		if (capacity >= LEVEL_METADATA_VISIBILITY_CACHE_MAX_CAPACITY ||
		    !level_metadata_visibility_cache_resize(capacity * 2)) {
			Level_metadata_visibility_summary.bypasses++;
			return;
		}
		capacity = Level_metadata_visibility_summary.capacity;
	}
	hash = level_metadata_visibility_hash_key(key);
	slot = (int) (hash & (unsigned long long) (capacity - 1));
	for (probe = 0; probe < capacity; ++probe) {
		level_metadata_visibility_entry *entry =
		    &Level_metadata_visibility_entries[slot];
		if (!entry->used) {
			entry->used = 1;
			entry->hash = hash;
			entry->key = *key;
			entry->result = result != 0;
			Level_metadata_visibility_count++;
			Level_metadata_visibility_summary.entries =
			    Level_metadata_visibility_count;
			level_metadata_visibility_checkpoint_store(entry);
			return;
		}
		if (entry->hash == hash &&
		    level_metadata_visibility_key_equal(&entry->key, key)) {
			entry->result = result != 0;
			return;
		}
		slot = (slot + 1) & (capacity - 1);
	}
	Level_metadata_visibility_summary.bypasses++;
}

static unsigned long long level_metadata_visibility_world_hash(void)
{
	unsigned long long hash = 1469598103934665603ULL;
	int segment;
	int side;
	int vertex;

	hash = level_metadata_visibility_hash_int(hash, Current_level_num);
	hash = level_metadata_visibility_hash_int(hash, Num_segments);
	hash = level_metadata_visibility_hash_int(hash, Num_vertices);
	hash = level_metadata_visibility_hash_int(hash, Num_walls);
	for (vertex = 0; vertex < Num_vertices; ++vertex) {
		hash = level_metadata_visibility_hash_int(hash, Vertices[vertex].x);
		hash = level_metadata_visibility_hash_int(hash, Vertices[vertex].y);
		hash = level_metadata_visibility_hash_int(hash, Vertices[vertex].z);
	}
	for (segment = 0; segment < Num_segments; ++segment) {
		for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			hash = level_metadata_visibility_hash_int(
			    hash, Segments[segment].children[side]);
			hash = level_metadata_visibility_hash_int(
			    hash, Segments[segment].sides[side].wall_num);
			hash = level_metadata_visibility_hash_int(
			    hash, Segments[segment].sides[side].tmap_num);
			hash = level_metadata_visibility_hash_int(
			    hash, Segments[segment].sides[side].tmap_num2);
			hash = level_metadata_visibility_hash_int(
			    hash, WALL_IS_DOORWAY(&Segments[segment], side));
		}
	}
	return hash ? hash : 1;
}

static void level_metadata_visibility_cache_sync(void)
{
	unsigned long long world_hash =
	    level_metadata_visibility_world_hash();
	int capacity = Level_metadata_visibility_summary.capacity;
	int resets = Level_metadata_visibility_summary.resets;
	unsigned long long allocated_bytes =
	    Level_metadata_visibility_summary.allocated_bytes;
	unsigned long long peak_allocated_bytes =
	    Level_metadata_visibility_summary.peak_allocated_bytes;

	if (Level_metadata_visibility_summary.world_hash == world_hash &&
	    Level_metadata_visibility_summary.resets != 0)
		return;
	if (Level_metadata_visibility_entries)
		memset(
		    Level_metadata_visibility_entries, 0,
		    (size_t) Level_metadata_visibility_summary.capacity *
		        sizeof(*Level_metadata_visibility_entries));
	memset(
	    &Level_metadata_visibility_summary, 0,
	    sizeof(Level_metadata_visibility_summary));
	Level_metadata_visibility_summary.world_hash = world_hash;
	Level_metadata_visibility_summary.capacity = capacity;
	Level_metadata_visibility_summary.resets = resets + 1;
	Level_metadata_visibility_summary.allocated_bytes = allocated_bytes;
	Level_metadata_visibility_summary.peak_allocated_bytes =
	    peak_allocated_bytes;
	Level_metadata_visibility_count = 0;
	if (Level_metadata_occupiability_entries)
		memset(
		    Level_metadata_occupiability_entries, 0,
		    LEVEL_METADATA_OCCUPIABILITY_CACHE_CAPACITY *
		        sizeof(*Level_metadata_occupiability_entries));
	Level_metadata_visibility_checkpoint_key_valid = 0;
	Level_metadata_visibility_checkpoint_sequence = 0;
	memset(
	    &Level_metadata_visibility_pending_chunk, 0,
	    sizeof(Level_metadata_visibility_pending_chunk));
}

static unsigned int level_metadata_next_generation(unsigned int current)
{
	current++;
	return current ? current : 1;
}

static void level_metadata_seed_snapshot_generations(
    route_snapshot_summary *snapshot)
{
	snapshot->topology_generation = 1;
	snapshot->start_generation = 1;
	snapshot->progression_generation = 1;
	snapshot->navigation_generation = 1;
	snapshot->trigger_generation = 1;
	snapshot->object_generation = 1;
	snapshot->automap_generation = 1;
	snapshot->actor_generation = 1;
}

static void level_metadata_advance_snapshot_generations(
    route_snapshot_summary *snapshot,
    const route_snapshot_summary *previous)
{
	snapshot->topology_generation = previous->topology_generation;
	snapshot->start_generation = previous->start_generation;
	snapshot->progression_generation = previous->progression_generation;
	snapshot->navigation_generation = previous->navigation_generation;
	snapshot->trigger_generation = previous->trigger_generation;
	snapshot->object_generation = previous->object_generation;
	snapshot->automap_generation = previous->automap_generation;
	snapshot->actor_generation = previous->actor_generation;
	if (snapshot->topology_hash != previous->topology_hash)
		snapshot->topology_generation = level_metadata_next_generation(snapshot->topology_generation);
	if (snapshot->start_hash != previous->start_hash)
		snapshot->start_generation = level_metadata_next_generation(snapshot->start_generation);
	if (snapshot->progression_hash != previous->progression_hash)
		snapshot->progression_generation = level_metadata_next_generation(snapshot->progression_generation);
	if (snapshot->navigation_hash != previous->navigation_hash)
		snapshot->navigation_generation = level_metadata_next_generation(snapshot->navigation_generation);
	if (snapshot->trigger_hash != previous->trigger_hash)
		snapshot->trigger_generation = level_metadata_next_generation(snapshot->trigger_generation);
	if (snapshot->object_hash != previous->object_hash)
		snapshot->object_generation = level_metadata_next_generation(snapshot->object_generation);
	if (snapshot->automap_hash != previous->automap_hash)
		snapshot->automap_generation = level_metadata_next_generation(snapshot->automap_generation);
	if (snapshot->actor_hash != previous->actor_hash)
		snapshot->actor_generation = level_metadata_next_generation(snapshot->actor_generation);
}

typedef struct level_metadata_opener_entry {
	short source_wall;
	short next;
} level_metadata_opener_entry;

#define LEVEL_METADATA_MAX_OPENER_ENTRIES            (MAX_WALLS * MAX_WALLS_PER_LINK)
#define LEVEL_METADATA_MIN_NARROW_COMPONENT_SEGMENTS 3

static vms_vector Level_metadata_segment_centers[LEVEL_METADATA_MAX_SEGMENTS];
static unsigned char Level_metadata_no_hull_position[LEVEL_METADATA_MAX_SEGMENTS];
static int Level_metadata_segment_clearance[LEVEL_METADATA_MAX_SEGMENTS];
static int Level_metadata_side_clearance[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];
static int Level_metadata_clearance_radius;
static unsigned char Level_metadata_narrow_portal[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];
static short Level_metadata_opener_first[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];
static level_metadata_opener_entry Level_metadata_opener_entries[LEVEL_METADATA_MAX_OPENER_ENTRIES];
static int Level_metadata_opener_entry_count;
static int Level_metadata_topology_num_segments;
static int Level_metadata_topology_num_walls;
static int Level_metadata_topology_num_triggers;
static int Level_metadata_topology_valid;
static int Level_metadata_opener_index_valid;

static void secret_area_trace(const char *stage)
{
	if (getenv("DXX_SECRET_AREA_DUMP_TRACE")) {
#ifdef DXX_BUILD_DESCENT_II
		fprintf(stderr, "SECRET-AREA-DUMP TRACE d2_secret_area_%s\n", stage);
#else
		fprintf(stderr, "SECRET-AREA-DUMP TRACE d1_secret_area_%s\n", stage);
#endif
		fflush(stderr);
	}
}

static int secret_area_segment_child(void *user, int seg, int side)
{
	(void) user;
	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return -1;
	return Segments[seg].children[side];
}

static int secret_area_segment_is_explored(void *user, int seg)
{
	(void) user;
#ifdef __ANDROID__
	/* Preview reveals geometry and key icons without completing door objectives */
	if (android_level_preview_request_path())
		return 0;
#endif
	return seg >= 0 && seg < Num_segments && Automap_visited[seg] != 0;
}

static int secret_area_reverse_side(void *user, int seg, int child)
{
	(void) user;
	if (seg < 0 || seg >= Num_segments || child < 0 || child >= Num_segments)
		return -1;
	return find_connect_side(&Segments[seg], &Segments[child]);
}

static int secret_area_safe_wall_count(void)
{
	return Num_walls < MAX_WALLS ? Num_walls : MAX_WALLS;
}

static int secret_area_wall_index_valid(int wall_num)
{
	return wall_num >= 0 && wall_num < secret_area_safe_wall_count();
}

static int secret_area_bounded_trigger_link_count(int trigger_num)
{
	int count;

	if (trigger_num < 0 || trigger_num >= Num_triggers)
		return 0;
	count = Triggers[trigger_num].num_links;
	if (count < 0)
		return 0;
	return count < MAX_WALLS_PER_LINK ? count : MAX_WALLS_PER_LINK;
}

static int secret_area_side_is_flyable(void *user, int seg, int side)
{
	int wall_num;

	(void) user;
	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	wall_num = Segments[seg].sides[side].wall_num;
	if (wall_num >= 0 && !secret_area_wall_index_valid(wall_num))
		return Segments[seg].children[side] >= 0;
	return (WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG) != 0;
}

static int secret_area_player_radius(void);

static int secret_area_geometry_portal_passable(void *user, int seg, int side)
{
	(void) user;
	return seg >= 0 && seg < Num_segments && side >= 0 &&
	       side < MAX_SIDES_PER_SEGMENT && Segments[seg].children[side] >= 0;
}

/* These tests require a specific cell. A point outside it cannot become a
 * valid endpoint by finding it in a neighbor or scanning the whole mine. */
static int secret_area_point_in_segment(const vms_vector *point, int seg)
{
	return get_seg_masks(point, seg, 0, __FILE__, __LINE__).centermask == 0;
}

static int secret_area_segment_transit_passable(
    void *user, int seg, int entry_side, int exit_side)
{
	fvi_info hit_data;
	fvi_query query;
	vms_vector entry;
	vms_vector entry_offset;
	vms_vector exit;
	vms_vector exit_offset;
	int entry_seg;
	int exit_seg;
	int radius;

	(void) user;
	if (seg < 0 || seg >= Num_segments || entry_side < 0 ||
	    entry_side >= MAX_SIDES_PER_SEGMENT || exit_side < 0 ||
	    exit_side >= MAX_SIDES_PER_SEGMENT || entry_side == exit_side)
		return 0;
	entry_seg = Segments[seg].children[entry_side];
	exit_seg = Segments[seg].children[exit_side];
	if (entry_seg < 0 || entry_seg >= Num_segments || exit_seg < 0 ||
	    exit_seg >= Num_segments)
		return 0;
	radius = Level_metadata_clearance_radius;
	if (radius <= 0)
		return 0;
	compute_center_point_on_side(&entry, &Segments[seg], entry_side);
	compute_center_point_on_side(&exit, &Segments[seg], exit_side);
	vm_vec_sub(
	    &entry_offset, &entry, &Level_metadata_segment_centers[entry_seg]);
	vm_vec_sub(
	    &exit_offset, &exit, &Level_metadata_segment_centers[exit_seg]);
	entry_offset.x /= 16;
	entry_offset.y /= 16;
	entry_offset.z /= 16;
	exit_offset.x /= 16;
	exit_offset.y /= 16;
	exit_offset.z /= 16;
	vm_vec_add2(&entry, &entry_offset);
	vm_vec_add2(&exit, &exit_offset);
	if (!secret_area_point_in_segment(&entry, seg) || !secret_area_point_in_segment(&exit, seg))
		return 0;
	memset(&query, 0, sizeof(query));
	memset(&hit_data, 0, sizeof(hit_data));
	query.p0 = &entry;
	query.p1 = &exit;
	query.startseg = seg;
	query.rad = radius;
	query.thisobjnum = -1;
	query.flags = FQ_PASSABLE_WALL_CALLBACK;
	query.wall_is_passable = secret_area_geometry_portal_passable;
	return find_vector_intersection(&query, &hit_data) == HIT_NONE;
}

/* Two skewed cells around a solid corner can admit a bent flight while both
 * cell centers intersect the wall. Record a directed transit only when the
 * same ship fits the entire path between clear centers on either side. */
static unsigned char Level_metadata_bent_transits[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];

enum { SECRET_AREA_PORTAL_SUBDIVISIONS = 16,
	   SECRET_AREA_PORTAL_SAMPLES = 225 };

typedef struct secret_area_anchor {
	int seg;
	vms_vector pos;
} secret_area_anchor;

static vms_vector secret_area_interpolate(vms_vector a, vms_vector b, fix fraction)
{
	vms_vector offset;
	vm_vec_sub(&offset, &b, &a);
	vm_vec_scale_add2(&a, &offset, fraction);
	return a;
}

static int secret_area_anchor_fits(secret_area_anchor point, int radius)
{
	object probe = { 0 };
	probe.pos = point.pos;
	probe.segnum = point.seg;
	probe.size = radius;
	return secret_area_point_in_segment(&probe.pos, point.seg) && !route_object_intersects_blocking_wall(&probe);
}

static int secret_area_confined_leg(secret_area_anchor from, secret_area_anchor to, int radius)
{
	fvi_query ray = { 0 };
	fvi_info hit = { 0 };
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	ray.p0 = &from.pos;
	ray.p1 = &to.pos;
	ray.startseg = from.seg;
	ray.rad = radius;
	ray.thisobjnum = -1;
	ray.flags = FQ_GET_SEGLIST;
	if (find_vector_intersection(&ray, &hit) != HIT_NONE || hit.hit_seg != to.seg)
		return 0;
	for (int i = 0; i < hit.n_segs; ++i)
		if (hit.seglist[i] != from.seg && hit.seglist[i] != to.seg)
			return 0;
	const int spacing = radius / 10;
	const int count = 1 + vm_vec_dist_quick(&from.pos, &to.pos) / spacing;
	secret_area_anchor point = from;
	for (int i = 1; i < count; ++i) {
		point.pos = secret_area_interpolate(from.pos, to.pos, (fix) ((int64_t) i * F1_0 / count));
		point.seg = find_point_seg(&point.pos, point.seg);
		if ((point.seg != from.seg && point.seg != to.seg) || !secret_area_anchor_fits(point, radius))
			return 0;
	}
	return 1;
}

typedef struct secret_area_portal {
	int from, to;
	int vertices[4];
} secret_area_portal;

static int secret_area_read_portal(int from, int side, int bare, secret_area_portal *portal)
{
	const int to = Segments[from].children[side];
	if (to < 0 || to >= Num_segments || to >= LEVEL_METADATA_MAX_SEGMENTS)
		return 0;
	const int back = find_connect_side(&Segments[from], &Segments[to]);
	if (back < 0)
		return 0;
	if (bare ? Segments[from].sides[side].wall_num >= 0 || Segments[to].sides[back].wall_num >= 0 : !secret_area_side_is_flyable(NULL, from, side) || !secret_area_side_is_flyable(NULL, to, back))
		return 0;
#ifdef DXX_BUILD_DESCENT_II
	if (get_side_verts(portal->vertices, from, side) != 4)
		return 0;
#else
	get_side_verts(portal->vertices, from, side);
#endif
	portal->from = from;
	portal->to = to;
	return 1;
}

static int secret_area_read_open_portal(int from, int side, secret_area_portal *portal)
{
	return secret_area_read_portal(from, side, 1, portal);
}

static int secret_area_sample_crossing(const secret_area_portal *portal, int u, int v, int radius,
                                       secret_area_anchor *entry, secret_area_anchor *exit)
{
	const int *verts = portal->vertices;
	const fix across = u * (F1_0 / SECRET_AREA_PORTAL_SUBDIVISIONS);
	const vms_vector face = secret_area_interpolate(
	    secret_area_interpolate(Vertices[verts[0]], Vertices[verts[1]], across),
	    secret_area_interpolate(Vertices[verts[3]], Vertices[verts[2]], across),
	    v * (F1_0 / SECRET_AREA_PORTAL_SUBDIVISIONS));
	entry->seg = portal->from;
	exit->seg = portal->to;
	entry->pos = secret_area_interpolate(face, Level_metadata_segment_centers[entry->seg], F1_0 / 64);
	exit->pos = secret_area_interpolate(face, Level_metadata_segment_centers[exit->seg], F1_0 / 64);
	return secret_area_anchor_fits(*entry, radius) && secret_area_anchor_fits(*exit, radius) &&
	       secret_area_confined_leg(*entry, *exit, radius);
}

// Start near the center and spread early attempts over the aperture.
// The stride is coprime to 225, so every interior point is still visited once.
static int secret_area_portal_sample(int index)
{
	return (SECRET_AREA_PORTAL_SAMPLES / 2 + 67 * index) % SECRET_AREA_PORTAL_SAMPLES;
}

// Cache each qualified endpoint for later attempts across this bend.
typedef struct secret_area_landings {
	int next, count;
	secret_area_anchor points[SECRET_AREA_PORTAL_SAMPLES];
} secret_area_landings;

static int secret_area_connect_landing(const secret_area_portal *portal, int incoming, int radius,
                                       secret_area_anchor middle, secret_area_landings *landings)
{
	const int broad = incoming ? portal->from : portal->to;
	const secret_area_anchor center = { broad, Level_metadata_segment_centers[broad] };
	if (!landings->next && !secret_area_anchor_fits(center, radius))
		return 0;
	for (int i = 0;; ++i) {
		if (Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
			return 0;
		while (i == landings->count) {
			if (landings->next == SECRET_AREA_PORTAL_SAMPLES ||
			    Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
				return 0;
			const int sample = secret_area_portal_sample(landings->next++);
			const int u = 1 + sample / (SECRET_AREA_PORTAL_SUBDIVISIONS - 1);
			const int v = 1 + sample % (SECRET_AREA_PORTAL_SUBDIVISIONS - 1);
			secret_area_anchor entry, exit;
			if (!secret_area_sample_crossing(portal, u, v, radius, &entry, &exit))
				continue;
			if (incoming ? secret_area_confined_leg(center, entry, radius) : secret_area_confined_leg(exit, center, radius))
				landings->points[landings->count++] = incoming ? exit : entry;
		}
		const secret_area_anchor point = landings->points[i];
		if (incoming ? secret_area_confined_leg(point, middle, radius) : secret_area_confined_leg(middle, point, radius))
			return 1;
	}
}

static int secret_area_bent_passage(const secret_area_portal *first, const secret_area_portal *middle,
                                    const secret_area_portal *last, int radius)
{
	secret_area_landings starts, ends;
	starts.next = starts.count = ends.next = ends.count = 0;
	for (int index = 0; index < SECRET_AREA_PORTAL_SAMPLES; ++index) {
		const int sample = secret_area_portal_sample(index);
		const int u = 1 + sample / (SECRET_AREA_PORTAL_SUBDIVISIONS - 1);
		const int v = 1 + sample % (SECRET_AREA_PORTAL_SUBDIVISIONS - 1);
		secret_area_anchor entry, exit;
		if (!secret_area_sample_crossing(middle, u, v, radius, &entry, &exit))
			continue;
		if (!secret_area_connect_landing(first, 1, radius, entry, &starts)) {
			if (!starts.count || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
				return 0;
			continue;
		}
		if (secret_area_connect_landing(last, 0, radius, exit, &ends))
			return 1;
		if (!ends.count || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
			return 0;
	}
	return 0;
}

/* A corner cell has a clear mouth opposite solid rock, with two or more
 * lateral openings into adjacent cells whose centers also reject the ship. */
static int secret_area_corner_mouth(int seg, int side, int radius)
{
	const int opposite = Side_opposite[side];
	const int broad = Segments[seg].children[side];
	if (broad < 0 || broad >= Num_segments || broad >= LEVEL_METADATA_MAX_SEGMENTS ||
	    Level_metadata_segment_clearance[broad] < radius || Segments[seg].children[opposite] != -1)
		return 0;
	int lateral = 0;
	for (int i = 0; i < MAX_SIDES_PER_SEGMENT; ++i) {
		const int child = Segments[seg].children[i];
		if (Segments[seg].sides[i].wall_num >= 0)
			return 0;
		if (child >= 0 && child < Num_segments && child < LEVEL_METADATA_MAX_SEGMENTS &&
		    Level_metadata_segment_clearance[child] < radius)
			++lateral;
	}
	return lateral >= 2;
}

static void secret_area_find_bent_transits(int radius)
{
	memset(Level_metadata_bent_transits, 0, sizeof(Level_metadata_bent_transits));
	if (radius < 10)
		return;
	for (int a = 0; a < Num_segments && a < LEVEL_METADATA_MAX_SEGMENTS; ++a) {
		if (Level_metadata_segment_clearance[a] >= radius)
			continue;
		for (int entry = 0; entry < MAX_SIDES_PER_SEGMENT; ++entry) {
			if (!secret_area_corner_mouth(a, entry, radius))
				continue;
			const int broad = Segments[a].children[entry];
			const int first_side = find_connect_side(&Segments[a], &Segments[broad]);
			secret_area_portal first;
			if (first_side < 0 || !secret_area_read_open_portal(broad, first_side, &first))
				continue;
			for (int bend = 0; bend < MAX_SIDES_PER_SEGMENT; ++bend) {
				secret_area_portal middle;
				if (!secret_area_read_open_portal(a, bend, &middle) || Level_metadata_segment_clearance[middle.to] >= radius)
					continue;
				const int b = middle.to;
				const int back = find_connect_side(&Segments[a], &Segments[b]);
				for (int exit = 0; exit < MAX_SIDES_PER_SEGMENT; ++exit) {
					secret_area_portal last;
					if (!secret_area_corner_mouth(b, exit, radius) || !secret_area_read_open_portal(b, exit, &last) ||
					    last.to == broad)
						continue;
					if (Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
						return;
					if (secret_area_bent_passage(&first, &middle, &last, radius)) {
						Level_metadata_bent_transits[a][entry] |= 1u << bend;
						Level_metadata_bent_transits[b][back] |= 1u << exit;
					}
				}
			}
		}
	}
}

static int secret_area_wall_free_portal(int seg, int side)
{
	secret_area_portal portal;
	return secret_area_read_open_portal(seg, side, &portal);
}

/* Require a real, unblocked sweep with the requested endpoint ownership. */
#if defined(DXX_BUILD_DESCENT_II) && (defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER))
#define LEVEL_METADATA_REQUEST_TRANSITS
#endif

#if defined(LEVEL_METADATA_REQUEST_TRANSITS) && defined(DXX_XL_RUNTIME)
static unsigned char Level_metadata_watched_faces[LEVEL_METADATA_MAX_SEGMENTS];
static int Level_metadata_record_sweeps;

/* A passability callback runs only where the ordinary test blocked
 * a crossing. Observe that dependency without granting passage. */
static int secret_area_observe_barrier(void *user, int seg, int side)
{
	(void) user;
	if (seg >= 0 && seg < LEVEL_METADATA_MAX_SEGMENTS && side >= 0 && side < MAX_SIDES_PER_SEGMENT)
		Level_metadata_watched_faces[seg] |= 1u << side;
	return 0;
}
#endif

/* The object test and ray use different doorway rules. A saved turn
 * depends on both tests, including their failed attempts at other edges. */
static int secret_area_sweep_blocked(const object *probe)
{
#if defined(LEVEL_METADATA_REQUEST_TRANSITS) && defined(DXX_XL_RUNTIME)
	if (Level_metadata_record_sweeps)
		return route_object_intersects_projected_wall(probe, secret_area_observe_barrier, NULL);
#endif
	return route_object_intersects_blocking_wall(probe);
}

static int secret_area_open_sweep(int source, vms_vector from, int target, vms_vector to, int radius)
{
	object probe = { 0 };
	if (!secret_area_point_in_segment(&from, source) || !secret_area_point_in_segment(&to, target))
		return 0;
	probe.size = radius;
	probe.segnum = source;
	probe.pos = from;
	if (secret_area_sweep_blocked(&probe))
		return 0;
	probe.segnum = target;
	probe.pos = to;
	if (secret_area_sweep_blocked(&probe) || !level_metadata_analysis_consume_fvi())
		return 0;
	fvi_query ray = { 0 };
	fvi_info hit = { 0 };
	ray.p0 = &from;
	ray.p1 = &to;
	ray.rad = radius;
	ray.startseg = source;
	ray.thisobjnum = -1;
#if defined(LEVEL_METADATA_REQUEST_TRANSITS) && defined(DXX_XL_RUNTIME)
	if (Level_metadata_record_sweeps) {
		ray.flags = FQ_PASSABLE_WALL_CALLBACK;
		ray.wall_is_passable = secret_area_observe_barrier;
	}
#endif
	return find_vector_intersection(&ray, &hit) == HIT_NONE && hit.hit_seg == target;
}

/* Subdivisions of an open shaft can put its usable center on a common
 * longitudinal edge. Check a continuous full-radius crossing between the
 * neighboring cells before allowing this entry-to-exit pair. */
static int secret_area_open_edge_transit(int seg, int entry, int exit, int radius, vms_vector *landing)
{
	if (Side_opposite[entry] != exit || radius < 16 || !secret_area_wall_free_portal(seg, entry) ||
	    !secret_area_wall_free_portal(seg, exit))
		return 0;
	int first[4], last[4];
	get_side_verts(first, seg, entry);
	get_side_verts(last, seg, exit);
	vms_vector first_center, last_center;
	compute_center_point_on_side(&first_center, &Segments[seg], entry);
	compute_center_point_on_side(&last_center, &Segments[seg], exit);
	const int source = Segments[seg].children[entry], target = Segments[seg].children[exit];
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 4; ++j) {
			int open_sides = 0;
			for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
				if (side == entry || side == exit || !secret_area_wall_free_portal(seg, side))
					continue;
				int has_first = 0, has_last = 0;
				for (int v = 0; v < 4; ++v) {
					const int vertex = Segments[seg].verts[Side_to_verts[side][v]];
					has_first |= vertex == first[i];
					has_last |= vertex == last[j];
				}
				open_sides += has_first && has_last;
			}
			if (open_sides != 2) continue;
			vms_vector a, b, offset, dir;
			vm_vec_sub(&offset, &first_center, &Vertices[first[i]]);
			vm_vec_scale_add(&a, &Vertices[first[i]], &offset, F1_0 / 64);
			vm_vec_sub(&offset, &last_center, &Vertices[last[j]]);
			vm_vec_scale_add(&b, &Vertices[last[j]], &offset, F1_0 / 64);
			if (!vm_vec_normalized_dir(&dir, &b, &a)) continue;
			vms_vector from, to;
			vm_vec_scale_add(&from, &a, &dir, -radius / 16);
			vm_vec_scale_add(&to, &b, &dir, radius / 16);
			if (secret_area_open_sweep(source, from, target, to, radius)) {
				if (landing)
					*landing = to;
				return 1;
			}
		}
	}
	return 0;
}

/* A neighboring narrow cell may deliver the ship near a shared corner.
 * Continue from that exact landing to the far side of a normal open portal. */
static int secret_area_open_shaft_landing(int seg, int narrow_side, int open_side, int radius)
{
	if (!Level_metadata_narrow_portal[seg][narrow_side] || Level_metadata_narrow_portal[seg][open_side] ||
	    !secret_area_wall_free_portal(seg, narrow_side) || !secret_area_wall_free_portal(seg, open_side))
		return 0;
	const int shaft = Segments[seg].children[narrow_side];
	if (Level_metadata_segment_clearance[shaft] >= radius)
		return 0;
	const int shaft_exit = find_connect_side(&Segments[seg], &Segments[shaft]);
	vms_vector landing;
	if (shaft_exit < 0 || !secret_area_open_edge_transit(shaft, Side_opposite[shaft_exit], shaft_exit, radius, &landing))
		return 0;
	const int target = Segments[seg].children[open_side];
	vms_vector face, offset, end;
	compute_center_point_on_side(&face, &Segments[seg], open_side);
	vm_vec_sub(&offset, &Level_metadata_segment_centers[target], &face);
	vm_vec_scale_add(&end, &face, &offset, F1_0 / 16);
	return secret_area_open_sweep(seg, landing, target, end, radius);
}

/* A broad-face sweep ignores doors and objects. Its two directions are
 * combined, so one test of the pair serves both entries. The snapshot
 * normally fills these rows at level load. Also support views used before
 * a snapshot, without doing extra sweeps for unused sides. */
static unsigned char Level_metadata_broad_transits[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];

static int secret_area_coarse_transit(int room, int entry, int exit)
{
	enum { SAMPLE_LIMIT = 16,
		   SWEEP_LIMIT = 192 };
	const int radius = Level_metadata_clearance_radius;
	const int source = Segments[room].children[entry];
	if (radius < 10 || source < 0 || source >= Num_segments)
		return 0;
	const int side = find_connect_side(&Segments[room], &Segments[source]);
	secret_area_portal incoming, outgoing;
	if (side < 0 || !secret_area_read_portal(source, side, 0, &incoming) ||
	    !secret_area_read_portal(room, exit, 0, &outgoing)) return 0;
	const unsigned int work = Level_metadata_analysis_fvi_count;
	secret_area_anchor arrivals[SAMPLE_LIMIT];
	int count = 0;
	for (int u = 2; u < SECRET_AREA_PORTAL_SUBDIVISIONS && count < SAMPLE_LIMIT; u += 2) {
		for (int v = 2; v < SECRET_AREA_PORTAL_SUBDIVISIONS && count < SAMPLE_LIMIT; v += 2) {
			secret_area_anchor before, inside;
			if (secret_area_sample_crossing(&incoming, u, v, radius, &before, &inside)) arrivals[count++] = inside;
		}
	}
	if (!count) return 0;
	for (int u = 2; u < SECRET_AREA_PORTAL_SUBDIVISIONS; u += 2) {
		for (int v = 2; v < SECRET_AREA_PORTAL_SUBDIVISIONS; v += 2) {
			secret_area_anchor inside, beyond;
			if (!secret_area_sample_crossing(&outgoing, u, v, radius, &inside, &beyond)) continue;
			for (int i = 0; i < count; ++i) {
				if (Level_metadata_analysis_fvi_count - work >= SWEEP_LIMIT ||
				    Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled) return 0;
				if (secret_area_confined_leg(arrivals[i], inside, radius)) return 1;
			}
		}
	}
	return 0;
}

/* Some sloping openings reject a single chord while the native frame
 * sweeps own both sides. Check shorter pieces with the same hull and no
 * substitute wall policy before accepting an off-center transit. */
static int secret_area_subdivided_crossing(secret_area_anchor start, secret_area_anchor end, int through,
                                           int radius, unsigned int remaining)
{
	const unsigned int work = Level_metadata_analysis_fvi_count;
	const int parts = 1 + vm_vec_dist(&start.pos, &end.pos) / (radius / 2);
	if ((unsigned int) parts > remaining)
		return 0;
	vms_vector from = start.pos;
	int room = start.seg;
	for (int i = 1; i <= parts; ++i) {
		vms_vector point = secret_area_interpolate(start.pos, end.pos, (fix) ((int64_t) i * F1_0 / parts));
		fvi_query sweep = { 0 };
		fvi_info hit = { 0 };
		sweep.p0 = &from;
		sweep.p1 = &point;
		sweep.startseg = room;
		sweep.rad = radius;
		sweep.thisobjnum = -1;
		sweep.flags = FQ_GET_SEGLIST;
		if (Level_metadata_analysis_fvi_count - work >= remaining || !level_metadata_analysis_consume_fvi() ||
		    find_vector_intersection(&sweep, &hit) != HIT_NONE ||
		    (hit.hit_seg != start.seg && hit.hit_seg != end.seg && (through < 0 || hit.hit_seg != through)) || hit.n_segs >= MAX_FVI_SEGS)
			return 0;
		for (int j = 0; j < hit.n_segs; ++j)
			if (hit.seglist[j] != start.seg && hit.seglist[j] != end.seg && hit.seglist[j] != through)
				return 0;
		room = hit.hit_seg;
		from = point;
	}
	return room == end.seg;
}

enum { SECRET_AREA_TRANSIT_POSES = 40 };

static int secret_area_transit_poses(const secret_area_portal *portal, int room, int radius, secret_area_anchor *poses)
{
	static const unsigned char offsets[] = { 8, 6, 10, 4, 12, 2, 14 };
	static const fix depths[] = { F1_0 / 8, F1_0 / 4, F1_0 / 2, 3 * F1_0 / 4 };
	const int *vertices = portal->vertices;
	int count = 0;
	for (unsigned int u = 0; u < sizeof(offsets) && count < SECRET_AREA_TRANSIT_POSES; ++u) {
		const fix x = offsets[u] * F1_0 / SECRET_AREA_PORTAL_SUBDIVISIONS;
		const vms_vector a = secret_area_interpolate(Vertices[vertices[0]], Vertices[vertices[1]], x);
		const vms_vector b = secret_area_interpolate(Vertices[vertices[3]], Vertices[vertices[2]], x);
		for (unsigned int v = 0; v < sizeof(offsets) && count < SECRET_AREA_TRANSIT_POSES; ++v) {
			const vms_vector face = secret_area_interpolate(a, b, offsets[v] * F1_0 / SECRET_AREA_PORTAL_SUBDIVISIONS);
			for (unsigned int i = 0; i < sizeof(depths) / sizeof(*depths) && count < SECRET_AREA_TRANSIT_POSES; ++i) {
				const secret_area_anchor pose = { room, secret_area_interpolate(face, Level_metadata_segment_centers[room], depths[i]) };
				if (secret_area_anchor_fits(pose, radius)) poses[count++] = pose;
			}
		}
	}
	return count;
}

static int secret_area_sample_transit(int room, int entry, int exit)
{
	enum { SWEEP_LIMIT = 512 };
	const int radius = Level_metadata_clearance_radius;
	const int source = Segments[room].children[entry], target = Segments[room].children[exit];
	if (radius < 10 || source < 0 || source >= Num_segments || target < 0 || target >= Num_segments)
		return 0;
	const int front = find_connect_side(&Segments[room], &Segments[source]);
	const int back = find_connect_side(&Segments[room], &Segments[target]);
	secret_area_portal incoming, outgoing;
	if (front < 0 || back < 0 || !secret_area_read_portal(source, front, 0, &incoming) ||
	    !secret_area_read_portal(room, exit, 0, &outgoing)) return 0;
	/* At an authored open portal, the room center may be on the blocked
	 * side of a lip while a checked approach still joins both faces. */
	if (Segments[source].sides[front].wall_num < 0 && Segments[room].sides[entry].wall_num < 0 &&
	    Segments[room].sides[exit].wall_num < 0 && Segments[target].sides[back].wall_num < 0)
		return 0;
	secret_area_anchor approaches[SECRET_AREA_TRANSIT_POSES], inside[2 * SECRET_AREA_TRANSIT_POSES];
	secret_area_anchor departures[SECRET_AREA_TRANSIT_POSES];
	const int approaches_count = secret_area_transit_poses(&incoming, source, radius, approaches);
	const int departures_count = secret_area_transit_poses(&outgoing, target, radius, departures);
	if (!approaches_count || !departures_count) return 0;
	int inside_count = secret_area_transit_poses(&incoming, room, radius, inside);
	inside_count += secret_area_transit_poses(&outgoing, room, radius, inside + inside_count);
	const unsigned int start = Level_metadata_analysis_fvi_count;
	for (int i = 0; i < inside_count; ++i) {
		int entered = 0;
		for (int j = 0; !entered && j < approaches_count; ++j) {
			const unsigned int used = Level_metadata_analysis_fvi_count - start;
			if (used >= SWEEP_LIMIT || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled) return 0;
			entered = secret_area_subdivided_crossing(approaches[j], inside[i], -1, radius, SWEEP_LIMIT - used);
		}
		if (!entered) continue;
		for (int j = 0; j < departures_count; ++j) {
			const unsigned int used = Level_metadata_analysis_fvi_count - start;
			if (used >= SWEEP_LIMIT || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled) return 0;
			if (secret_area_subdivided_crossing(inside[i], departures[j], -1, radius, SWEEP_LIMIT - used)) return 1;
		}
	}
	return 0;
}

static int secret_area_illusion_face(int room, int side)
{
	const int wall = Segments[room].sides[side].wall_num;
	return wall >= 0 && wall < Num_walls && Walls[wall].type == WALL_ILLUSION &&
	       wall_trigger_index(Walls[wall].trigger) < 0;
}

/* A side room can widen a bend that will not admit the full hull directly.
 * Keep both endpoints in the original neighboring rooms and verify each
 * chord through the same narrow room with the live wall permissions. */
static int secret_area_bay_transit(int room, int entry, int exit)
{
	enum { SWEEP_LIMIT = 768 };
	const int radius = Level_metadata_clearance_radius;
	const int source = Segments[room].children[entry], target = Segments[room].children[exit];
	if (radius < 10 || source < 0 || source >= Num_segments || target < 0 || target >= Num_segments)
		return 0;
	const int front = find_connect_side(&Segments[room], &Segments[source]);
	secret_area_portal entering, leaving;
	if (front < 0 || !secret_area_read_portal(source, front, 0, &entering) ||
	    !secret_area_read_portal(room, exit, 0, &leaving)) return 0;
	const unsigned int work = Level_metadata_analysis_fvi_count;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		if (side == entry || side == exit || !secret_area_illusion_face(room, side)) continue;
		secret_area_portal pocket;
		if (!secret_area_read_portal(room, side, 0, &pocket) || Level_metadata_segment_clearance[pocket.to] < radius)
			continue;
		const int reverse = find_connect_side(&Segments[room], &Segments[pocket.to]);
		if (reverse < 0 || !secret_area_illusion_face(pocket.to, reverse)) continue;
		secret_area_anchor approach[SECRET_AREA_TRANSIT_POSES], end[SECRET_AREA_TRANSIT_POSES];
		secret_area_anchor turn[SECRET_AREA_TRANSIT_POSES + 1];
		const int starts = secret_area_transit_poses(&entering, source, radius, approach);
		const int ends = secret_area_transit_poses(&leaving, target, radius, end);
		turn[0] = (secret_area_anchor) { pocket.to, Level_metadata_segment_centers[pocket.to] };
		const int turns = 1 + secret_area_transit_poses(&pocket, pocket.to, radius, turn + 1);
		for (int i = 0; i < turns; ++i) {
			if (!secret_area_anchor_fits(turn[i], radius)) continue;
			int entered = 0;
			for (int j = 0; !entered && j < starts; ++j) {
				const unsigned int used = Level_metadata_analysis_fvi_count - work;
				if (used >= SWEEP_LIMIT || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled) return 0;
				entered = secret_area_subdivided_crossing(approach[j], turn[i], room, radius, SWEEP_LIMIT - used);
			}
			if (!entered) continue;
			for (int j = 0; j < ends; ++j) {
				const unsigned int used = Level_metadata_analysis_fvi_count - work;
				if (used >= SWEEP_LIMIT || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled) return 0;
				if (secret_area_subdivided_crossing(turn[i], end[j], room, radius, SWEEP_LIMIT - used)) return 1;
			}
		}
	}
	return 0;
}

static unsigned int secret_area_broad_transits(int seg, int entry)
{
	enum { ROW_READY = 1u << MAX_SIDES_PER_SEGMENT };
	unsigned char *rows = Level_metadata_broad_transits[seg];
	if (!(rows[entry] & ROW_READY)) {
		if (!Level_metadata_narrow_portal[seg][entry]) {
			for (int exit = 0; exit < MAX_SIDES_PER_SEGMENT; ++exit) {
				if (entry == exit || Segments[seg].children[exit] < 0 ||
				    Level_metadata_narrow_portal[seg][exit] || (rows[exit] & ROW_READY))
					continue;
				if (secret_area_segment_transit_passable(NULL, seg, entry, exit) ||
				    secret_area_segment_transit_passable(NULL, seg, exit, entry) ||
				    secret_area_coarse_transit(seg, entry, exit)) {
					rows[entry] |= 1u << exit;
					rows[exit] |= 1u << entry;
				} else {
					if (secret_area_sample_transit(seg, entry, exit) || secret_area_bay_transit(seg, entry, exit))
						rows[entry] |= 1u << exit;
					if (secret_area_sample_transit(seg, exit, entry) || secret_area_bay_transit(seg, exit, entry))
						rows[exit] |= 1u << entry;
				}
			}
		}
		rows[entry] |= ROW_READY;
	}
	return rows[entry] & (ROW_READY - 1);
}

#ifdef LEVEL_METADATA_REQUEST_TRANSITS
static guidebot_transit_cache Level_metadata_request_transits;
static int Level_metadata_transits_prepared;

#ifdef DXX_XL_RUNTIME
/* The geometry belongs to one topology and hull. The wall sweeps have
 * no moving object and use no transparency or object flags. Compare the
 * bare portals and both doorway decisions used by the hull and the ray. */
static guidebot_transit_cache Level_metadata_snapshot_turns;
#ifdef DXX_XL_NAVIGATION_FIXTURE
int xl_navigation_reused_turns;
#endif
static unsigned char Level_metadata_snapshot_faces[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];

/* A negative result disables both lookup and publication for this scan. */
static int secret_area_same_sweep_faces(int count, int radius)
{
	int same = Level_metadata_snapshot_turns.num_segments == count && Level_metadata_snapshot_turns.radius == radius;
	for (int room = 0; room < count; ++room) {
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			unsigned char flags = 0;
			const int wall = Segments[room].sides[side].wall_num;
			if (wall >= 0) {
				if (!secret_area_wall_index_valid(wall))
					return -1;
				const int hull = WALL_IS_DOORWAY(&Segments[room], side);
				const int ray = xl_wall_doorway(-1, room, side);
				flags = 1 | ((hull & WID_FLY_FLAG) ? 2 : 0) |
				        (((ray < 0 ? hull : ray) & WID_FLY_FLAG) ? 4 : 0);
			}
			if (Level_metadata_snapshot_faces[room][side] != flags) {
				const unsigned char before = Level_metadata_snapshot_faces[room][side];
				Level_metadata_snapshot_faces[room][side] = flags;
				/* Adding or removing a wall changes bare portal geometry.
				 * Otherwise only a previously consulted barrier can change
				 * an answer. Any new sweep rebuilds the dependencies. */
				if (!flags || !before || (Level_metadata_watched_faces[room] & (1u << side)))
					same = 0;
			}
		}
	}
	if (!same) {
		/* An open face never calls the barrier callback. Track every such
		 * face for closure, even when only one collision test can pass. */
		memset(Level_metadata_watched_faces, 0, count);
		for (int room = 0; room < count; ++room)
			for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side)
				if (Level_metadata_snapshot_faces[room][side] & 6)
					Level_metadata_watched_faces[room] |= 1u << side;
	}
	return same;
}
#endif

/* Initializing the companion normally follows a completed level
 * scan. Only that first initialization can inherit its results. */
void level_metadata_start_request_transits(void)
{
	if (!Level_metadata_transits_prepared)
		Level_metadata_request_transits.num_segments = 0;
	Level_metadata_transits_prepared = 0;
}

guidebot_transit_cache *level_metadata_request_transits(void)
{
	Level_metadata_transits_prepared = 0;
	return &Level_metadata_request_transits;
}
#endif

static unsigned int secret_area_segment_transit_mask(
    void *user, int seg, int entry_side)
{
	unsigned int mask = 0;
	int exit_side;

	(void) user;
	if (seg < 0 || seg >= Num_segments ||
	    seg >= LEVEL_METADATA_MAX_SEGMENTS || entry_side < 0 ||
	    entry_side >= MAX_SIDES_PER_SEGMENT ||
	    Segments[seg].children[entry_side] < 0)
		return 0;
	if (Level_metadata_no_hull_position[seg])
		return 0;
	const int tight = Level_metadata_segment_clearance[seg] < Level_metadata_clearance_radius;
	const unsigned int broad = tight ? secret_area_broad_transits(seg, entry_side) : 0;
	mask = Level_metadata_bent_transits[seg][entry_side];
	for (exit_side = 0; exit_side < MAX_SIDES_PER_SEGMENT; ++exit_side) {
		if (exit_side == entry_side || Segments[seg].children[exit_side] < 0)
			continue;
		/* Edge and shaft sweeps use live walls and the current analysis budget. */
		if (tight) {
			if ((broad & (1u << exit_side)) ||
			    secret_area_open_edge_transit(seg, entry_side, exit_side, Level_metadata_clearance_radius, NULL))
				mask |= 1u << exit_side;
		} else if ((!Level_metadata_narrow_portal[seg][entry_side] && !Level_metadata_narrow_portal[seg][exit_side]) ||
		           secret_area_open_shaft_landing(seg, entry_side, exit_side, Level_metadata_clearance_radius))
			mask |= 1u << exit_side;
	}
	return mask;
}

#ifdef LEVEL_METADATA_REQUEST_TRANSITS
/* Record each checked entrance until a passage changes. */
static unsigned int secret_area_record_transit_mask(void *user, int seg, int side)
{
	const unsigned int mask = secret_area_segment_transit_mask(user, seg, side);
	if (seg >= 0 && seg < Level_metadata_request_transits.num_segments && side >= 0 && side < MAX_SIDES_PER_SEGMENT)
		Level_metadata_request_transits.exits[seg][side] = (unsigned char) (mask + 1);
	return mask;
}
#endif

/* Check the direction toward a solid face of a thin convex mine segment.
 * Every ray in that direction must meet permanent rock before it can travel
 * one ship radius if none of the outward-facing surfaces is an aperture. */
static vms_vector secret_area_inward_face_normal(int seg, int side, int face)
{
#ifdef COMPACT_SEGS
	vms_vector normal;
	get_side_normal(&Segments[seg], side, face, &normal);
	return normal;
#else
	return Segments[seg].sides[side].normals[face];
#endif
}

static int secret_area_inside_solid_face_radius(int seg, int radius)
{
	const segment *room = &Segments[seg];
	if (radius <= F1_0 / 256)
		return 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		if (room->children[side] != -1 || room->sides[side].wall_num >= 0 ||
		    room->sides[side].type != SIDE_IS_QUAD)
			continue;
		const vms_vector direction = secret_area_inward_face_normal(seg, side, 0);
		const double norm2 = (double) direction.x * direction.x + (double) direction.y * direction.y +
		                     (double) direction.z * direction.z;
		if (norm2 <= 0)
			continue;
		double lo = 0, hi = 0;
		const vms_vector *origin = &Vertices[room->verts[0]];
		for (int k = 1; k < 8; ++k) {
			const vms_vector *p = &Vertices[room->verts[k]];
			const double distance = ((double) p->x - origin->x) * direction.x +
			                        ((double) p->y - origin->y) * direction.y + ((double) p->z - origin->z) * direction.z;
			lo = min(lo, distance);
			hi = max(hi, distance);
		}
		const double limit = radius - F1_0 / 256;
		if ((hi - lo) * (hi - lo) >= limit * limit * norm2)
			continue;

		int covered = 1;
		for (int other = 0; covered && other < MAX_SIDES_PER_SEGMENT; ++other) {
			if (room->children[other] == -1 && room->sides[other].wall_num < 0)
				continue;
			const int type = room->sides[other].type;
			if (type != SIDE_IS_QUAD && type != SIDE_IS_TRI_02 && type != SIDE_IS_TRI_13) {
				covered = 0;
				break;
			}
			for (int face = 0; covered && face < (type == SIDE_IS_QUAD ? 1 : 2); ++face) {
				const vms_vector normal = secret_area_inward_face_normal(seg, other, face);
				if ((!normal.x && !normal.y && !normal.z) ||
				    (double) normal.x * direction.x + (double) normal.y * direction.y +
				            (double) normal.z * direction.z >
				        0)
					covered = 0;
			}
		}
		if (covered)
			return 1;
	}
	return 0;
}

static int secret_area_compute_segment_clearance_radius(int seg, int radius)
{
	object probe;

	if (seg < 0 || seg >= Num_segments || radius <= 0)
		return 0;
	memset(&probe, 0, sizeof(probe));
	probe.pos = Level_metadata_segment_centers[seg];
	probe.segnum = seg;
	probe.size = radius;
	return object_intersects_wall(&probe) ? 1 : radius;
}

static int secret_area_side_is_control_center_link(void *user, int seg, int side);

typedef struct {
	int rooms[2];
	unsigned char faces[2];
} secret_area_open_door_pair;

static int secret_area_projects_door_face(void *user, int seg, int side)
{
	const secret_area_open_door_pair *pair = user;
	for (int i = 0; i < 2; ++i)
		if (seg == pair->rooms[i])
			return (pair->faces[i] >> side) & 1;
	return 0;
}

/* A second door can obstruct the player's hull while its center passes
 * through the first. Project it only when the same switch controls both
 * locked faces and no other trigger or reactor link can operate it. */
static int secret_area_door_exclusively_linked(int trigger, int room, int side, int paired_lock)
{
	const int child = Segments[room].children[side];
	const int wall = Segments[room].sides[side].wall_num;
	if (child < 0 || child >= Num_segments || !secret_area_wall_index_valid(wall) ||
	    Walls[wall].type != WALL_DOOR || !(Walls[wall].flags & WALL_DOOR_LOCKED))
		return 0;
	const int other = find_connect_side(&Segments[room], &Segments[child]);
	if (other < 0)
		return 0;
	const int back = Segments[child].sides[other].wall_num;
	if (!secret_area_wall_index_valid(back) || Walls[back].type != WALL_DOOR ||
	    (paired_lock && !(Walls[back].flags & WALL_DOOR_LOCKED)) ||
	    secret_area_side_is_control_center_link(NULL, room, side) ||
	    secret_area_side_is_control_center_link(NULL, child, other))
		return 0;
	int linked = 0;
	for (int t = 0; t < Num_triggers; ++t)
		for (int i = 0; i < secret_area_bounded_trigger_link_count(t); ++i) {
			const int target = Triggers[t].seg[i], face = Triggers[t].side[i];
			if (!((target == room && face == side) || (target == child && face == other)))
				continue;
			if (t != trigger)
				return 0;
			linked = 1;
		}
	return linked;
}

/* Keep door permissions in the normal edge evaluator. This only corrects
 * cold clearance when a full-size sweep enters the exact neighboring room. */
static void secret_area_certify_opened_door(int trigger, int room, int side, int radius)
{
	const int child = Segments[room].children[side];
	if (child < 0 || child >= Num_segments || radius <= 0 ||
	    Level_metadata_side_clearance[room][side] >= radius ||
	    !secret_area_door_exclusively_linked(trigger, room, side, 0))
		return;
	int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS];
	if (trigger_navigation_action_types(trigger, types) != 1 ||
	    (types[0] != TRIGGER_NAVIGATION_TOGGLE_DOOR
#ifdef DXX_BUILD_DESCENT_II
	     && types[0] != TT_OPEN_DOOR
#endif
	     ))
		return;
	secret_area_open_door_pair doors = { { room, child }, { 0, 0 } };
	for (int i = 0; i < 2; ++i)
		for (int face = 0; face < MAX_SIDES_PER_SEGMENT; ++face)
			if (secret_area_door_exclusively_linked(trigger, doors.rooms[i], face, 1))
				doors.faces[i] |= 1u << face;
	/* The commanded face can have an unlocked return side. Opening the
	 * door moves both faces, while directional lock permissions remain in
	 * the route edge state. Adjacent doors still require two locked faces. */
	const int reverse = find_connect_side(&Segments[room], &Segments[child]);
	doors.faces[0] |= 1u << side;
	doors.faces[1] |= 1u << reverse;
	fvi_query query = { 0 };
	fvi_info hit;
	query.p0 = &Level_metadata_segment_centers[room];
	query.p1 = &Level_metadata_segment_centers[child];
	query.startseg = room;
	query.rad = radius;
	query.thisobjnum = -1;
	query.flags = FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
	query.wall_is_passable = secret_area_projects_door_face;
	query.wall_is_passable_user = &doors;
	if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != child ||
	    hit.n_segs != 2 || hit.seglist[0] != room || hit.seglist[1] != child)
		return;
	Level_metadata_narrow_portal[room][side] = 0;
	Level_metadata_side_clearance[room][side] = radius;
}

/* A portal narrower than edge collision permits cannot support a centered path
 * Only constrain it when the full ship also intersects actual solid geometry
 * at its center, so small subdivisions of an open room remain available */
static int secret_area_portal_too_narrow(int seg, int side, int radius)
{
	object probe;
	int edge;
	if (radius <= 0)
		return 0;
	memset(&probe, 0, sizeof(probe));
	probe.segnum = seg;
	probe.size = radius;
	compute_center_point_on_side(&probe.pos, &Segments[seg], side);
	if (!object_intersects_wall(&probe))
		return 0;
	for (edge = 0; edge < 4; ++edge) {
		const vms_vector *a = &Vertices[Segments[seg].verts[Side_to_verts[side][edge]]];
		const vms_vector *b = &Vertices[Segments[seg].verts[Side_to_verts[side][(edge + 1) % 4]]];
		const double x = (double) b->x - a->x, y = (double) b->y - a->y, z = (double) b->z - a->z;
		const double length_squared = x * x + y * y + z * z;
		double width_squared = 0;
		int vertex;
		if (length_squared <= 0)
			continue;
		for (vertex = 0; vertex < 4; ++vertex) {
			const vms_vector *p = &Vertices[Segments[seg].verts[Side_to_verts[side][vertex]]];
			const double px = (double) p->x - a->x, py = (double) p->y - a->y, pz = (double) p->z - a->z;
			const double cx = y * pz - z * py, cy = z * px - x * pz, cz = x * py - y * px;
			width_squared = max(width_squared, (cx * cx + cy * cy + cz * cz) / length_squared);
		}
		/* Match check_line_to_face_special's 15/20 radius tolerance in
		 * d1/main/fvi.c and d2/main/fvi.c; retain near-diameter passages */
		if (width_squared < 2.25 * radius * radius)
			return 1;
	}
	return 0;
}

static int secret_area_side_is_narrow_portal(void *user, int seg, int side)
{
	(void) user;
	return seg >= 0 && seg < Num_segments && seg < LEVEL_METADATA_MAX_SEGMENTS &&
	       side >= 0 && side < MAX_SIDES_PER_SEGMENT &&
	       Level_metadata_narrow_portal[seg][side];
}

static int secret_area_position_occupiable(
    int seg, const vms_vector *position, int radius)
{
	object probe;
	vms_vector point;

	if (!position || seg < 0 || seg >= Num_segments || radius <= 0)
		return 0;
	point = *position;
	if (find_point_seg(&point, seg) != seg)
		return 0;
	memset(&probe, 0, sizeof(probe));
	probe.pos = *position;
	probe.segnum = seg;
	probe.size = radius;
	return !object_intersects_wall(&probe);
}

static int secret_area_passage_join(int seg, const int xyz[3], vms_vector *pose, int radius, int to_anchor)
{
	vms_vector from;
	object probe;
	fvi_query query;
	fvi_info hit;
	from.x = xyz[0];
	from.y = xyz[1];
	from.z = xyz[2];
	if (find_point_seg(&from, seg) != seg || !level_metadata_analysis_consume_fvi())
		return 0;
	memset(&probe, 0, sizeof(probe));
	probe.pos = from;
	probe.segnum = seg;
	probe.size = radius;
	if (route_object_intersects_blocking_wall(&probe))
		return 0;
	memset(&query, 0, sizeof(query));
	memset(&hit, 0, sizeof(hit));
	query.startseg = seg;
	query.p0 = to_anchor ? pose : &from;
	query.p1 = to_anchor ? &from : pose;
	query.rad = radius;
	query.thisobjnum = -1;
	query.flags = FQ_GET_SEGLIST;
	return find_vector_intersection(&query, &hit) == HIT_NONE &&
	       hit.hit_seg == seg && hit.n_segs == 1 && hit.seglist[0] == seg;
}

static int secret_area_passage_crossing(int seg, int side, int radius, const int *origin,
                                        const int *destination, int *start_xyz, int *finish_xyz, int pickup_contact)
{
	int child, corners[4], u, v;
	vms_vector from_center, to_center;
	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT || radius <= 0)
		return 0;
	child = Segments[seg].children[side];
	if (child < 0 || child >= Num_segments || !(WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG))
		return 0;
	for (u = 0; u < 4; ++u)
		corners[u] = Segments[seg].verts[Side_to_verts[side][u]];
	compute_segment_center(&from_center, &Segments[seg]);
	compute_segment_center(&to_center, &Segments[child]);
	int geometry[5] = { 0 };
	const fix depths[] = { F1_0 / 4, F1_0 / 16, F1_0 / 2, F1_0 / 64, F1_0 * 3 / 4 };
	/* Include thin strips along shared face edges, where neighboring open
	 * portals can jointly accommodate an off-center ship */
	const int samples[] = { 32, 16, 48, 8, 56, 24, 40, 4, 60, 12, 20, 28, 36, 44, 52, 2, 62, 1, 63 };
	const int count = origin ? (int) (sizeof(samples) / sizeof(samples[0])) : 15;
	const int depths_to_try = origin ? 5 : 1;
	for (int depth = 0; depth < depths_to_try; ++depth) {
		for (int ui = 0; ui < count; ++ui) {
			for (int vi = 0; vi < count; ++vi) {
				u = origin ? samples[ui] : 4 * (ui + 1);
				v = origin ? samples[vi] : 4 * (vi + 1);
				const int weights[4] = { (64 - u) * (64 - v), u * (64 - v), u * v, (64 - u) * v };
				long long x = 0, y = 0, z = 0;
				int vertex;
				vms_vector point, start, finish, delta;
				object probe;
				fvi_query query;
				fvi_info hit;
				for (vertex = 0; vertex < 4; ++vertex) {
					const vms_vector *corner = &Vertices[corners[vertex]];
					x += (long long) corner->x * weights[vertex];
					y += (long long) corner->y * weights[vertex];
					z += (long long) corner->z * weights[vertex];
				}
				point.x = (fix) (x / 4096);
				point.y = (fix) (y / 4096);
				point.z = (fix) (z / 4096);
				vm_vec_sub(&delta, &from_center, &point);
				vm_vec_scale_add(&start, &point, &delta, depths[depth]);
				vm_vec_sub(&delta, &to_center, &point);
				vm_vec_scale_add(&finish, &point, &delta, depths[depth]);
				if (find_point_seg(&start, seg) != seg || find_point_seg(&finish, child) != child)
					continue;
				if (!level_metadata_analysis_consume_fvi())
					return 0;
				++geometry[0];
				memset(&probe, 0, sizeof(probe));
				probe.size = radius;
				probe.segnum = seg;
				probe.pos = start;
				if (route_object_intersects_blocking_wall(&probe))
					continue;
				++geometry[1];
				probe.segnum = child;
				probe.pos = finish;
				if (route_object_intersects_blocking_wall(&probe))
					continue;
				++geometry[2];
				memset(&query, 0, sizeof(query));
				memset(&hit, 0, sizeof(hit));
				query.startseg = seg;
				query.p0 = &start;
				query.p1 = &finish;
				query.rad = radius;
				query.thisobjnum = -1;
				query.flags = FQ_GET_SEGLIST;
				if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != child ||
				    hit.n_segs != 2 || hit.seglist[0] != seg || hit.seglist[1] != child)
					continue;
				++geometry[3];
				if (origin && !secret_area_passage_join(seg, origin, &start, radius, 0))
					continue;
				++geometry[4];
				if (destination && pickup_contact) {
					vms_vector key, line;
					key.x = destination[0];
					key.y = destination[1];
					key.z = destination[2];
					vm_vec_sub(&line, &key, &finish);
					if (find_point_seg(&key, child) != child || vm_vec_mag(&line) >= min(radius, secret_area_player_radius()) ||
					    !level_metadata_analysis_consume_fvi()) continue;
					/* Both centers are in the same room, within the ship radius.
					 * Confirm the item is on this side of any separating face */
					query.p0 = &finish;
					query.p1 = &key;
					query.startseg = child;
					query.rad = 0;
					memset(&hit, 0, sizeof(hit));
					if (find_vector_intersection(&query, &hit) != HIT_NONE || hit.hit_seg != child ||
					    hit.n_segs != 1 || hit.seglist[0] != child) continue;
				} else if (destination && !secret_area_passage_join(child, destination, &finish, radius, 1))
					continue;
				start_xyz[0] = start.x;
				start_xyz[1] = start.y;
				start_xyz[2] = start.z;
				finish_xyz[0] = finish.x;
				finish_xyz[1] = finish.y;
				finish_xyz[2] = finish.z;
				return 1;
			}
		}
	}
	if (origin && getenv("DXX_ROUTE_PASSAGE_TRACE")) fprintf(stderr, "GB-GRID %d %d radius=%d inside=%d departure=%d landing=%d across=%d joined=%d\n",
		                                                     seg, side, radius, geometry[0], geometry[1], geometry[2], geometry[3], geometry[4]);
	return 0;
}

#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
static int secret_area_trigger_contact_poses(void *user, int seg, int side, int start_xyz[3], int finish_xyz[3])
{
	const int radius = Level_metadata_clearance_radius;
	int child, wall, trigger, corners[4];
	(void) user;
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) ||
	    seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT || radius <= 0)
		return 0;
	child = Segments[seg].children[side];
	if (child < 0 || child >= Num_segments ||
	    !(WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG) || get_side_verts(corners, seg, side) != 4)
		return 0;
	wall = Segments[seg].sides[side].wall_num;
	if (wall < 0 || wall >= Num_walls)
		return 0;
	trigger = wall_trigger_index(Walls[wall].trigger);
	if (trigger < 0 || trigger >= Num_triggers || Triggers[trigger].type != TT_OPEN_WALL ||
	    (Triggers[trigger].flags & ~TF_NO_MESSAGE) || Triggers[trigger].time > 0)
		return 0;
	return secret_area_passage_crossing(seg, side, radius, NULL, NULL, start_xyz, finish_xyz, 0);
}
#endif

static int secret_area_position_occupiable_cached(
    int seg, const vms_vector *position, int radius)
{
	level_metadata_visibility_key key;
	level_metadata_visibility_entry *entry;
	unsigned long long hash;
	int result;

	if (!position || seg < 0 || seg >= Num_segments || radius <= 0)
		return 0;
	memset(&key, 0, sizeof(key));
	key.kind = LEVEL_METADATA_VISIBILITY_POSITION_OCCUPIABLE;
	key.from_seg = seg;
	key.from_pos[0] = position->x;
	key.from_pos[1] = position->y;
	key.from_pos[2] = position->z;
	key.clearance_radius = radius;
	/* Pose tests are cheaper and much more repetitive than collision rays. A
	 * collision here only loses a memoized result; it cannot change the answer. */
	if (!Level_metadata_occupiability_entries) {
		Level_metadata_occupiability_entries =
		    (level_metadata_visibility_entry *) calloc(
		        LEVEL_METADATA_OCCUPIABILITY_CACHE_CAPACITY,
		        sizeof(*Level_metadata_occupiability_entries));
		if (Level_metadata_occupiability_entries)
			level_metadata_visibility_note_memory(0);
	}
	if (!Level_metadata_occupiability_entries)
		return secret_area_position_occupiable(seg, position, radius);
	hash = level_metadata_visibility_hash_key(&key);
	entry = &Level_metadata_occupiability_entries[hash & (LEVEL_METADATA_OCCUPIABILITY_CACHE_CAPACITY - 1)];
	if (entry->used && entry->hash == hash &&
	    level_metadata_visibility_key_equal(&entry->key, &key))
		return entry->result != 0;
	result = secret_area_position_occupiable(seg, position, radius);
	entry->used = 1;
	entry->hash = hash;
	entry->key = key;
	entry->result = result != 0;
	return result;
}

static int secret_area_side_clearance_radius(void *user, int seg, int side)
{
	(void) user;
	if (seg < 0 || seg >= Num_segments ||
	    seg >= LEVEL_METADATA_MAX_SEGMENTS || side < 0 ||
	    side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	return Level_metadata_side_clearance[seg][side];
}

static int secret_area_player_radius(void)
{
	int objnum;
	int local_objnum = Players[Player_num].objnum;
	int model_num = Player_ship ? Player_ship->model_num : -1;

	/* Physics sweeps the local player's collision object. A replacement ship
	 * model can have a different bounding radius from the loaded ship. */
	if (local_objnum >= 0 && local_objnum <= Highest_object_index &&
	    ConsoleObject == &Objects[local_objnum] && ConsoleObject->type == OBJ_PLAYER &&
	    ConsoleObject->size > 0)
		return ConsoleObject->size;

	if (model_num >= 0 && model_num < N_polygon_models &&
	    Polygon_models[model_num].rad > 0)
		return Polygon_models[model_num].rad;

	if (local_objnum >= 0 && local_objnum <= Highest_object_index &&
	    (Objects[local_objnum].type == OBJ_PLAYER ||
	     Objects[local_objnum].type == OBJ_GHOST) &&
	    Objects[local_objnum].size > 0)
		return Objects[local_objnum].size;
	for (objnum = 0; objnum <= Highest_object_index; ++objnum)
		if ((Objects[objnum].type == OBJ_PLAYER ||
		     Objects[objnum].type == OBJ_GHOST) &&
		    Objects[objnum].size > 0)
			return Objects[objnum].size;
	return 0;
}

int level_metadata_player_radius_current(void)
{
	return secret_area_player_radius();
}

int level_metadata_segment_clearance_current(int segment)
{
	return Level_metadata_topology_valid && segment >= 0 &&
	               segment < Level_metadata_topology_num_segments
	           ? Level_metadata_segment_clearance[segment]
	           : 0;
}

static int secret_area_navigator_radius(int start_objnum)
{
	int objnum;

	if (start_objnum >= 0 && start_objnum <= Highest_object_index &&
	    Objects[start_objnum].size > 0)
		return Objects[start_objnum].size;
#ifdef DXX_BUILD_DESCENT_II
	for (objnum = 0; objnum <= Highest_object_index; ++objnum)
		if (Objects[objnum].type == OBJ_ROBOT &&
		    Objects[objnum].id >= 0 && Objects[objnum].id < N_robot_types &&
		    Robot_info[Objects[objnum].id].companion &&
		    Objects[objnum].size > 0)
			return Objects[objnum].size;
#else
	(void) objnum;
#endif
	return secret_area_player_radius();
}

#ifdef DXX_XL_RUNTIME
static int secret_area_side_entry_rule(void *user, int seg, int side)
{
	const level_metadata_game_context *context = (const level_metadata_game_context *) user;
	const int actor = context->start_objnum;
	return xl_route_entry_rule(actor < 0 ? Players[Player_num].objnum : actor, seg, side);
}

static int secret_area_player_side_entry_rule(void *user, int seg, int side)
{
	(void) user;
	return xl_route_entry_rule(Players[Player_num].objnum, seg, side);
}
#endif

static int secret_area_side_is_hard_blocked(void *user, int seg, int side)
{
#ifdef DXX_BUILD_DESCENT_II
	level_metadata_game_context *context = (level_metadata_game_context *) user;
	int objnum;
	int wall_num;
	object *objp;

	if (!context ||
	    seg < 0 || seg >= Num_segments ||
	    side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	objnum = context->start_objnum;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	objp = &Objects[objnum];
	if (objp->type != OBJ_ROBOT || !Robot_info[objp->id].companion)
		return 0;
	wall_num = Segments[seg].sides[side].wall_num;
	if (!secret_area_wall_index_valid(wall_num) ||
	    !(Walls[wall_num].flags & WALL_BUDDY_PROOF))
		return 0;
	if (WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG)
		return 0;
	/* The closing midpoint already revoked passage and notified the
	 * route. A buddy-proof door now needs the player again, even before
	 * the last texture frame changes its state to closed. */
	if (Walls[wall_num].type == WALL_DOOR && Walls[wall_num].state == WALL_DOOR_CLOSING)
		return 1;
	return !ai_door_is_openable(objp, &Segments[seg], side);
#else
	(void) user;
	(void) seg;
	(void) side;
	return 0;
#endif
}

static int secret_area_side_is_control_center_link(void *user, int seg, int side)
{
	int i;

	(void) user;
	if (!control_center_triggers_are_valid(&ControlCenterTriggers, Highest_segment_index))
		return 0;
	for (i = 0; i < ControlCenterTriggers.num_links; ++i)
		if (ControlCenterTriggers.seg[i] == seg && ControlCenterTriggers.side[i] == side) {
			const int wall_num = Segments[seg].sides[side].wall_num;
			/* Reactor links call wall_toggle in both engines. It opens doors
			 * and destroys blastable walls, but leaves closed/grate walls intact */
			return secret_area_wall_index_valid(wall_num) &&
			       (Walls[wall_num].type == WALL_DOOR ||
			        Walls[wall_num].type == WALL_BLASTABLE);
		}
	return 0;
}

static int secret_area_wall_num(void *user, int seg, int side)
{
	(void) user;
	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return -1;
	return secret_area_wall_index_valid(Segments[seg].sides[side].wall_num) ? Segments[seg].sides[side].wall_num : -1;
}

static int secret_area_wall_segment(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return -1;
	return Walls[wall_num].segnum;
}

static int secret_area_wall_side(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return -1;
	return Walls[wall_num].sidenum;
}

static int secret_area_wall_type(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return WALL_NORMAL;
	return Walls[wall_num].type;
}

static int secret_area_wall_flags(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return 0;
	return Walls[wall_num].flags;
}

static int secret_area_wall_can_be_damaged(void *user, int wall_num)
{
	(void) user;
	/* Damage ends before the opening animation makes a wall flyable. */
	return secret_area_wall_index_valid(wall_num) && Walls[wall_num].type == WALL_BLASTABLE &&
	       !(Walls[wall_num].flags & WALL_BLASTED) && Walls[wall_num].hps >= 0;
}

static int secret_area_wall_is_opening(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return 0;
#ifdef DXX_BUILD_DESCENT_II
	return Walls[wall_num].state == WALL_DOOR_OPENING ||
	       Walls[wall_num].state == WALL_DOOR_CLOAKING;
#else
	return Walls[wall_num].state == WALL_DOOR_OPENING;
#endif
}

static int secret_area_wall_keys(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return KEY_NONE;
	return Walls[wall_num].keys;
}

static int secret_area_wall_trigger(void *user, int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return -1;
	return wall_trigger_index(Walls[wall_num].trigger);
}

static int secret_area_wall_clip_flags(void *user, int wall_num)
{
	int clip_num;

	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return 0;
	clip_num = Walls[wall_num].clip_num;
	if (clip_num < 0 || clip_num >= Num_wall_anims)
		return 0;
	return WallAnims[clip_num].flags;
}

static int secret_area_wall_is_restoring(void *user, int wall_num)
{
	(void) user;
#ifdef DXX_BUILD_DESCENT_II
	return secret_area_wall_index_valid(wall_num) &&
	       Walls[wall_num].state == WALL_DOOR_DECLOAKING;
#else
	(void) wall_num;
	return 0;
#endif
}

static int secret_area_wall_is_shootable_trigger(void *user, int wall_num)
{
	int seg;
	int side;
	int tm;
	int ec;

	(void) user;
	if (!secret_area_wall_index_valid(wall_num))
		return 0;
	seg = Walls[wall_num].segnum;
	side = Walls[wall_num].sidenum;
	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	tm = Segments[seg].sides[side].tmap_num2;
	if (tm == 0)
		return 0;
	tm &= 0x3fff;
	if (tm < 0 || tm >= MAX_TEXTURES)
		return 0;
	ec = TmapInfo[tm].eclip_num;
	if (ec >= 0 &&
	    ec < Num_effects &&
	    ec < MAX_EFFECTS &&
	    Effects[ec].dest_bm_num != -1 &&
	    (Effects[ec].flags & EF_ONE_SHOT) == 0)
		return 1;
#ifdef DXX_BUILD_DESCENT_II
	if (ec == -1 && TmapInfo[tm].destroyed != -1)
		return 1;
#endif
	return 0;
}

static int secret_area_segment_special(void *user, int seg)
{
	(void) user;
	if (seg < 0 || seg >= Num_segments)
		return SEGMENT_IS_NOTHING;
#ifdef DXX_BUILD_DESCENT_II
	return Segment2s[seg].special;
#else
	return Segments[seg].special;
#endif
}

static int secret_area_segment_center(void *user, int seg, int xyz[3])
{
	vms_vector center;

	(void) user;
	if (seg < 0 || seg >= Num_segments || !xyz)
		return 0;
	if (Level_metadata_topology_valid && seg < Level_metadata_topology_num_segments)
		center = Level_metadata_segment_centers[seg];
	else
		compute_segment_center(&center, &Segments[seg]);
	xyz[0] = center.x;
	xyz[1] = center.y;
	xyz[2] = center.z;
	return 1;
}

static int secret_area_segment_vertex(void *user, int seg, int index, int xyz[3])
{
	int vertex;

	(void) user;
	if (seg < 0 || seg >= Num_segments || index < 0 || index >= MAX_VERTICES_PER_SEGMENT || !xyz)
		return 0;
	vertex = Segments[seg].verts[index];
	if (vertex < 0 || vertex >= Num_vertices)
		return 0;
	xyz[0] = Vertices[vertex].x;
	xyz[1] = Vertices[vertex].y;
	xyz[2] = Vertices[vertex].z;
	return 1;
}

static int secret_area_side_center(void *user, int seg, int side, int xyz[3])
{
	vms_vector center;

	(void) user;
	if (seg < 0 || seg >= Num_segments ||
	    side < 0 || side >= MAX_SIDES_PER_SEGMENT || !xyz)
		return 0;
	compute_center_point_on_side(&center, &Segments[seg], side);
	xyz[0] = center.x;
	xyz[1] = center.y;
	xyz[2] = center.z;
	return 1;
}

static int secret_area_object_start(int objnum, int *seg, int xyz[3])
{
	if (objnum < 0 || objnum > Highest_object_index || Objects[objnum].type == OBJ_NONE)
		return 0;
	if (seg)
		*seg = Objects[objnum].segnum;
	if (xyz) {
		xyz[0] = Objects[objnum].pos.x;
		xyz[1] = Objects[objnum].pos.y;
		xyz[2] = Objects[objnum].pos.z;
	}
	return 1;
}

static int secret_area_player_start(int *seg, int xyz[3])
{
	int objnum;
	int local_objnum = Players[Player_num].objnum;

	if (local_objnum >= 0 && local_objnum <= Highest_object_index &&
	    (Objects[local_objnum].type == OBJ_PLAYER || Objects[local_objnum].type == OBJ_GHOST))
		return secret_area_object_start(local_objnum, seg, xyz);

	for (objnum = 0; objnum <= Highest_object_index; ++objnum) {
		int type = Objects[objnum].type;
		if (type != OBJ_PLAYER && type != OBJ_GHOST)
			continue;
		return secret_area_object_start(objnum, seg, xyz);
	}
	return 0;
}

static int secret_area_metadata_start(void *user, int *seg, int xyz[3])
{
	const level_metadata_game_context *context = (const level_metadata_game_context *) user;

	if (context && secret_area_object_start(context->start_objnum, seg, xyz))
		return 1;
	return secret_area_player_start(seg, xyz);
}

static int secret_area_current_key_mask(void)
{
	int key_player = Player_num;
	int flags;
	int key_mask = 0;
#if defined(NETWORK) && defined(DXX_BUILD_DESCENT_II)
	if ((Game_mode & GM_MULTI_COOP) &&
	    Escort_owner_player >= 0 && Escort_owner_player < MAX_PLAYERS &&
	    Players[Escort_owner_player].connected == CONNECT_PLAYING)
		key_player = Escort_owner_player;
#endif
	flags = Players[key_player].flags;
	if (flags & PLAYER_FLAGS_BLUE_KEY)
		key_mask |= LEVEL_METADATA_KEY_MASK_BLUE;
	if (flags & PLAYER_FLAGS_RED_KEY)
		key_mask |= LEVEL_METADATA_KEY_MASK_RED;
	if (flags & PLAYER_FLAGS_GOLD_KEY)
		key_mask |= LEVEL_METADATA_KEY_MASK_GOLD;
	return key_mask;
}

static int secret_area_start_position(void *user, int xyz[3])
{
	if (!xyz)
		return 0;
	if (secret_area_metadata_start(user, NULL, xyz))
		return 1;
	xyz[0] = Player_init[Player_num].pos.x;
	xyz[1] = Player_init[Player_num].pos.y;
	xyz[2] = Player_init[Player_num].pos.z;
	return 1;
}

static int secret_area_energy_center_group_distance(void)
{
	const char *value = getenv("DXX_ENERGY_CENTER_GROUP_DISTANCE");
	int distance;

	if (!value || !*value)
		return LEVEL_METADATA_DEFAULT_ENERGY_CENTER_GROUP_DISTANCE;
	distance = atoi(value);
	return distance > 0 ? distance : LEVEL_METADATA_DEFAULT_ENERGY_CENTER_GROUP_DISTANCE;
}

static int secret_area_object_count(void *user)
{
	(void) user;
	/* Object slots are sparse after deletion; num_objects is not an index bound */
	return Highest_object_index + 1;
}

static int secret_area_object_segment(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index || Objects[objnum].type == OBJ_NONE)
		return -1;
	return Objects[objnum].segnum;
}

static int secret_area_object_type(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return OBJ_NONE;
	return Objects[objnum].type;
}

static int secret_area_object_id(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return -1;
	return Objects[objnum].id;
}

static int secret_area_object_flags(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	return Objects[objnum].flags;
}

/* Placed contents take precedence in the native death handler. Without
 * placed contents a probability of 16 out of 16 guarantees at least one
 * configured item, irrespective of the count roll. */
int level_metadata_guaranteed_definition_powerup(int objnum)
{
	if (objnum < 0 || objnum > Highest_object_index || (Game_mode & GM_MULTI))
		return -1;
	const object *robot = &Objects[objnum];
	if (robot->type != OBJ_ROBOT || robot->contains_count > 0 || robot->id >= N_robot_types || robot->id >= MAX_ROBOT_TYPES ||
	    (robot->flags & (OF_SHOULD_BE_DEAD | OF_EXPLODING)))
		return -1;
	const robot_info *definition = &Robot_info[robot->id];
	if (definition->contains_type != OBJ_POWERUP || definition->contains_count <= 0 ||
	    definition->contains_prob != 16)
		return -1;
	return definition->contains_id;
}

int level_metadata_guaranteed_definition_key(int objnum)
{
	const int powerup = level_metadata_guaranteed_definition_powerup(objnum);
	return (powerup == POW_KEY_BLUE || powerup == POW_KEY_GOLD || powerup == POW_KEY_RED) ? powerup : -1;
}

static int secret_area_object_contains_type(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return OBJ_NONE;
	return level_metadata_guaranteed_definition_key(objnum) >= 0 ? OBJ_POWERUP : Objects[objnum].contains_type;
}

static int secret_area_object_contains_id(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return -1;
	const int key = level_metadata_guaranteed_definition_key(objnum);
	return key >= 0 ? key : Objects[objnum].contains_id;
}

static int secret_area_object_contains_count(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	return level_metadata_guaranteed_definition_key(objnum) >= 0 ? 1 : Objects[objnum].contains_count;
}

/* A loose key can be collected across an open portal with the ship center
 * still in the adjacent room. Check both the hull approach and the exact
 * portal the contact crosses, without relaxing passage clearance. */
static int secret_area_loose_key_contact(void *user, int objnum, int room, int xyz[3])
{
	(void) user;
	if (!xyz || objnum < 0 || objnum > Highest_object_index || room < 0 || room >= Num_segments)
		return 0;
	const object *key = &Objects[objnum];
	const int dest = key->segnum;
	const int player = Players[Player_num].objnum;
	if (player < 0 || player > Highest_object_index || Objects[player].type != OBJ_PLAYER)
		return 0;
	const fix radius = secret_area_player_radius();
	if (key->type != OBJ_POWERUP || (key->flags & OF_SHOULD_BE_DEAD) || (key->id != POW_KEY_BLUE && key->id != POW_KEY_RED && key->id != POW_KEY_GOLD) || key->size <= 0 || radius <= 0 || dest < 0 || dest >= Num_segments)
		return 0;
	const int side = find_connect_side(&Segments[dest], &Segments[room]);
	const int reverse = find_connect_side(&Segments[room], &Segments[dest]);
	if (side < 0 || reverse < 0 || Segments[room].sides[side].wall_num >= 0 ||
	    Segments[dest].sides[reverse].wall_num >= 0)
		return 0;
	vms_vector center, face, key_position = key->pos;
	compute_segment_center(&center, &Segments[room]);
	compute_center_point_on_side(&face, &Segments[room], side);
	for (int sample = 0; sample < 6; ++sample) {
		vms_vector anchor = center;
		if (sample == 1)
			anchor = face;
		if (sample >= 2) {
			const vms_vector *vertex = &Vertices[Segments[room].verts[Side_to_verts[side][sample - 2]]];
			vm_vec_avg(&anchor, &center, vertex);
		}
		vms_vector outward;
		if (!vm_vec_normalized_dir(&outward, &anchor, &key_position))
			continue;
		for (int fraction = 0; fraction <= 15; ++fraction) {
			vms_vector point;
			vm_vec_scale_add(&point, &key->pos, &outward, fixmul(radius + key->size, fraction * (F1_0 / 16)));
			if (find_point_seg(&point, room) != room || vm_vec_dist(&point, &key->pos) >= radius + key->size)
				continue;
			fvi_query sweep = { 0 };
			fvi_info hit;
			sweep.p0 = &center;
			sweep.p1 = &point;
			sweep.startseg = room;
			sweep.thisobjnum = -1;
			sweep.rad = radius;
			sweep.flags = FQ_GET_SEGLIST;
			if (!level_metadata_analysis_consume_fvi())
				return -1;
			if (find_vector_intersection(&sweep, &hit) != HIT_NONE || hit.hit_seg != room || hit.n_segs != 1)
				continue;
			/* The key must be the first actual contact on this full-size approach. */
			fvi_query pickup = sweep;
			pickup.thisobjnum = player;
			pickup.flags = FQ_CHECK_OBJS;
			if (!level_metadata_analysis_consume_fvi())
				return -1;
			if (find_vector_intersection(&pickup, &hit) != HIT_OBJECT || hit.hit_object != objnum)
				continue;
			sweep.p0 = &point;
			sweep.p1 = &key_position;
			sweep.rad = 0;
			if (!level_metadata_analysis_consume_fvi())
				return -1;
			if (find_vector_intersection(&sweep, &hit) != HIT_NONE || hit.seglist[0] != room)
				continue;
			/* Authored rooms can overlap. A loose key assigned to the
			 * neighboring room can physically occupy this room as well. */
			const int same_room = hit.hit_seg == room && hit.n_segs == 1 &&
			                      !get_seg_masks(&key->pos, room, 0, __FILE__, __LINE__).centermask;
			const int crosses_portal = hit.hit_seg == dest && hit.n_segs == 2 &&
			                           hit.seglist[1] == dest;
			if (!same_room && !crosses_portal)
				continue;
			xyz[0] = point.x;
			xyz[1] = point.y;
			xyz[2] = point.z;
			return 1;
		}
	}
	return 0;
}

static int secret_area_object_position(void *user, int objnum, int xyz[3])
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index || !xyz)
		return 0;
	xyz[0] = Objects[objnum].pos.x;
	xyz[1] = Objects[objnum].pos.y;
	xyz[2] = Objects[objnum].pos.z;
	return 1;
}

#ifdef DXX_XL_RUNTIME
static int secret_area_contact_transport_destination(void *user, int wall)
{
	(void) user;
	return xl_route_scan_contact_destination(wall);
}

static int secret_area_door_station_mode(void *user, int root)
{
	(void) user;
	return xl_route_door_station_mode(root);
}

static int secret_area_recurring_firing_windows(void *user, int root, int *milliseconds, int count)
{
	(void) user;
	return xl_route_recurring_firing_windows(root, milliseconds, count);
}

static int secret_area_robot_placements(void *user, int owner, int *segments, int capacity)
{
	(void) user;
	return xl_route_robot_placements(owner, segments, capacity);
}

static int secret_area_contact_master_transport_trigger(void *user, int wall, int *opening, int *disabled, unsigned char *avoid, int count)
{
	(void) user;
	return xl_route_contact_master_transport_trigger(wall, opening, disabled, avoid, count);
}

static int secret_area_trigger_is_pending(void *user, int trigger_num)
{
	(void) user;
	return xl_route_trigger_pending(trigger_num);
}

static int secret_area_master_opening_child(void *user, int root)
{
	(void) user;
	return xl_route_master_opening_child(root);
}

static int secret_area_transport_opening_child(void *user, int root)
{
	(void) user;
	return xl_route_transport_opening_child(root);
}

static int secret_area_timed_contact_opening_child(void *user, int root, int *pending)
{
	(void) user;
	return xl_route_timed_contact_opening_child(root, pending);
}

static int secret_area_visit_level_objectives(void *user, void (*visit)(void *, int), void *context)
{
	(void) user;
	return xl_visit_level_objectives(visit, context);
}

static void secret_area_visit_object_removal_openings(void *user, void (*visit)(void *, int, int, int), void *context)
{
	(void) user;
	xl_visit_object_removal_openings(visit, context);
}

static int secret_area_robot_removal_countdown_seconds(void *user, int owner)
{
	(void) user;
	return xl_route_robot_removal_countdown(owner);
}
#endif

static int secret_area_object_is_boss(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	if (Objects[objnum].type != OBJ_ROBOT)
		return 0;
	if (Objects[objnum].id < 0 || Objects[objnum].id >= N_robot_types)
		return 0;
	return Robot_info[Objects[objnum].id].boss_flag != 0;
}

#ifdef DXX_XL_RUNTIME
static void secret_area_visit_counted_gate_openings(void *user, void (*visit)(void *, int, int, int, const int *, int), void *context)
{
	(void) user;
	xl_visit_counted_gate_openings(visit, context);
}
#endif

static int secret_area_object_is_fleeing(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	return Objects[objnum].type == OBJ_ROBOT &&
	       Objects[objnum].ctype.ai_info.behavior == AIB_RUN_FROM;
}

#ifdef DXX_BUILD_DESCENT_II
static int secret_area_object_is_companion(void *user, int objnum)
{
	(void) user;
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	if (Objects[objnum].type != OBJ_ROBOT)
		return 0;
	if (Objects[objnum].id < 0 || Objects[objnum].id >= N_robot_types)
		return 0;
	return Robot_info[Objects[objnum].id].companion != 0;
}
#endif

static const char *secret_area_powerup_name(void *user, int id)
{
	(void) user;
#ifdef DXX_BUILD_DESCENT_II
	return secret_area_fallback_powerup_name(1, id);
#else
	return secret_area_fallback_powerup_name(0, id);
#endif
}

static int secret_area_side_has_exit_trigger(void *user, int seg, int side)
{
	int wall_num;
	int trigger_num;

	(void) user;
	wall_num = secret_area_wall_num(NULL, seg, side);
	if (!secret_area_wall_index_valid(wall_num))
		return 0;
	trigger_num = wall_trigger_index(Walls[wall_num].trigger);
	if (trigger_num < 0 || trigger_num >= Num_triggers)
		return 0;
	return trigger_exit_flags(trigger_num) != 0;
}

static int level_metadata_fvi_segment_chain_valid(
    const fvi_info *hit_data,
    int start_seg,
    int target_seg)
{
	int index;

	if (!hit_data || hit_data->n_segs <= 0 ||
	    hit_data->seglist[0] != start_seg ||
	    (target_seg >= 0 &&
	     hit_data->seglist[hit_data->n_segs - 1] != target_seg))
		return 0;
	for (index = 0; index + 1 < hit_data->n_segs; ++index) {
		int side;

		if (hit_data->seglist[index] < 0 ||
		    hit_data->seglist[index] >= Num_segments ||
		    hit_data->seglist[index + 1] < 0 ||
		    hit_data->seglist[index + 1] >= Num_segments)
			return 0;
		for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side)
			if (Segments[hit_data->seglist[index]].children[side] ==
			    hit_data->seglist[index + 1])
				break;
		if (side == MAX_SIDES_PER_SEGMENT)
			return 0;
	}
	return 1;
}

static int level_metadata_fvi_segmented_visibility(
    const vms_vector *from,
    int start_seg,
    const vms_vector *target,
    int target_seg,
    int target_wall_seg,
    int target_wall_side,
    fix radius, fix max_span, int require_wall_impact)
{
	fix distance;
	int chunks;
	int chunk;
	int current_seg = start_seg;
	vms_vector current;

	if (!from || !target || start_seg < 0 || start_seg >= Num_segments ||
	    target_seg < 0 || target_seg >= Num_segments)
		return 0;
	current = *from;
	{
		vms_vector distance_target = *target;
		distance = vm_vec_dist_quick(&current, &distance_target);
	}
	chunks = distance / max_span + 1;
	for (chunk = 1; chunk <= chunks; ++chunk) {
		fvi_info hit_data;
		fvi_query query;
		vms_vector endpoint;
		int endpoint_seg;
		int fate;

		endpoint.x = from->x +
		             (fix) (((long long) target->x - from->x) * chunk /
		                    chunks);
		endpoint.y = from->y +
		             (fix) (((long long) target->y - from->y) * chunk /
		                    chunks);
		endpoint.z = from->z +
		             (fix) (((long long) target->z - from->z) * chunk /
		                    chunks);
		memset(&query, 0, sizeof(query));
		memset(&hit_data, 0, sizeof(hit_data));
		query.p0 = &current;
		query.p1 = &endpoint;
		query.startseg = current_seg;
		query.rad = radius;
		query.thisobjnum = -1;
		query.flags =
		    (target_wall_seg >= 0 ? FQ_TRANSPOINT : FQ_TRANSWALL) |
		    FQ_GET_SEGLIST;
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		fate = find_vector_intersection(&query, &hit_data);
		if (require_wall_impact && fate == HIT_WALL &&
		    hit_data.hit_side_seg == target_wall_seg && hit_data.hit_side == target_wall_side)
			return 1;
		if (fate == HIT_NONE)
			endpoint_seg = hit_data.hit_seg;
		else if (
		    chunk == chunks && fate == HIT_WALL &&
		    hit_data.hit_side_seg == target_wall_seg &&
		    hit_data.hit_side == target_wall_side)
			endpoint_seg = target_wall_seg;
		else {
			return 0;
		}
		if (endpoint_seg < 0 || endpoint_seg >= Num_segments ||
		    !level_metadata_fvi_segment_chain_valid(
		        &hit_data, current_seg, endpoint_seg)) {
			return 0;
		}
		if (chunk == chunks)
			return !require_wall_impact && endpoint_seg == target_seg;
		current = endpoint;
		current_seg = endpoint_seg;
	}
	return 0;
}

static int level_metadata_fvi_visibility_credible(
    const fvi_info *hit_data,
    const vms_vector *from,
    int start_seg,
    const vms_vector *target,
    int target_seg,
    int target_wall_seg,
    int target_wall_side,
    fix radius)
{
	/* A ray ending on an open switch face can finish in its adjoining segment */
	if (target_wall_seg >= 0 && target_wall_seg < Num_segments &&
	    target_wall_side >= 0 && target_wall_side < MAX_SIDES_PER_SEGMENT &&
	    Segments[target_wall_seg].children[target_wall_side] >= 0 &&
	    hit_data && hit_data->n_segs >= 2 &&
	    hit_data->seglist[hit_data->n_segs - 2] == target_wall_seg &&
	    level_metadata_fvi_segment_chain_valid(
	        hit_data, start_seg,
	        Segments[target_wall_seg].children[target_wall_side]))
		return 1;
	if (level_metadata_fvi_segment_chain_valid(
	        hit_data, start_seg, target_seg) ||
	    level_metadata_fvi_segmented_visibility(
	        from, start_seg, target, target_seg, target_wall_seg,
	        target_wall_side, radius, LEVEL_METADATA_FVI_CONFIRM_SPAN, 0))
		return 1;
	return 0;
}

static int secret_area_laser_hits_reactor(object *ship, int reactor, int weapon, vms_vector *aim, int64_t range)
{
	vms_vector direction;
	const fix distance = vm_vec_normalized_dir(&direction, aim, &ship->pos);
	if (!distance || distance >= range) return 0;
	vm_vector_2_matrix(&ship->orient, &direction, NULL, NULL);
	vms_matrix inverse;
	vm_copy_transpose_matrix(&inverse, &ship->orient);
	for (int gun = 0; gun < 2; ++gun) {
		vms_vector point = Player_ship->gun_points[gun], offset, muzzle, end;
#if defined(DXX_XL_RUNTIME) && defined(DXX_BUILD_DESCENT_II)
		xl_model_gun_point(ship, gun, &point);
#endif
		vm_vec_rotate(&offset, &point, &inverse);
		vm_vec_add(&muzzle, &ship->pos, &offset);
		fvi_query q = { 0 };
		fvi_info hit = { 0 };
		q.p0 = &ship->pos;
		q.p1 = &muzzle;
		q.startseg = ship->segnum;
		q.thisobjnum = Players[Player_num].objnum;
		q.rad = 0x10;
		q.flags = FQ_CHECK_OBJS;
#ifdef DXX_BUILD_DESCENT_II
		q.flags |= FQ_IGNORE_POWERUPS;
#endif
		if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg < 0) continue;
		q.p0 = &muzzle;
		q.startseg = hit.hit_seg;
		vm_vec_scale_add(&end, &muzzle, &direction, vm_vec_dist(&muzzle, aim) + Objects[reactor].size);
		q.p1 = &end;
		q.rad = level_metadata_get_weapon_projectile_radius(weapon);
		q.flags |= FQ_TRANSPOINT;
		if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&q, &hit) != HIT_OBJECT ||
		    hit.hit_object != reactor) continue;
		/* A long collision query can traverse a narrow seam that a moving laser hits.
		 * Check the approach in short increments from the actual gun muzzle. */
		vms_vector from = muzzle;
		const fix distance_to_core = vm_vec_dist(&muzzle, &end);
		for (fix left = distance_to_core; left > 0; left -= i2f(4)) {
			vms_vector next;
			vm_vec_scale_add(&next, &from, &direction, left < i2f(4) ? left : i2f(4));
			q.p0 = &from;
			q.p1 = &next;
			if (!level_metadata_analysis_consume_fvi()) return 0;
			const int fate = find_vector_intersection(&q, &hit);
			if (fate == HIT_OBJECT && hit.hit_object == reactor && vm_vec_dist(&muzzle, &hit.hit_pnt) < range) return 1;
			if (fate != HIT_NONE || hit.hit_seg < 0) break;
			from = next;
			q.startseg = hit.hit_seg;
		}
	}
	return 0;
}

/* Zero means that a single confirmed barrel cannot finish the core.
 * The one-based weapon ID is also a cheap live dependency token. */
static int secret_area_reactor_laser(int reactor, int start_loadout)
{
	const int level = start_loadout ? 0 : Players[Player_num].laser_level;
	const fix energy = start_loadout ? INITIAL_ENERGY : Players[Player_num].energy;
	int weapon = LASER_ID_L1 + level;
#ifdef DXX_BUILD_DESCENT_II
	if (!Current_mission || level < 0 || level > MAX_SUPER_LASER_LEVEL) return 0;
	if (level > MAX_LASER_LEVEL) weapon = SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
#endif
	if (level < 0 || weapon < 0 || weapon >= N_weapon_types || LASER_ID_L1 >= N_weapon_types)
		return 0;
	const fix damage = Weapon_info[weapon].strength[Difficulty_level];
	fix energy_per_volley = Weapon_info[LASER_ID_L1].energy_usage;
	if (damage <= 0 || energy_per_volley < 0 || Weapon_info[weapon].speed[Difficulty_level] <= 0)
		return 0;
	if (Difficulty_level < 2)
		energy_per_volley = fixmul(energy_per_volley, i2f(Difficulty_level + 2) / 4);
	/* One confirmed barrel must be able to pay for every hit needed to destroy the core. */
	if (energy < (int64_t) energy_per_volley * (Objects[reactor].shields / damage + 1LL))
		return 0;
	return weapon + 1;
}

#ifdef DXX_BUILD_DESCENT_II
const level_metadata_route_step *level_metadata_station_reactor_step(int staged)
{
	const level_metadata_state *state = &Level_metadata_canonical_state;
	const int index = staged ? Level_metadata_canonical_reactor : 1;
	if (state->route_status != LEVEL_METADATA_ROUTE_OK || state->route_step_count < 3 ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS || index <= 0 || index >= state->route_step_count ||
	    state->route_steps[index].kind != LEVEL_METADATA_ROUTE_REACTOR)
		return NULL;
	return &state->route_steps[index];
}

const level_metadata_route_step *level_metadata_hostage_boss_step(void)
{
	const level_metadata_state *state = &Level_metadata_canonical_state;
	const int index = Level_metadata_canonical_boss;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return NULL;
#endif
	if (state->route_status != LEVEL_METADATA_ROUTE_OK || state->route_step_count < 3 ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS || index <= 0 || index >= state->route_step_count)
		return NULL;
	return &state->route_steps[index];
}

/* The engine destroys a reactor after a hit takes its shields below zero. */
int level_metadata_station_reactor_laser(const level_metadata_route_step *step)
{
	if (!step || Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	const int owner = step->key_carrier_objnum;
	if (step->kind != LEVEL_METADATA_ROUTE_REACTOR || owner < 0 || owner > Highest_object_index ||
	    Objects[owner].type != OBJ_CNTRLCEN || Objects[owner].shields < 0 || (Objects[owner].flags & OF_SHOULD_BE_DEAD))
		return 0;
	return secret_area_reactor_laser(owner, 0);
}

/* Recheck just the prepared emitter pose, never a new room-wide search. */
int level_metadata_station_reactor_hit(const level_metadata_route_step *step, unsigned char *observed)
{

	const int weapon = level_metadata_station_reactor_laser(step) - 1;
	if (weapon < 0 || !ConsoleObject || !Player_ship || !step->activation_pos_valid || !step->aim_pos_valid ||
	    (step != level_metadata_station_reactor_step(0) && step != level_metadata_station_reactor_step(1)))
		return 0;
	level_metadata_route_step pose = *step;
	pose.seg = step->path_terminal_segment;
	if (!level_metadata_prepared_pose_reachable(&pose, observed))
		return 0;
	object ship = *ConsoleObject;
	ship.segnum = pose.seg;
	memcpy(&ship.pos, pose.activation_pos, sizeof(ship.pos));
	vms_vector aim = { step->aim_pos[0], step->aim_pos[1], step->aim_pos[2] };
	const int64_t range = (int64_t) Weapon_info[weapon].speed[Difficulty_level] * Weapon_info[weapon].lifetime / F1_0;
	return secret_area_laser_hits_reactor(&ship, step->key_carrier_objnum, weapon, &aim, range);
}
#endif

/* A grate can hide the reactor center while exposing part of its collision volume.
 * Confirm the ship fits at the stance and a native laser from a real emitter hits the reactor. */
static int secret_area_reactor_shot_in_room(void *user, int room, int reactor, int stance[3], int aim[3])
{
	if (!ConsoleObject || !Player_ship || (Game_mode & GM_MULTI) || room < 0 || room >= Num_segments || reactor < 0 ||
	    reactor > Highest_object_index || Objects[reactor].type != OBJ_CNTRLCEN || Objects[reactor].size <= 0 ||
	    Objects[reactor].shields < 0 || (Objects[reactor].flags & OF_SHOULD_BE_DEAD) ||
	    Difficulty_level < 0 || Difficulty_level >= NDL || !stance || !aim) return 0;
	const level_metadata_game_context *context = (const level_metadata_game_context *) user;
	const int weapon = secret_area_reactor_laser(reactor, context && context->start_objnum < 0) - 1;
	if (weapon < 0) return 0;
	const int64_t range = (int64_t) Weapon_info[weapon].speed[Difficulty_level] * Weapon_info[weapon].lifetime / F1_0;
	object ship = *ConsoleObject;
	ship.segnum = room;
	vms_vector center;
	compute_segment_center(&center, &Segments[room]);
	const object *core = &Objects[reactor];
	vms_vector core_position = core->pos;
	if (vm_vec_dist_quick(&center, &core_position) > range + i2f(64)) return 0;
	for (int side = -1; side < MAX_SIDES_PER_SEGMENT + MAX_VERTICES_PER_SEGMENT; ++side) {
		ship.pos = center;
		if (side >= MAX_SIDES_PER_SEGMENT) {
			vm_vec_avg(&ship.pos, &center, &Vertices[Segments[room].verts[side - MAX_SIDES_PER_SEGMENT]]);
		} else if (side >= 0) {
			vms_vector face;
			compute_center_point_on_side(&face, &Segments[room], side);
			vm_vec_avg(&ship.pos, &center, &face);
		}
		if (find_point_seg(&ship.pos, room) != room || route_object_intersects_blocking_wall(&ship)) continue;
		fvi_query approach = { 0 };
		fvi_info hit = { 0 };
		approach.p0 = &center;
		approach.p1 = &ship.pos;
		approach.startseg = room;
		approach.rad = ship.size;
		approach.thisobjnum = Players[Player_num].objnum;
		if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&approach, &hit) != HIT_NONE || hit.hit_seg != room) continue;
		for (int x = -1; x <= 1; ++x)
			for (int y = -1; y <= 1; ++y)
				for (int z = -1; z <= 1; ++z) {
					if (Level_metadata_analysis_fvi_count >= Level_metadata_analysis_fvi_limit - Level_metadata_analysis_fvi_limit / 4) return 0;
					vms_vector target = core_position;
					target.x += x * (core->size / 2);
					target.y += y * (core->size / 2);
					target.z += z * (core->size / 2);
					if (!secret_area_laser_hits_reactor(&ship, reactor, weapon, &target, range)) continue;
					stance[0] = ship.pos.x;
					stance[1] = ship.pos.y;
					stance[2] = ship.pos.z;
					aim[0] = target.x;
					aim[1] = target.y;
					aim[2] = target.z;
					return 1;
				}
	}
	return 0;
}

static int secret_area_target_visible_from_position_uncached(
    int seg,
    const int from_pos[3],
    int target_seg,
    const int target_pos[3])
{
	fvi_info hit_data;
	fvi_query query;
	vms_vector from;
	vms_vector target;

	if (seg < 0 || seg >= Num_segments || target_seg < -1 ||
	    target_seg >= Num_segments || !from_pos || !target_pos)
		return 0;
	from.x = from_pos[0];
	from.y = from_pos[1];
	from.z = from_pos[2];
	target.x = target_pos[0];
	target.y = target_pos[1];
	target.z = target_pos[2];
	memset(&query, 0, sizeof(query));
	memset(&hit_data, 0, sizeof(hit_data));
	query.p0 = &from;
	query.p1 = &target;
	query.startseg = seg;
	query.rad = 0;
	query.thisobjnum = -1;
	query.flags = FQ_TRANSPOINT | FQ_GET_SEGLIST;
	if (!level_metadata_analysis_consume_fvi() ||
	    find_vector_intersection(&query, &hit_data) != HIT_NONE)
		return 0;
	return level_metadata_fvi_visibility_credible(
	    &hit_data, &from, seg, &target, target_seg, -1, -1, 0);
}

static int secret_area_planned_wall_passable(void *user, int seg, int side)
{
	const int wall_num = *(const int *) user;
	const int source_seg = Walls[wall_num].segnum;
	const int source_side = Walls[wall_num].sidenum;
	return (seg == source_seg && side == source_side) ||
	       (seg == Segments[source_seg].children[source_side] &&
	        Segments[seg].children[side] == source_seg);
}

static int secret_area_target_visible_with_wall_callback(
    int seg, const int from_pos[3], int target_seg, const int target_pos[3],
    int (*wall_is_passable)(void *user, int seg, int side), void *wall_user)
{
	fvi_info hit_data;
	fvi_query query;
	vms_vector from;
	vms_vector target;
	if (seg < 0 || seg >= Num_segments || target_seg < 0 || target_seg >= Num_segments ||
	    !from_pos || !target_pos)
		return 0;
	from.x = from_pos[0];
	from.y = from_pos[1];
	from.z = from_pos[2];
	target.x = target_pos[0];
	target.y = target_pos[1];
	target.z = target_pos[2];
	memset(&query, 0, sizeof(query));
	memset(&hit_data, 0, sizeof(hit_data));
	query.p0 = &from;
	query.p1 = &target;
	query.startseg = seg;
	query.thisobjnum = -1;
	query.flags = FQ_TRANSPOINT | FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
	query.wall_is_passable = wall_is_passable;
	query.wall_is_passable_user = wall_user;
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int fate = find_vector_intersection(&query, &hit_data);
	if (fate != HIT_NONE)
		return 0;
	return level_metadata_fvi_visibility_credible(
	    &hit_data, &from, seg, &target, target_seg, -1, -1, 0);
}

static int secret_area_target_visible_with_open_wall(
    void *user, int seg, const int from_pos[3], int target_seg,
    const int target_pos[3], int wall_num)
{
	(void) user;
	if (!secret_area_wall_index_valid(wall_num) ||
	    Walls[wall_num].segnum < 0 || Walls[wall_num].segnum >= Num_segments ||
	    Walls[wall_num].sidenum < 0 || Walls[wall_num].sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	return secret_area_target_visible_with_wall_callback(
	    seg, from_pos, target_seg, target_pos, secret_area_planned_wall_passable, &wall_num);
}

typedef struct secret_area_open_walls {
	const int *walls;
	int count;
} secret_area_open_walls;

static int secret_area_listed_wall_passable(void *user, int seg, int side)
{
	const secret_area_open_walls *open = (const secret_area_open_walls *) user;
	const int wall = secret_area_wall_num(NULL, seg, side);
	for (int i = 0; i < open->count; ++i)
		if (wall == open->walls[i])
			return 1;
	return 0;
}

static int secret_area_target_visible_with_open_walls(
    void *user, int seg, const int from_pos[3], int target_seg,
    const int target_pos[3], const int *walls, int wall_count)
{
	(void) user;
	/* Leave collision work for ordinary route recovery and certification. */
	if (Level_metadata_analysis_fvi_count >= Level_metadata_analysis_fvi_limit - Level_metadata_analysis_fvi_limit / 4 ||
	    seg < 0 || seg >= Num_segments || !from_pos || !walls || wall_count < 1)
		return 0;
	object probe = { 0 };
	probe.pos.x = from_pos[0];
	probe.pos.y = from_pos[1];
	probe.pos.z = from_pos[2];
	probe.segnum = seg;
	probe.size = secret_area_player_radius();
	if (find_point_seg(&probe.pos, seg) != seg || route_object_intersects_blocking_wall(&probe))
		return 0;
	secret_area_open_walls open = { walls, wall_count };
	return secret_area_target_visible_with_wall_callback(
	    seg, from_pos, target_seg, target_pos, secret_area_listed_wall_passable, &open);
}

#ifdef DXX_XL_RUNTIME
// From rest an aligned ship can accelerate the length of this straight
// corridor before the shutters close. Allow a full second for the native
// wall fade and another physics tick for trigger dispatch.
static int secret_area_chamber_departure(void *user, int landing, int contact_side, int exit_side)
{
	(void) user;
	if (landing < 0 || landing >= Num_segments || contact_side < 0 || contact_side >= 6 ||
	    exit_side < 0 || exit_side >= 6 || !Player_ship || Player_ship->mass <= 0 ||
	    Player_ship->drag <= 0 || Player_ship->drag >= F1_0 || Player_ship->max_thrust <= 0)
		return 0;
	const int contact = Segments[landing].sides[contact_side].wall_num;
	const int peer = Segments[landing].children[contact_side];
	if (!secret_area_wall_index_valid(contact) || peer < 0 || peer >= Num_segments ||
	    !(WALL_IS_DOORWAY(&Segments[landing], contact_side) & WID_FLY_FLAG))
		return 0;
	const int root = wall_trigger_index(Walls[contact].trigger);
	int opener = -1, milliseconds = 0;
	if (!xl_route_temporary_wall_opening(root, &opener, &milliseconds))
		return 0;
	const int outside = Segments[peer].children[exit_side];
	if (outside < 0 || outside >= Num_segments || outside == landing)
		return 0;
	const int side_back = find_connect_side(&Segments[peer], &Segments[outside]);
	if (side_back < 0)
		return 0;
	const int walls[] = { Segments[peer].sides[exit_side].wall_num, Segments[outside].sides[side_back].wall_num };
	int opened = 0;
	for (int i = 0; i < Triggers[opener].num_links; ++i)
		opened |= (Triggers[opener].seg[i] == peer && Triggers[opener].side[i] == exit_side) ||
		          (Triggers[opener].seg[i] == outside && Triggers[opener].side[i] == side_back);
	if (!opened || !secret_area_wall_index_valid(walls[0]) || !secret_area_wall_index_valid(walls[1]))
		return 0;
	vms_vector start, end;
	compute_segment_center(&start, &Segments[landing]);
	compute_segment_center(&end, &Segments[outside]);
	const fix radius = secret_area_player_radius();
	if (!secret_area_position_occupiable_cached(landing, &start, radius) ||
	    !secret_area_position_occupiable_cached(outside, &end, radius))
		return 0;
	secret_area_open_walls opening = { walls, 2 };
	fvi_query q = { 0 };
	q.p0 = &start;
	q.p1 = &end;
	q.startseg = landing;
	q.thisobjnum = -1;
	q.rad = radius;
	q.flags = FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
	q.wall_is_passable = secret_area_listed_wall_passable;
	q.wall_is_passable_user = &opening;
	fvi_info hit = { 0 };
	if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&q, &hit) != HIT_NONE ||
	    hit.hit_seg != outside || hit.n_segs != 3 || hit.seglist[0] != landing ||
	    hit.seglist[1] != peer || hit.seglist[2] != outside)
		return 0;
	const fix acceleration = fixdiv(Player_ship->max_thrust, Player_ship->mass);
	const fix drag = F1_0 - Player_ship->drag;
	const fix distance = vm_vec_dist(&start, &end);
	fix speed = 0;
	int64_t travelled = 0;
	const int ticks = ((milliseconds - 1000) * 64) / 1000 - 1;
	for (int tick = 0; tick < ticks && travelled < distance; ++tick) {
		if (speed > INT32_MAX - acceleration)
			return 0;
		speed = fixmul(speed + acceleration, drag);
		travelled += speed / 64;
	}
	return travelled >= distance;
}

static int secret_area_recurring_door_shot(void *user, int from, int doorway, int target, const int target_pos[3], int milliseconds)
{
	(void) user;
	if (from < 0 || from >= Num_segments || target < 0 || target >= Num_segments ||
	    doorway < 0 || doorway >= MAX_SIDES_PER_SEGMENT || Segments[from].children[doorway] != target ||
	    !target_pos || !Player_ship || !ConsoleObject || milliseconds <= 0 || Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	int reverse = find_connect_side(&Segments[from], &Segments[target]);
	if (reverse < 0)
		return 0;
	const int walls[] = { Segments[from].sides[doorway].wall_num, Segments[target].sides[reverse].wall_num };
	if (!secret_area_wall_index_valid(walls[0]) || !secret_area_wall_index_valid(walls[1]))
		return 0;
	secret_area_open_walls opening = { walls, 2 };
	object probe = *ConsoleObject;
	probe.segnum = from;
	compute_segment_center(&probe.pos, &Segments[from]);
	if (!secret_area_position_occupiable_cached(from, &probe.pos, secret_area_player_radius()))
		return 0;
	vms_vector end = { target_pos[0], target_pos[1], target_pos[2] }, direction;
	vm_vec_sub(&direction, &end, &probe.pos);
	if (!vm_vec_normalize(&direction))
		return 0;
	vm_vector_2_matrix(&probe.orient, &direction, NULL, NULL);
	vms_matrix transposed;
	vm_copy_transpose_matrix(&transposed, &probe.orient);
	int level = Players[Player_num].laser_level;
	const int id = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || id < 0 || id >= N_weapon_types)
		return 0;
	const weapon_info *laser = &Weapon_info[id];
	const fix radius = level_metadata_get_weapon_projectile_radius(id);
	if (laser->speedvar != 128 || laser->speed[Difficulty_level] <= 0 || radius <= 0)
		return 0;
	for (int gun = 0; gun < 2; ++gun) {
		vms_vector local = Player_ship->gun_points[gun], offset, muzzle;
		xl_model_gun_point(&probe, gun, &local);
		vm_vec_rotate(&offset, &local, &transposed);
		vm_vec_add(&muzzle, &probe.pos, &offset);
		if (find_point_seg(&muzzle, from) != from)
			continue;
		const fix duration = fixdiv(vm_vec_dist(&muzzle, &end), laser->speed[Difficulty_level]);
		if (duration < 0 || duration >= laser->lifetime ||
		    (int64_t) duration * 1000 >= (int64_t) milliseconds * F1_0)
			continue;
		fvi_query query = { 0 };
		query.p0 = &muzzle;
		query.p1 = &end;
		query.startseg = from;
		query.thisobjnum = -1;
		query.rad = radius;
		query.flags = FQ_TRANSPOINT | FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = secret_area_listed_wall_passable;
		query.wall_is_passable_user = &opening;
		fvi_info hit = { 0 };
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		if (find_vector_intersection(&query, &hit) == HIT_NONE &&
		    level_metadata_fvi_visibility_credible(&hit, &muzzle, from, &end, target, -1, -1, 0))
			return 1;
	}
	return 0;
}
#endif

int level_metadata_target_visible_from_position(
    int seg,
    const int from_pos[3],
    int target_seg,
    const int target_pos[3])
{
	level_metadata_visibility_key key;
	int result;

	if (seg < 0 || seg >= Num_segments || target_seg < -1 ||
	    target_seg >= Num_segments || !from_pos || !target_pos)
		return 0;
	memset(&key, 0, sizeof(key));
	key.kind = LEVEL_METADATA_VISIBILITY_TARGET_POSITION;
	key.from_seg = seg;
	memcpy(key.from_pos, from_pos, sizeof(key.from_pos));
	key.target_id = target_seg;
	memcpy(key.target_pos, target_pos, sizeof(key.target_pos));
	if (level_metadata_visibility_cache_lookup(&key, &result))
		return result;
	Level_metadata_visibility_summary.misses++;
	result = secret_area_target_visible_from_position_uncached(
	    seg, from_pos, target_seg, target_pos);
	level_metadata_visibility_cache_store(&key, result);
	return result;
}

#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
static int secret_area_force_field_face(int seg, int side)
{
	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	const int texture = Segments[seg].sides[side].tmap_num;
	return texture >= 0 && texture < NumTextures && (TmapInfo[texture].flags & TMI_FORCE_FIELD) != 0;
}

static int secret_area_reflected_laser_hits(int room, vms_vector muzzle, vms_vector direction,
                                            int reactor, fix width, fix remaining)
{
	for (int reflection = 0; reflection <= 16 && remaining > 0; ++reflection) {
		vms_vector end;
		vm_vec_scale_add(&end, &muzzle, &direction, remaining);
		fvi_query ray = { 0 };
		fvi_info hit = { 0 };
		ray.p0 = &muzzle;
		ray.p1 = &end;
		ray.startseg = room;
		ray.rad = width;
		ray.thisobjnum = Players[Player_num].objnum;
		ray.flags = FQ_CHECK_OBJS | FQ_TRANSPOINT | FQ_IGNORE_POWERUPS;
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		const int contact = find_vector_intersection(&ray, &hit);
		if (contact == HIT_OBJECT)
			return reflection > 0 && hit.hit_object == reactor;
		if (contact != HIT_WALL || hit.hit_side_seg < 0 || hit.hit_side < 0 ||
		    !secret_area_force_field_face(hit.hit_side_seg, hit.hit_side))
			return 0;
		const fix normal_speed = vm_vec_dot(&direction, &hit.hit_wallnorm);
		if (normal_speed >= 0)
			return 0;
		remaining -= vm_vec_dist(&muzzle, &hit.hit_pnt) + F1_0 / 32;
		vm_vec_scale_add2(&direction, &hit.hit_wallnorm, -2 * normal_speed);
		vm_vec_normalize(&direction);
		vm_vec_scale_add(&muzzle, &hit.hit_pnt, &direction, F1_0 / 32);
		room = find_point_seg(&muzzle, hit.hit_seg);
		if (room < 0)
			return 0;
	}
	return 0;
}

/* Energy weapons can reach a recessed control center through a force-field
 * passage too narrow for the ship. Retain the actual firing position. */
static int secret_area_reflected_reactor_firing_position(void *user, int segment, int reactor, int position[3])
{
	(void) user;
	if (!ConsoleObject || !Player_ship || reactor < 0 || reactor > Highest_object_index ||
	    Objects[reactor].type != OBJ_CNTRLCEN || (Objects[reactor].flags & OF_SHOULD_BE_DEAD) ||
	    Objects[reactor].shields < 0 || segment < 0 || segment >= Num_segments ||
	    Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	const object *core = &Objects[reactor];
	if (core->segnum < 0 || core->segnum >= Num_segments || core->size <= 0)
		return 0;
	int adjacent_field = 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT && !adjacent_field; ++side) {
		const int child = Segments[core->segnum].children[side];
		if (child >= 0 && child < Num_segments)
			for (int face = 0; face < MAX_SIDES_PER_SEGMENT; ++face)
				if (secret_area_force_field_face(child, face)) {
					adjacent_field = 1;
					break;
				}
	}
	if (!adjacent_field)
		return 0;
	const int level = Players[Player_num].laser_level;
	const int weapon = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || level > MAX_SUPER_LASER_LEVEL || weapon >= N_weapon_types ||
	    !Weapon_info[weapon].energy_usage || Weapon_info[weapon].speedvar != 128)
		return 0;
	const fix width = level_metadata_get_weapon_projectile_radius(weapon);
	const fix range = fixmul(Weapon_info[weapon].speed[Difficulty_level], Weapon_info[weapon].lifetime);
	if (width <= 0 || range <= 0)
		return 0;
	vms_vector center;
	compute_segment_center(&center, &Segments[segment]);
	if (vm_vec_dist_quick(&center, &core->pos) > (int64_t) core->size * 10)
		return 0;
	object probe = *ConsoleObject;
	probe.segnum = segment;
	probe.size = secret_area_player_radius();
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		if (Segments[segment].children[side] < 0 || !(WALL_IS_DOORWAY(&Segments[segment], side) & WID_FLY_FLAG))
			continue;
		vms_vector offset, direction;
		compute_center_point_on_side(&probe.pos, &Segments[segment], side);
		vm_vec_sub(&offset, &center, &probe.pos);
		vm_vec_scale_add2(&probe.pos, &offset, F1_0 / 16);
		if (find_point_seg(&probe.pos, segment) != segment || route_object_intersects_blocking_wall(&probe) ||
		    !vm_vec_normalized_dir(&direction, &core->pos, &probe.pos))
			continue;
		fvi_query leg = { 0 };
		fvi_info hit = { 0 };
		leg.p0 = &center;
		leg.p1 = &probe.pos;
		leg.startseg = segment;
		leg.rad = probe.size;
		leg.thisobjnum = Players[Player_num].objnum;
		if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&leg, &hit) != HIT_NONE || hit.hit_seg != segment)
			continue;
		vm_vector_2_matrix(&probe.orient, &direction, NULL, NULL);
		vms_matrix inverse;
		vm_copy_transpose_matrix(&inverse, &probe.orient);
		for (int gun = 0; gun < 2; ++gun) {
			vms_vector local = Player_ship->gun_points[gun], muzzle;
			xl_model_gun_point(&probe, gun, &local);
			vm_vec_rotate(&offset, &local, &inverse);
			vm_vec_add(&muzzle, &probe.pos, &offset);
			const int start = find_point_seg(&muzzle, segment);
			if (start < 0)
				continue;
			leg.p0 = &probe.pos;
			leg.p1 = &muzzle;
			leg.rad = 0x10;
			if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&leg, &hit) != HIT_NONE || hit.hit_seg != start)
				continue;
			if (secret_area_reflected_laser_hits(start, muzzle, direction, reactor, width, range < i2f(225) ? range : i2f(225))) {
				position[0] = probe.pos.x;
				position[1] = probe.pos.y;
				position[2] = probe.pos.z;
				return 1;
			}
		}
	}
	return 0;
}
#endif

static int secret_area_target_visible_from_segment(
    void *user,
    int seg,
    const int from_pos[3],
    int target_seg,
    const int target_pos[3])
{
	(void) user;
	return level_metadata_target_visible_from_position(
	    seg, from_pos, target_seg, target_pos);
}

typedef struct level_metadata_route_shot_context {
	int target_wall;
	int allow_transparency;
	int conditional_wall;
	int conditional_multiple;
	int first_blocker;
	int control_center_destroyed;
	int allow_linked_door;
} level_metadata_route_shot_context;

static int secret_area_side_opener_source_wall_at(int seg, int side, int wanted_index, int allow_keyed_target);

static int level_metadata_route_shot_wall_is_passable(
    void *user, int seg, int side)
{
	level_metadata_route_shot_context *context =
	    (level_metadata_route_shot_context *) user;
	int wall_num;

	if (!context || seg < 0 || seg >= Num_segments || side < 0 ||
	    side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	wall_num = Segments[seg].sides[side].wall_num;
	if (!secret_area_wall_index_valid(wall_num) ||
	    wall_num == context->target_wall)
		return 0;
	if (!context->allow_transparency &&
	    (WALL_IS_DOORWAY(&Segments[seg], side) & WID_RENDPAST_FLAG))
		return 0;
	if (context->allow_transparency == 3) {
		/* Locked hidden doors need an opening trigger before a shot can pass */
		const int actionable =
		    Walls[wall_num].type == WALL_BLASTABLE ||
		    (context->control_center_destroyed && Walls[wall_num].type == WALL_DOOR &&
		     secret_area_side_is_control_center_link(NULL, seg, side)) ||
		    (Walls[wall_num].type == WALL_DOOR && Walls[wall_num].keys != KEY_NONE && !(Walls[wall_num].flags & WALL_DOOR_LOCKED) && wall_num == context->first_blocker) ||
		    ((Walls[wall_num].type == WALL_CLOSED ||
		      (context->allow_linked_door && Walls[wall_num].type == WALL_DOOR && (Walls[wall_num].flags & WALL_DOOR_LOCKED))) &&
		     wall_num == context->first_blocker &&
		     secret_area_side_opener_source_wall_at(seg, side, 0, 1) >= 0) ||
		    (Walls[wall_num].type == WALL_DOOR &&
		     Walls[wall_num].keys == KEY_NONE &&
		     (!(Walls[wall_num].flags & WALL_DOOR_LOCKED) ||
		      secret_area_side_opener_source_wall_at(seg, side, 0, 1) >= 0) &&
		     Walls[wall_num].clip_num >= 0 &&
		     Walls[wall_num].clip_num < Num_wall_anims &&
		     (WallAnims[Walls[wall_num].clip_num].flags & WCF_HIDDEN));

		if (actionable) {
			if (context->conditional_wall < 0)
				context->conditional_wall = wall_num;
			else if (context->conditional_wall != wall_num)
				context->conditional_multiple = 1;
			return 1;
		}
	}
	/*
	 * A firing pose remains valid when the player can clear an intervening
	 * door with one shot and fire through it with the next.  Match the engine's
	 * wall-hit rules: an unlocked, keyless door opens when a player weapon hits
	 * it.
	 */
	if (Walls[wall_num].type == WALL_DOOR &&
	    Walls[wall_num].keys == KEY_NONE &&
	    !(Walls[wall_num].flags & WALL_DOOR_LOCKED)) {
		return 1;
	}
	return 0;
}

/* Supplement ideal line interpolation with the fixed-point velocity advances
 * used by a straight flare.  Rounded per-frame positions can hit a nearby face
 * even when every interpolated point on the ideal line is clear */
static int secret_area_door_flare_steps_clear(const vms_vector *from, int start_seg,
                                              const vms_vector *aim, int wall_seg, int wall_side, fix radius)
{
	const weapon_info *weapon = &Weapon_info[FLARE_ID];
	if (weapon->thrust || weapon->drag)
		return 1;
#ifdef DXX_BUILD_DESCENT_II
	if (weapon->speedvar != 128)
		return 1;
#endif
	vms_vector direction, velocity;
	vm_vec_sub(&direction, aim, from);
	if (!vm_vec_normalize_quick(&direction)) return 0;
	vm_vec_copy_scale(&velocity, &direction, weapon->speed[Difficulty_level]);
	for (int rounding = 0; rounding < 2; ++rounding) {
		vms_vector current = *from, delta;
		vm_vec_copy_scale(&delta, &velocity, F1_0 / ROUTE_CONFIRMATION_FIXED_HZ + rounding);
		const fix advance = vm_vec_mag_quick(&delta);
		if (advance <= 0) return 0;
		vms_vector endpoint = *aim;
		const int frames = vm_vec_dist_quick(&current, &endpoint) / advance + 3;
		int segment = start_seg, reached = 0;
		for (int frame = 0; frame < frames; ++frame) {
			vm_vec_add(&endpoint, &current, &delta);
			fvi_query query = {};
			fvi_info hit = {};
			query.p0 = &current;
			query.p1 = &endpoint;
			query.startseg = segment;
			query.thisobjnum = -1;
			query.rad = radius;
			query.flags = FQ_TRANSPOINT;
			if (!level_metadata_analysis_consume_fvi()) return 0;
			const int fate = find_vector_intersection(&query, &hit);
			if (fate == HIT_WALL) {
				reached = hit.hit_side_seg == wall_seg && hit.hit_side == wall_side;
				break;
			}
			if (fate != HIT_NONE || hit.hit_seg < 0 || hit.hit_seg >= Num_segments) return 0;
			current = endpoint;
			segment = hit.hit_seg;
		}
		if (!reached) return 0;
	}
	return 1;
}

static int secret_area_scenery_shot_aim(
    int seg, const int from_pos[3], int wall_num, int aim_pos[3], int vulcan, secret_area_open_walls *opening)
{
	fvi_query query;
	fvi_info hit;
	vms_vector from, center, point, end, direction;
	int wall_seg, wall_side;
	if (seg < 0 || seg >= Num_segments || !from_pos || !aim_pos ||
	    !secret_area_wall_index_valid(wall_num) || Walls[wall_num].type != (vulcan ? WALL_BLASTABLE : WALL_DOOR))
		return 0;
	wall_seg = Walls[wall_num].segnum;
	wall_side = Walls[wall_num].sidenum;
	if (wall_seg < 0 || wall_seg >= Num_segments || wall_side < 0 || wall_side >= MAX_SIDES_PER_SEGMENT)
		return 0;
	level_metadata_visibility_key key = {};
	int cached = 0;
	key.kind = LEVEL_METADATA_VISIBILITY_DOOR_AIM_REJECTED;
	key.from_seg = seg;
	memcpy(key.from_pos, from_pos, sizeof(key.from_pos));
	key.target_id = wall_num;
	key.clearance_radius = secret_area_player_radius();
	if (!vulcan && level_metadata_visibility_cache_lookup(&key, &cached)) return 0;
	from.x = from_pos[0];
	from.y = from_pos[1];
	from.z = from_pos[2];
	if (!secret_area_position_occupiable_cached(seg, &from, secret_area_player_radius()))
		return 0;
	object probe;
	memset(&probe, 0, sizeof(probe));
	probe.pos = from;
	probe.segnum = seg;
	probe.size = secret_area_player_radius();
	if (route_object_intersects_projected_wall(&probe, opening ? secret_area_listed_wall_passable : NULL, opening))
		return 0;
	compute_center_point_on_side(&center, &Segments[wall_seg], wall_side);
	memset(&query, 0, sizeof(query));
	query.p0 = &from;
	query.p1 = &end;
	query.startseg = seg;
	query.thisobjnum = -1;
	query.rad = level_metadata_get_weapon_projectile_radius(vulcan ? VULCAN_ID : FLARE_ID);
	query.flags = FQ_TRANSPOINT;
	if (vulcan) {
		query.thisobjnum = ConsoleObject ? ConsoleObject - Objects : -1;
		query.flags |= FQ_CHECK_OBJS;
#ifdef DXX_BUILD_DESCENT_II
		query.flags |= FQ_IGNORE_POWERUPS;
#endif
	}
	// Retain the ordinary center shot before sampling the face around it
	for (int sample = 0; sample < 62; ++sample) {
		/* Reserve work for the single position certified by a doorway sweep.
		 * Its rays still count against the same overall analysis limit. */
		if (!opening && Level_metadata_analysis_fvi_count >= Level_metadata_analysis_fvi_limit * 3 / 4)
			return 0;
		point = center;
		if (sample > 0 && sample < 13) {
			const int vertex = (sample - 1) / 3;
			const int weight = (sample - 1) % 3 + 1;
			const vms_vector *corner = &Vertices[Segments[wall_seg].verts[Side_to_verts[wall_side][vertex]]];
			point.x += (int) (((long long) corner->x - center.x) * weight / 4);
			point.y += (int) (((long long) corner->y - center.y) * weight / 4);
			point.z += (int) (((long long) corner->z - center.z) * weight / 4);
		} else if (sample >= 13) {
			const int u = (sample - 13) % 7 + 1;
			const int v = (sample - 13) / 7 + 1;
			const int weights[4] = { (8 - u) * (8 - v), u * (8 - v), u * v, (8 - u) * v };
			long long x = 0, y = 0, z = 0;
			for (int vertex = 0; vertex < 4; ++vertex) {
				const vms_vector *corner = &Vertices[Segments[wall_seg].verts[Side_to_verts[wall_side][vertex]]];
				x += (long long) corner->x * weights[vertex];
				y += (long long) corner->y * weights[vertex];
				z += (long long) corner->z * weights[vertex];
			}
			point.x = (fix) (x / 64);
			point.y = (fix) (y / 64);
			point.z = (fix) (z / 64);
		}
		vm_vec_sub(&direction, &point, &from);
		if (!vm_vec_normalize_quick(&direction))
			continue;
		end = point;
		vm_vec_scale_add2(&end, &direction, F1_0);
		memset(&hit, 0, sizeof(hit));
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		if (find_vector_intersection(&query, &hit) == HIT_WALL && hit.hit_side_seg == wall_seg && hit.hit_side == wall_side &&
		    level_metadata_fvi_segmented_visibility(&from, seg, &end, wall_seg, wall_seg, wall_side, query.rad, F1_0, 1) &&
		    (vulcan || secret_area_door_flare_steps_clear(&from, seg, &point, wall_seg, wall_side, query.rad))) {
			aim_pos[0] = point.x;
			aim_pos[1] = point.y;
			aim_pos[2] = point.z;
			return 1;
		}
	}
	if (!vulcan && !Level_metadata_analysis_budget_exhausted && !Level_metadata_analysis_cancelled)
		level_metadata_visibility_cache_store(&key, 0);
	return 0;
}

/* The segment list is advisory. Use it for notifications only and
 * include a blocking face even if the list stops short of that room. */
static void secret_area_watch_shot_room(int room, unsigned char *observed)
{
	if (room < 0 || room >= Num_segments)
		return;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int wall = Segments[room].sides[side].wall_num;
		if (wall >= 0 && wall < Num_walls && wall < LEVEL_METADATA_MAX_WALLS)
			observed[wall] = 1;
	}
}

static void secret_area_watch_shot_path(int fate, const fvi_info *hit, unsigned char *observed)
{
	if (!observed)
		return;
	if (fate == HIT_WALL)
		secret_area_watch_shot_room(hit->hit_side_seg, observed);
	for (int i = 0; i < hit->n_segs && i < MAX_FVI_SEGS; ++i)
		secret_area_watch_shot_room(hit->seglist[i], observed);
}

#ifdef DXX_BUILD_DESCENT_II
int check_trans_wall(vms_vector *point, segment *seg, int side, int face);

int level_metadata_stock_door_emitter_hit(int room, const int position[3], const int aim[3],
                                          int weapon, int gun, int wall_num, unsigned char *observed)
{
	if (!ConsoleObject || !Player_ship || room < 0 || room >= Num_segments ||
	    weapon < 0 || weapon >= N_weapon_types || gun < 0 || gun >= N_PLAYER_GUNS ||
	    wall_num < 0 || wall_num >= Num_walls || Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	const weapon_info *definition = &Weapon_info[weapon];
	const fix speed = definition->speed[Difficulty_level];
	const fix radius = level_metadata_get_weapon_projectile_radius(weapon);
	if (speed <= 0 || radius <= 0 || definition->speedvar != 128 || definition->drag || definition->thrust)
		return 0;

	vms_vector from = { position[0], position[1], position[2] };
	vms_vector target = { aim[0], aim[1], aim[2] }, direction;
	const fix distance = vm_vec_normalized_dir(&direction, &target, &from);
	if (distance <= 0 || distance > i2f(120))
		return 0;
	vms_matrix orientation, inverse;
	vm_vector_2_matrix(&orientation, &direction, NULL, NULL);
	vm_copy_transpose_matrix(&inverse, &orientation);
	vms_vector offset, muzzle;
	vm_vec_rotate(&offset, &Player_ship->gun_points[gun], &inverse);
	if (vm_vec_mag_quick(&offset) > i2f(5))
		return 0;
	vm_vec_add(&muzzle, &from, &offset);

	fvi_query query = { 0 };
	fvi_info hit = { 0 };
	query.p0 = &from;
	query.p1 = &muzzle;
	query.startseg = room;
	query.thisobjnum = ConsoleObject - Objects;
	query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS | (observed ? FQ_GET_SEGLIST : 0);
	query.rad = 0x10;
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int launch = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(launch, &hit, observed);
	if (launch != HIT_NONE || hit.hit_seg < 0 || (observed && hit.n_segs >= MAX_FVI_SEGS))
		return 0;

	const int muzzle_room = hit.hit_seg;
	vms_vector front = muzzle, velocity;
	if (definition->render_type == WEAPON_RENDER_POLYMODEL) {
		if (definition->model_num < 0 || definition->model_num >= N_polygon_models)
			return 0;
		vm_vec_scale_add(&front, &muzzle, &orientation.fvec, Polygon_models[definition->model_num].rad);
		if (get_seg_masks(&front, muzzle_room, 0, __FILE__, __LINE__).centermask)
			return 0;
	}
	vm_vec_copy_scale(&velocity, &orientation.fvec, speed);
	query.rad = radius;
	query.flags |= FQ_TRANSPOINT;
	const int rates[] = { 60, 30, 120 };
	/* The continuous ray can miss a shallow face that the projectile clips.
	 * Verify that the same first wall is reached at the supported step sizes. */
	for (int index = 0; index < sizeof(rates) / sizeof(rates[0]); ++index) {
		const int rate = rates[index];
		const fix step = F1_0 / rate;
		const int frames = (int) min((fix64) rate * 2, ((fix64) distance + i2f(8)) * rate / speed + 1);
		query.startseg = muzzle_room;
		vms_vector here = front;
		int reached = 0;
		for (int frame = 0; frame < frames; ++frame) {
			vms_vector end;
			vm_vec_scale_add(&end, &here, &velocity, step);
			query.p0 = &here;
			query.p1 = &end;
			if (!level_metadata_analysis_consume_fvi())
				return 0;
			const int fate = find_vector_intersection(&query, &hit);
			secret_area_watch_shot_path(fate, &hit, observed);
			if (observed && hit.n_segs >= MAX_FVI_SEGS)
				return 0;
			if (fate != HIT_NONE || hit.hit_seg < 0) {
				reached = fate == HIT_WALL && hit.hit_side_seg == Walls[wall_num].segnum &&
				          hit.hit_side == Walls[wall_num].sidenum;
				break;
			}
			query.startseg = hit.hit_seg;
			here = end;
		}
		if (!reached)
			return 0;
	}
	return 1;
}

enum {
	STOCK_DOOR_GRATE_GRID = 63,
	STOCK_DOOR_RIM_GRID = 16,
	STOCK_DOOR_RIM_POINTS = STOCK_DOOR_RIM_GRID * STOCK_DOOR_RIM_GRID,
	STOCK_DOOR_WORK_LIMIT = 240000,
	STOCK_DOOR_SHOT_LIMIT = 96
};

static vms_vector stock_door_face_point(const int corners[4], int x, int y, int parts)
{
	vms_vector row_start, row_end, lateral, point;
	vm_vec_sub(&lateral, &Vertices[corners[1]], &Vertices[corners[0]]);
	vm_vec_scale_add(&row_start, &Vertices[corners[0]], &lateral, x * F1_0 / parts);
	vm_vec_sub(&lateral, &Vertices[corners[2]], &Vertices[corners[3]]);
	vm_vec_scale_add(&row_end, &Vertices[corners[3]], &lateral, x * F1_0 / parts);
	vm_vec_sub(&lateral, &row_end, &row_start);
	vm_vec_scale_add(&point, &row_start, &lateral, y * F1_0 / parts);
	return point;
}

static void stock_door_candidate_grates(guidebot_stock_door_probe *probe, int room, int action,
                                        const int *distance, const int *first_action)
{
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT && probe->grate_count < GUIDEBOT_STOCK_DOOR_GRATES; ++side) {
		const int launch = Segments[room].children[side];
		if (launch < 0 || launch >= Num_segments || distance[launch] < 0 ||
		    (first_action[launch] >= 0 && first_action[launch] != action))
			continue;
		const int back = find_connect_side(&Segments[room], &Segments[launch]);
		const int grate = back >= 0 ? Segments[launch].sides[back].wall_num : -1;
		if (!secret_area_wall_index_valid(grate) || Walls[grate].type != WALL_CLOSED ||
		    !(WALL_IS_DOORWAY(&Segments[launch], back) & WID_RENDPAST_FLAG))
			continue;
		int repeated = 0;
		for (int i = 0; i < probe->grate_count; ++i)
			repeated |= probe->grates[i] == grate;
		if (!repeated)
			probe->grates[probe->grate_count++] = grate;
	}
}

static void stock_door_begin_probe(guidebot_stock_door_probe *probe, int source, int action,
                                   const int *distance, const int *first_action)
{
	memset(probe, 0, sizeof(*probe));
	probe->source = source;
	probe->launch_room = -1;
	const int room = Walls[source].segnum;
	stock_door_candidate_grates(probe, room, action, distance, first_action);
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int neighbor = Segments[room].children[side];
		if (neighbor < 0 || neighbor >= Num_segments || !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG))
			continue;
		const int back = find_connect_side(&Segments[room], &Segments[neighbor]);
		if (back >= 0 && (WALL_IS_DOORWAY(&Segments[neighbor], back) & WID_FLY_FLAG))
			stock_door_candidate_grates(probe, neighbor, action, distance, first_action);
	}
}

static int stock_door_rim(const wall *door, int side, int corners[4])
{
	const int room = door->segnum;
	int contact[4];
	if (side == door->sidenum || Segments[room].children[side] >= 0 ||
	    get_side_verts(corners, room, side) != 4 || get_side_verts(contact, room, door->sidenum) != 4)
		return 0;
	int shared = 0;
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
			shared += corners[i] == contact[j];
	return shared == 2;
}

static int stock_door_try_pose(guidebot_stock_door_probe *probe, int room, const vms_vector *gate,
                               const vms_vector *target, int depth, unsigned char *observed)
{
	const int weapon = Secondary_weapon_to_weapon_info[SMART_INDEX];
	const int gun = Secondary_weapon_to_gun_num[SMART_INDEX];
	vms_vector heading;
	if (!vm_vec_normalized_dir(&heading, target, gate))
		return 0;
	vms_matrix orientation, inverse;
	vm_vector_2_matrix(&orientation, &heading, NULL, NULL);
	vm_copy_transpose_matrix(&inverse, &orientation);
	vms_vector muzzle, offset, pose;
	vm_vec_rotate(&offset, &Player_ship->gun_points[gun], &inverse);
	vm_vec_scale_add(&muzzle, gate, &heading, -i2f(depth));
	vm_vec_sub(&pose, &muzzle, &offset);
	if (get_seg_masks(&pose, room, 0, __FILE__, __LINE__).centermask)
		return 0;

	const int position[3] = { pose.x, pose.y, pose.z };
	const int radius = Buddy_objnum >= 0 && Buddy_objnum <= Highest_object_index ? max(secret_area_player_radius(), Objects[Buddy_objnum].size) : secret_area_player_radius();
	vms_vector center, look;
	compute_segment_center(&center, &Segments[room]);
	if (!secret_area_passage_join(room, position, &center, radius, 1))
		return 0;
	vm_vec_scale_add(&look, &pose, &heading, vm_vec_dist(&pose, target));
	const int aim[3] = { look.x, look.y, look.z };
	++probe->shots;
	/* Keep walls encountered by failed shots out of the live request's
	 * watch list. A confirmed shot can publish its own collision trace. */
	unsigned char shot_walls[LEVEL_METADATA_MAX_WALLS] = { 0 };
	if (!level_metadata_stock_door_emitter_hit(room, position, aim, weapon, gun, probe->source, observed ? shot_walls : NULL))
		return 0;
	if (observed)
		for (int wall = 0; wall < Num_walls && wall < LEVEL_METADATA_MAX_WALLS; ++wall)
			observed[wall] |= shot_walls[wall];
	probe->launch_room = room;
	memcpy(probe->position, position, sizeof(probe->position));
	memcpy(probe->aim_position, aim, sizeof(probe->aim_position));
	return 1;
}

int level_metadata_stock_door_probe_step(guidebot_stock_door_probe *probe, int source, int action,
                                         const int *distance, const int *first_action, unsigned char *observed)
{
	if (!probe || !Player_ship || !EMULATING_D1 || (Game_mode & GM_MULTI) ||
	    !secret_area_wall_index_valid(source) || Walls[source].type != WALL_DOOR ||
	    Walls[source].keys != KEY_NONE || (Walls[source].flags & WALL_DOOR_LOCKED))
		return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
	if (probe->source != source)
		stock_door_begin_probe(probe, source, action, distance, first_action);
	const int depth[] = { 36, 27, 20, 15, 11, 8, 6, 4 };
	const int first_shot = probe->shots;
	/* A regular search slice advances a fixed number of poses and can trace
	 * at most one candidate with the native projectile hull. */
	for (int step = 0; step < 1024 && probe->shots == first_shot; ++step) {
		if (probe->grate_index >= probe->grate_count || probe->work++ >= STOCK_DOOR_WORK_LIMIT ||
		    probe->shots >= STOCK_DOOR_SHOT_LIMIT)
			return GUIDEBOT_ROUTE_CERTIFIER_INVALID;
		const wall *grate = &Walls[probe->grates[probe->grate_index]];
		const int room = grate->segnum, side = grate->sidenum;
		int portal[4], rim[4];
		if (probe->sample == STOCK_DOOR_GRATE_GRID * STOCK_DOOR_GRATE_GRID || get_side_verts(portal, room, side) != 4) {
			++probe->grate_index;
			probe->sample = probe->aim = probe->depth = 0;
			continue;
		}
		vms_vector gate = stock_door_face_point(portal, 1 + probe->sample % STOCK_DOOR_GRATE_GRID,
		                                        1 + probe->sample / STOCK_DOOR_GRATE_GRID, STOCK_DOOR_GRATE_GRID + 1);
		if (probe->aim == MAX_SIDES_PER_SEGMENT * STOCK_DOOR_RIM_POINTS ||
		    (!probe->aim && !probe->depth && !check_trans_wall(&gate, &Segments[room], side, 0))) {
			++probe->sample;
			probe->aim = probe->depth = 0;
			continue;
		}
		const int face = probe->aim / STOCK_DOOR_RIM_POINTS;
		const int point = probe->aim % STOCK_DOOR_RIM_POINTS;
		if (!stock_door_rim(&Walls[source], face, rim)) {
			probe->aim = (face + 1) * STOCK_DOOR_RIM_POINTS;
			continue;
		}
		vms_vector target = stock_door_face_point(rim, 1 + point % STOCK_DOOR_RIM_GRID,
		                                          1 + point / STOCK_DOOR_RIM_GRID, STOCK_DOOR_RIM_GRID + 1);
		const int tested_depth = depth[probe->depth++];
		if (probe->depth == sizeof(depth) / sizeof(depth[0])) {
			probe->depth = 0;
			++probe->aim;
		}
		if (stock_door_try_pose(probe, room, &gate, &target, tested_depth, observed))
			return GUIDEBOT_ROUTE_CERTIFIER_VALID;
	}
	return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
}
#endif

/* A clear center ray through a grille need not clear it from the ship's
 * emitter. Check the short formation and the first actual contact. */
enum { SECRET_AREA_REFINE_AIM = 1,
	   SECRET_AREA_KEEP_AIM = 2 };
static int secret_area_trace_emitter(int room, const int position[3], int wall_num, const int aim[3], unsigned char *observed, int id, int gun, secret_area_open_door_pair *pair, secret_area_open_walls *opening, int align, int check_objects, int *blocker)
{
	vms_vector from = { position[0], position[1], position[2] };
	vms_vector target = { aim[0], aim[1], aim[2] }, direction, offset, muzzle, end;
	vms_matrix orient, inverse;
	const fix distance = vm_vec_normalized_dir(&direction, &target, &from);
	if (!Player_ship || distance <= 0 || distance > INT_MAX - i2f(8))
		return 0;
	if ((observed || opening || check_objects) && (id < 0 || id >= N_weapon_types || Difficulty_level < 0 || Difficulty_level >= NDL ||
	                                               (long long) distance * F1_0 >= (long long) Weapon_info[id].speed[Difficulty_level] * Weapon_info[id].lifetime))
		return 0;
	/* A narrow sightline can be clear from the cockpit but not from
	 * an offset emitter. Refine the direction toward the same marked
	 * point, then trace the resulting straight shot without steering. */
	for (int i = 0; i <= (align == SECRET_AREA_REFINE_AIM ? 4 : 0); ++i) {
		if (i && !vm_vec_normalized_dir(&direction, &target, &muzzle))
			return 0;
		vm_vector_2_matrix(&orient, &direction, NULL, NULL);
		vm_copy_transpose_matrix(&inverse, &orient);
		vm_vec_rotate(&offset, &Player_ship->gun_points[gun], &inverse);
		vm_vec_add(&muzzle, &from, &offset);
	}
	fvi_query query = { 0 };
	fvi_info hit = { 0 };
	query.p0 = &from;
	query.p1 = &muzzle;
	query.startseg = room;
	query.thisobjnum = gun == 6 && !check_objects ? -1 : Players[Player_num].objnum;
	query.rad = 0x10;
	query.flags = observed ? FQ_GET_SEGLIST : 0;
#ifdef DXX_BUILD_DESCENT_II
	if (gun != 6)
		query.flags |= FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
#else
	if (gun != 6 || pair || align)
		return 0;
#endif
	if (check_objects) {
		if (query.thisobjnum < 0 || query.thisobjnum > Highest_object_index)
			return 0;
		query.flags |= FQ_CHECK_OBJS;
#ifdef DXX_BUILD_DESCENT_II
		query.flags |= FQ_IGNORE_POWERUPS;
#endif
	}
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int launch = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(launch, &hit, observed);
	if (blocker && launch == HIT_OBJECT && hit.hit_object >= 0 && hit.hit_object <= Highest_object_index &&
	    Objects[hit.hit_object].type == OBJ_ROBOT)
		*blocker = hit.hit_object + 1;
	if (launch != HIT_NONE || hit.hit_seg < 0 || (align && hit.n_segs >= MAX_FVI_SEGS))
		return 0;
	vm_vec_scale_add(&end, &muzzle, &direction, distance + i2f(8));
	query.p0 = &muzzle;
	query.p1 = &end;
	query.startseg = hit.hit_seg;
	query.rad = level_metadata_get_weapon_projectile_radius(id);
	query.flags |= FQ_TRANSPOINT;
	if (opening) {
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = secret_area_listed_wall_passable;
		query.wall_is_passable_user = opening;
	} else if (pair) {
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = secret_area_projects_door_face;
		query.wall_is_passable_user = pair;
	}
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int fate = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(fate, &hit, observed);
	if (blocker && fate == HIT_OBJECT && hit.hit_object >= 0 && hit.hit_object <= Highest_object_index &&
	    Objects[hit.hit_object].type == OBJ_ROBOT)
		*blocker = hit.hit_object + 1;
	if (fate != HIT_WALL || hit.hit_side_seg != Walls[wall_num].segnum || hit.hit_side != Walls[wall_num].sidenum ||
	    (align && hit.n_segs >= MAX_FVI_SEGS))
		return 0;
#ifdef DXX_BUILD_DESCENT_II
	if (pair || align) {
		fix u, v;
		segment *seg = &Segments[hit.hit_side_seg];
		find_hitpoint_uv(&u, &v, NULL, &hit.hit_pnt, seg, hit.hit_side, 0);
		return collide_effect_pixel_opaque((unsigned short) seg->sides[hit.hit_side].tmap_num2, u, v);
	}
#endif
	return 1;
}

static int secret_area_emitter_through(int room, const int position[3], int wall_num, const int aim[3], unsigned char *observed, int id, int gun, secret_area_open_door_pair *pair, secret_area_open_walls *opening, int align, int check_objects)
{
	return secret_area_trace_emitter(room, position, wall_num, aim, observed, id, gun, pair, opening, align, check_objects, NULL);
}

#ifdef DXX_BUILD_DESCENT_II
static int secret_area_emitter_reaches_face(int room, const int position[3], int wall_num, const int aim[3], unsigned char *observed, int id, int gun, secret_area_open_door_pair *pair)
{
	return secret_area_emitter_through(room, position, wall_num, aim, observed, id, gun, pair, NULL, 0, 0);
}

/* The intervening cell is too small for the ship. Back away from
 * its entrance on the line to the far panel. Both shots must work
 * from this same stance, with only their earlier doors projected. */
static int secret_area_paired_door_aim(void *user, int room, const int faces[4], int target, int position[3])
{
	(void) user;
	if (!faces || !position || room < 0 || room >= Num_segments || room >= LEVEL_METADATA_MAX_SEGMENTS ||
	    !secret_area_wall_index_valid(target) || Walls[target].type != WALL_DOOR || (Walls[target].flags & WALL_DOOR_AUTO))
		return 0;
	for (int i = 0; i < 4; ++i)
		if (!secret_area_wall_index_valid(faces[i]) || Walls[faces[i]].type != WALL_DOOR || faces[i] == target)
			return 0;
	if (Walls[faces[0]].flags & WALL_DOOR_AUTO)
		return 0;
	int entrance[3], middle[3], destination[3];
	if (!secret_area_side_center(NULL, Walls[faces[0]].segnum, Walls[faces[0]].sidenum, entrance) ||
	    !secret_area_side_center(NULL, Walls[faces[2]].segnum, Walls[faces[2]].sidenum, middle) ||
	    !secret_area_side_center(NULL, Walls[target].segnum, Walls[target].sidenum, destination))
		return 0;
	const fix hull = secret_area_player_radius();
	if (hull <= 0)
		return 0;
	for (int i = 0; i < 3; ++i) {
		const long long point = entrance[i] + ((long long) entrance[i] - destination[i]) / 8;
		if (point < INT_MIN || point > INT_MAX)
			return 0;
		position[i] = (int) point;
	}
	if (!secret_area_passage_join(room, position, &Level_metadata_segment_centers[room], hull, 1))
		return 0;
	secret_area_open_walls through = { faces, 2 };
	if (!(Walls[faces[2]].flags & WALL_DOOR_OPENED)) {
		if (!secret_area_emitter_through(room, position, faces[2], middle, NULL, FLARE_ID, 6, NULL, &through, 0, 0))
			return 0;
		through.count = 4;
	}
	return secret_area_emitter_through(room, position, target, destination, NULL, FLARE_ID, 6, NULL, &through, 0, 0);
}

#endif

static int secret_area_emitter_reaches_door(int room, const int position[3], int wall_num, const int aim[3], unsigned char *observed, int id, int gun)
{
	return secret_area_emitter_through(room, position, wall_num, aim, observed, id, gun, NULL, NULL, 0, 0);
}

/* A slot admits a flare but not the hull. Try the regular aim first.
 * An object in the cell may cover the center but leave a corner clear. */
static int secret_area_slot_door_aim(void *user, int room, const int position[3], int door, int aim[3])
{
	(void) user;
	if (!position || !aim || !level_metadata_door_shot_aim_from_position(room, position, door, aim))
		return 0;
	if (secret_area_emitter_through(room, position, door, aim, NULL, FLARE_ID, 6, NULL, NULL, 0, 1))
		return 1;
	const int seg = Walls[door].segnum, side_num = Walls[door].sidenum;
	vms_vector center, from = { position[0], position[1], position[2] };
	compute_center_point_on_side(&center, &Segments[seg], side_num);
	for (int sample = 0; sample < 8; ++sample) {
		const int vertex = Segments[seg].verts[Side_to_verts[side_num][sample % 4]];
		vms_vector point;
		const int weight = sample < 4 ? 4 : 8;
		point.x = center.x + (int) (((long long) Vertices[vertex].x - center.x) * (weight - 1) / weight);
		point.y = center.y + (int) (((long long) Vertices[vertex].y - center.y) * (weight - 1) / weight);
		point.z = center.z + (int) (((long long) Vertices[vertex].z - center.z) * (weight - 1) / weight);
		const int target[3] = { point.x, point.y, point.z };
		if (secret_area_emitter_through(room, position, door, target, NULL, FLARE_ID, 6, NULL, NULL, 0, 1) &&
		    secret_area_door_flare_steps_clear(&from, room, &point, seg, side_num, level_metadata_get_weapon_projectile_radius(FLARE_ID))) {
			memcpy(aim, target, sizeof(target));
			return 1;
		}
	}
	return 0;
}

/* A short room between a grille and an ordinary door can hold the ship
 * only while the entrance is open. Check the last few rooms of the actual
 * approach. Project only the opened pair on that path and the door hit
 * by the incoming ship, without changing any native wall. */
static int secret_area_doorway_aim(void *user, const int *path, int count, int opened, int grate, int door, int position[3], int aim[3])
{
	if (count < 2 || count > LEVEL_METADATA_DOOR_APPROACH_ROOMS || !secret_area_wall_index_valid(grate) || !secret_area_wall_index_valid(door) ||
	    Walls[grate].type != WALL_CLOSED || Walls[door].type != WALL_DOOR)
		return 0;
	for (int i = 0; i < count; ++i)
		if (path[i] < 0 || path[i] >= Num_segments || path[i] >= LEVEL_METADATA_MAX_SEGMENTS)
			return 0;
	const int room = path[count - 1], parent = path[count - 2];
	const int side = secret_area_reverse_side(user, room, parent), back = secret_area_reverse_side(user, parent, room);
	if (side < 0 || back < 0 || Walls[grate].segnum != room ||
	    Walls[grate].sidenum < 0 || Walls[grate].sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	const int entry = Segments[parent].sides[side].wall_num;
	const int reverse = Segments[room].sides[back].wall_num;
	if (!secret_area_wall_index_valid(entry) || !secret_area_wall_index_valid(reverse) ||
	    entry == door || reverse == door || Walls[entry].type != WALL_DOOR || Walls[reverse].type != WALL_DOOR ||
	    (Walls[entry].flags & (WALL_DOOR_LOCKED | WALL_DOOR_AUTO)) != WALL_DOOR_AUTO || Walls[entry].keys != KEY_NONE)
		return 0;
	vms_vector screen, entrance;
	compute_center_point_on_side(&screen, &Segments[room], Walls[grate].sidenum);
	compute_center_point_on_side(&entrance, &Segments[room], back);
	const fix hull = secret_area_player_radius(), gap = vm_vec_dist(&screen, &entrance);
	if (hull <= 0 || gap <= hull || gap - hull <= F1_0 / 32 || gap - hull >= hull)
		return 0;
	const fix radius = hull + F1_0 / 32;
	vms_vector point = {
		screen.x + (fix) (((long long) entrance.x - screen.x) * radius / gap),
		screen.y + (fix) (((long long) entrance.y - screen.y) * radius / gap),
		screen.z + (fix) (((long long) entrance.z - screen.z) * radius / gap)
	};
	if (!secret_area_point_in_segment(&point, room))
		return 0;
	int origin = count - 2;
	object ship = { 0 };
	ship.size = hull;
	for (; origin >= 0; --origin) {
		ship.segnum = path[origin];
		ship.pos = Level_metadata_segment_centers[ship.segnum];
		if (!route_object_intersects_blocking_wall(&ship))
			break;
	}
	if (origin < 0)
		return 0;

	int walls[4] = { -1, -1, entry, reverse };
	secret_area_open_walls opening = { walls, 0 };
	if (opened >= 0) {
		for (int i = origin; i < count - 2; ++i) {
			const int a = path[i], b = path[i + 1];
			const int s = secret_area_reverse_side(user, b, a), t = secret_area_reverse_side(user, a, b);
			if (s >= 0 && t >= 0 && Segments[a].sides[s].wall_num == opened) {
				walls[0] = opened;
				walls[1] = Segments[b].sides[t].wall_num;
			}
		}
		if (!secret_area_wall_index_valid(walls[0]) || !secret_area_wall_index_valid(walls[1]) ||
		    Walls[walls[0]].type != WALL_DOOR || Walls[walls[1]].type != WALL_DOOR ||
		    walls[0] == door || walls[1] == door)
			return 0;
		opening.count = 2;
	}
	fvi_query q = { 0 };
	fvi_info hit = { 0 };
	q.p0 = &ship.pos;
	q.p1 = &point;
	q.startseg = ship.segnum;
	q.thisobjnum = -1;
	q.rad = hull;
	q.flags = FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
	q.wall_is_passable = secret_area_listed_wall_passable;
	q.wall_is_passable_user = &opening;
	if (!(WALL_IS_DOORWAY(&Segments[parent], side) & WID_FLY_FLAG) &&
	    (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&q, &hit) != HIT_WALL ||
	     hit.hit_side_seg != parent || hit.hit_side != side))
		return 0;
	if (!opening.count)
		opening.walls = &walls[2];
	opening.count += 2;
	if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&q, &hit) != HIT_NONE ||
	    hit.hit_seg != room || hit.n_segs != count - origin)
		return 0;
	for (int i = 0; i < hit.n_segs; ++i)
		if (hit.seglist[i] != path[origin + i])
			return 0;
	const int xyz[3] = { point.x, point.y, point.z };
	if (!secret_area_scenery_shot_aim(room, xyz, door, aim, 0, &opening) ||
	    !secret_area_emitter_reaches_door(room, xyz, door, aim, NULL, FLARE_ID, 6))
		return 0;
	memcpy(position, xyz, sizeof(xyz));
	return 1;
}

/* Inset four corner candidates by the hull radius. The dimensions are
 * estimates only. Require a full sweep from the reachable room center. */
static int secret_area_recessed_door_aim(void *user, int room, int side_num, int grate, int door, int position[3], int aim[3])
{
	(void) user;
	if (room < 0 || room >= Num_segments || room >= LEVEL_METADATA_MAX_SEGMENTS || side_num < 0 || side_num >= MAX_SIDES_PER_SEGMENT ||
	    !secret_area_wall_index_valid(grate) || !secret_area_wall_index_valid(door) ||
	    Walls[grate].type != WALL_CLOSED || Walls[door].type != WALL_DOOR ||
	    Walls[grate].segnum != Segments[room].children[side_num] || Walls[grate].segnum < 0 || Walls[grate].segnum >= Num_segments ||
	    Walls[grate].sidenum < 0 || Walls[grate].sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	vms_vector face, screen;
	compute_center_point_on_side(&face, &Segments[room], side_num);
	compute_center_point_on_side(&screen, &Segments[Walls[grate].segnum], Walls[grate].sidenum);
	vms_vector *center = &Level_metadata_segment_centers[room];
	const fix hull = secret_area_player_radius();
	if (hull <= 0 || hull > INT_MAX - F1_0 / 32)
		return 0;
	const fix radius = hull + F1_0 / 32;
	const fix depth = vm_vec_dist(center, &face);
	const fix gap = vm_vec_dist(&screen, &face);
	if (depth <= radius || gap < 0 || gap >= hull)
		return 0;
	vms_vector normal, base;
	vm_vec_sub(&normal, &face, center);
	vm_vec_scale_add(&base, &face, &normal, -fixdiv(radius - gap, depth));
	/* When the opening flares out, its corners may place the ship
	 * outside the room. Try the narrower grille after the mouth. */
	const int screen_room = Walls[grate].segnum, screen_side = Walls[grate].sidenum;
	for (int i = 0; i < 8; ++i) {
		const int grille = i >= 4;
		const int seg = grille ? screen_room : room;
		const int side = grille ? screen_side : side_num;
		vms_vector *corner = &Vertices[Segments[seg].verts[Side_to_verts[side][i % 4]]];
		vms_vector *origin = grille ? &screen : &face;
		/* Approximate the half-width from the half-diagonal, dividing by sqrt(2). */
		const fix extent = fixmul(vm_vec_dist(origin, corner), 46341);
		if (extent <= radius)
			continue;
		vms_vector tangent, point;
		vm_vec_sub(&tangent, corner, origin);
		vm_vec_scale_add(&point, &base, &tangent, F1_0 - fixdiv(radius, extent));
		const int xyz[3] = { point.x, point.y, point.z };
		if (!secret_area_passage_join(room, xyz, center, hull, 1) ||
		    !level_metadata_door_shot_aim_from_position(room, xyz, door, aim) ||
		    !secret_area_emitter_reaches_door(room, xyz, door, aim, NULL, FLARE_ID, 6))
			continue;
		memcpy(position, xyz, sizeof(xyz));
		return 1;
	}
	return 0;
}

int level_metadata_door_shot_aim_from_position(int seg, const int from_pos[3], int wall_num, int aim_pos[3])
{
	return secret_area_scenery_shot_aim(seg, from_pos, wall_num, aim_pos, 0, NULL);
}

#if defined(DXX_BUILD_DESCENT_II)
/* Trace a stock bolt from its emitter, stopping at the first native contact
 * that consumes it. Both ordinary Phoenix rebounds fit within its lifetime. */
static int secret_area_phoenix_hits_door(int room, const vms_vector *from,
                                         const vms_vector *direction, const vms_matrix *inverse,
                                         int gun, int door, const weapon_info *weapon, fix radius, int *transient_objects, int reflectors[2], unsigned char *observed)
{
	if (reflectors)
		reflectors[0] = reflectors[1] = -1;
	vms_vector offset, position, heading = *direction;
	vm_vec_rotate(&offset, &Player_ship->gun_points[gun], inverse);
	vm_vec_add(&position, from, &offset);
	vms_vector origin = *from;
	fvi_query ray = { 0 };
	fvi_info hit = { 0 };
	ray.p0 = &origin;
	ray.p1 = &position;
	ray.startseg = room;
	ray.thisobjnum = Players[Player_num].objnum;
	ray.flags = observed ? FQ_GET_SEGLIST : 0;
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int launch = find_vector_intersection(&ray, &hit);
	secret_area_watch_shot_path(launch, &hit, observed);
	if (launch != HIT_NONE || hit.hit_seg < 0 || (observed && hit.n_segs >= MAX_FVI_SEGS))
		return 0;
	ray.startseg = hit.hit_seg;
	ray.ignore_obj_list = transient_objects;
	ray.flags |= FQ_TRANSPOINT | FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
	ray.rad = radius;
	fix remaining = fixmul(weapon->speed[Difficulty_level], weapon->lifetime);
	for (int bounce = 0; bounce <= 2 && remaining > 0; ++bounce) {
		vms_vector end;
		vm_vec_scale_add(&end, &position, &heading, remaining);
		ray.p0 = &position;
		ray.p1 = &end;
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		const int fate = find_vector_intersection(&ray, &hit);
		secret_area_watch_shot_path(fate, &hit, observed);
		if (fate != HIT_WALL || hit.hit_side_seg < 0 || hit.hit_side < 0 || (observed && hit.n_segs >= MAX_FVI_SEGS))
			return 0;
		const side *surface = &Segments[hit.hit_side_seg].sides[hit.hit_side];
		if (surface->wall_num == door) {
			if (!bounce)
				return 0;
			if (Walls[door].type == WALL_OVERLAY) {
				/* A rebound on transparent pixels does not fire the trigger */
				const unsigned overlay = (unsigned short) surface->tmap_num2;
				fix u, v;
				find_hitpoint_uv(&u, &v, NULL, &hit.hit_pnt, &Segments[hit.hit_side_seg], hit.hit_side, 0);
				if (observed)
					return collide_effect_pixel_opaque(overlay, u, v);
#ifdef DXX_XL_RUNTIME
				return !xl_texture_pixel_transparency(overlay & 0x3fff, overlay >> 14, u, v);
#endif
			}
			return 1;
		}
		const int overlay = surface->tmap_num2 & 0x3fff;
		if (surface->tmap_num < 0 || surface->tmap_num >= NumTextures || overlay >= NumTextures)
			return 0;
		const int flags = TmapInfo[surface->tmap_num].flags | (overlay ? TmapInfo[overlay].flags : 0);
		const fix incidence = vm_vec_dot(&heading, &hit.hit_wallnorm);
		if (bounce == 2 || incidence >= 0 || (flags & (TMI_VOLATILE | TMI_WATER | TMI_FORCE_FIELD)))
			return 0;
		if (reflectors)
			reflectors[bounce] = surface->wall_num;
		remaining -= vm_vec_dist(&position, &hit.hit_pnt) + F1_0 / 16;
		vm_vec_scale_add2(&heading, &hit.hit_wallnorm, -2 * incidence);
		vm_vec_normalize(&heading);
		vm_vec_scale_add(&position, &hit.hit_pnt, &heading, F1_0 / 16);
		ray.startseg = find_point_seg(&position, hit.hit_seg);
		if (ray.startseg < 0)
			return 0;
	}
	return 0;
}

/* Validate the prepared shot against the current walls and objects.
 * Try the two emitters at this exact aim, without repeating the grid search */
static int secret_area_phoenix_switch_hit(const level_metadata_route_step *step, unsigned char *observed)
{
	const int id = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	if (!Player_ship || !ConsoleObject || Difficulty_level < 0 || Difficulty_level >= NDL ||
	    step->seg < 0 || step->seg >= Num_segments || !secret_area_wall_index_valid(step->wall_num) ||
	    Walls[step->wall_num].type != WALL_OVERLAY || id < 0 || id >= N_weapon_types ||
	    Weapon_info[id].bounce != 2)
		return 0;
	object ship = { 0 };
	ship.segnum = step->seg;
	ship.size = secret_area_player_radius();
	ship.pos = (vms_vector) { step->activation_pos[0], step->activation_pos[1], step->activation_pos[2] };
	vms_vector aim = { step->aim_pos[0], step->aim_pos[1], step->aim_pos[2] }, direction;
	if (find_point_seg(&ship.pos, ship.segnum) != ship.segnum ||
	    route_object_intersects_blocking_wall(&ship) || !vm_vec_normalized_dir(&direction, &aim, &ship.pos))
		return 0;
	vms_matrix inverse;
	vm_vector_2_matrix(&ship.orient, &direction, NULL, NULL);
	vm_copy_transpose_matrix(&inverse, &ship.orient);
	const fix radius = level_metadata_get_weapon_projectile_radius(id);
	for (int gun = 0; gun < 2; ++gun)
		if (secret_area_phoenix_hits_door(ship.segnum, &ship.pos, &direction, &inverse, gun,
		                                  step->wall_num, &Weapon_info[id], radius, NULL, NULL, observed))
			return 1;
	return 0;
}

static int secret_area_find_phoenix_shot(int wall, int room, int from[3], int aim[3], int *transient_objects, int reflectors[2])
{
	if (!Player_ship || !ConsoleObject || !secret_area_wall_index_valid(wall) ||
	    room < 0 || room >= Num_segments || (Walls[wall].flags & WALL_DOOR_LOCKED))
		return 0;
	int gate = -1;
	if (Walls[wall].type == WALL_DOOR)
		gate = find_connect_side(&Segments[Walls[wall].segnum], &Segments[room]);
#ifdef DXX_XL_RUNTIME
	else if (Walls[wall].type == WALL_OVERLAY && secret_area_wall_is_shootable_trigger(NULL, wall)) {
		/* Look one room around the corner beyond the grate */
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			const int other = Segments[room].children[side];
			const int grate = Segments[room].sides[side].wall_num;
			if (other >= 0 && other < Num_segments && secret_area_wall_index_valid(grate) &&
			    Walls[grate].type == WALL_CLOSED && (WALL_IS_DOORWAY(&Segments[room], side) & WID_RENDPAST_FLAG) &&
			    find_connect_side(&Segments[Walls[wall].segnum], &Segments[other]) >= 0) {
				gate = side;
				break;
			}
		}
	}
#endif
	if (gate < 0 || !(WALL_IS_DOORWAY(&Segments[room], gate) & WID_RENDPAST_FLAG))
		return 0;
	const int weapon_id = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	if (weapon_id >= N_weapon_types || Weapon_info[weapon_id].bounce != 2)
		return 0;
	const weapon_info *weapon = &Weapon_info[weapon_id];
	const fix radius = level_metadata_get_weapon_projectile_radius(weapon_id);
	vms_vector center;
	compute_segment_center(&center, &Segments[room]);
	if (!secret_area_position_occupiable_cached(room, &center, secret_area_player_radius()))
		return 0;
	if (Walls[wall].type == WALL_OVERLAY) {
		object ship = { 0 };
		ship.pos = center;
		ship.segnum = room;
		ship.size = secret_area_player_radius();
		if (route_object_intersects_blocking_wall(&ship))
			return 0;
	}
	int corners[4];
	get_side_verts(corners, room, gate);
	static const int offsets[] = { 0, -1, 1, -2, 2, -3, 3, -4, 4, -5, 5 };
	for (size_t x = 0; x < sizeof(offsets) / sizeof(offsets[0]); ++x)
		for (size_t y = 0; y < sizeof(offsets) / sizeof(offsets[0]); ++y) {
			if (Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
				return 0;
			vms_vector low = Vertices[corners[0]], high = Vertices[corners[3]], delta, point, direction;
			const fix fraction = F1_0 * (12 + offsets[x]) / 24;
			vm_vec_sub(&delta, &Vertices[corners[1]], &low);
			vm_vec_scale_add2(&low, &delta, fraction);
			vm_vec_sub(&delta, &Vertices[corners[2]], &high);
			vm_vec_scale_add2(&high, &delta, fraction);
			vm_vec_sub(&delta, &high, &low);
			vm_vec_scale_add(&point, &low, &delta, F1_0 * (12 + offsets[y]) / 24);
			if (!vm_vec_normalized_dir(&direction, &point, &center))
				continue;
			vms_matrix orientation, inverse;
			vm_vector_2_matrix(&orientation, &direction, NULL, NULL);
			vm_copy_transpose_matrix(&inverse, &orientation);
			for (int gun = 0; gun <= 1; ++gun)
				if (secret_area_phoenix_hits_door(room, &center, &direction, &inverse, gun, wall, weapon, radius, transient_objects, reflectors, NULL)) {
					from[0] = center.x;
					from[1] = center.y;
					from[2] = center.z;
					aim[0] = point.x;
					aim[1] = point.y;
					aim[2] = point.z;
					return 1;
				}
		}
	return 0;
}

static int secret_area_phoenix_door_aim(void *user, int wall, int room, int from[3], int aim[3])
{
	(void) user;
	return secret_area_find_phoenix_shot(wall, room, from, aim, NULL, NULL);
}

static int secret_area_phoenix_door_guidance(void *user, int wall, int room, int from[3], int aim[3])
{
	(void) user;
	static int certified_wall = -1, certified_room = -1;
	static unsigned long long certified_topology;
	static int saved_from[3], saved_aim[3], saved_reflectors[2];
	static fix64 certified_time;
	int hit_walls[2];
	if (!Level_metadata_live_snapshot_valid)
		return 0;
	const unsigned long long topology = Level_metadata_live_snapshot.topology_hash;
	if (secret_area_find_phoenix_shot(wall, room, from, aim, NULL, hit_walls)) {
		memcpy(saved_from, from, sizeof(saved_from));
		memcpy(saved_aim, aim, sizeof(saved_aim));
		memcpy(saved_reflectors, hit_walls, sizeof(saved_reflectors));
		certified_time = GameTime64;
		certified_topology = topology;
		certified_wall = wall;
		certified_room = room;
		return 1;
	}
	if (wall != certified_wall || room != certified_room || topology != certified_topology)
		return 0;
	/* A ship can hover motionless in the approach and a volley can fill it.
	 * Retain an already verified order while the same solid geometry permits it. */
	int ignore[MAX_OBJECTS + 1], count = 0;
	for (int objnum = 0; objnum <= Highest_object_index; ++objnum) {
		const object *obj = &Objects[objnum];
		if (obj->type == OBJ_WEAPON || obj->type == OBJ_DEBRIS || obj->type == OBJ_FIREBALL ||
		    (obj->type == OBJ_ROBOT && obj->id < N_robot_types && !Robot_info[obj->id].boss_flag))
			ignore[count++] = objnum;
	}
	ignore[count] = -1;
	if (secret_area_find_phoenix_shot(wall, room, from, aim, ignore, NULL))
		return 1;
	/* The first impact can itself open the door that reflected the next bolt.
	 * Use the recorded stance only during a normal automatic door cycle. */
	if (GameTime64 < certified_time || GameTime64 - certified_time > 3 * DOOR_WAIT_TIME)
		return 0;
	for (int i = 0; i < 2; ++i) {
		const int reflector = saved_reflectors[i];
		if (!secret_area_wall_index_valid(reflector) || Walls[reflector].type != WALL_DOOR ||
		    !(Walls[reflector].flags & WALL_DOOR_AUTO))
			continue;
		const int state = Walls[reflector].state;
		if (state != WALL_DOOR_OPENING && state != WALL_DOOR_WAITING && state != WALL_DOOR_CLOSING)
			continue;
		memcpy(from, saved_from, sizeof(saved_from));
		memcpy(aim, saved_aim, sizeof(saved_aim));
		return 2;
	}
	return 0;
}

static int secret_area_vulcan_pickup_ammo(void *user, int object_num)
{
	(void) user;
	if (Game_mode & GM_MULTI || object_num < 0 || object_num > Highest_object_index)
		return 0;
	const object *item = &Objects[object_num];
	if (item->type != OBJ_POWERUP || item->id != POW_VULCAN_WEAPON || (item->flags & OF_SHOULD_BE_DEAD))
		return 0;
	return item->ctype.powerup_info.count;
}

static int secret_area_blastable_vulcan_ammo(void *user, int wall_num)
{
	(void) user;
	if (Game_mode & GM_MULTI || !secret_area_wall_index_valid(wall_num) ||
	    Walls[wall_num].type != WALL_BLASTABLE || Walls[wall_num].hps < 0 || VULCAN_ID >= N_weapon_types)
		return 0;
	const weapon_info *weapon = &Weapon_info[VULCAN_ID];
	const int damage = weapon->strength[Difficulty_level];
	if (damage <= 0 || !weapon->ammo_usage || weapon->energy_usage || weapon->damage_radius)
		return 0;
	const long long rounds = ((long long) Walls[wall_num].hps / damage + 1) * weapon->ammo_usage;
	return rounds <= VULCAN_AMMO_MAX ? (int) rounds : 0;
}

static int secret_area_blastable_vulcan_aim(void *user, int seg, const int from_pos[3], int wall_num, int aim_pos[3])
{
	(void) user;
	return secret_area_scenery_shot_aim(seg, from_pos, wall_num, aim_pos, 1, NULL);
}

static int secret_area_guided_work(void *user)
{
	(void) user;
	return level_metadata_analysis_consume_fvi();
}

static int secret_area_guided_route(void *user, int wall, const int *segments, int count, guided_missile_route *result)
{
	(void) user;
	return guided_missile_route_find(wall, segments, count, secret_area_player_radius(), secret_area_guided_work, NULL, result);
}

static int secret_area_guided_after_open_wall(void *user, int wall, const int *segments, int count,
                                              int opening, guided_missile_route *result)
{
	(void) user;
	return guided_missile_route_after_open_wall(wall, segments, count, secret_area_player_radius(), opening,
	                                            secret_area_guided_work, NULL, result);
}

static int secret_area_guided_route_after_door(void *user, int wall, const int *segments, int count, guided_missile_route *result, int *door, int aim[3])
{
	(void) user;
	return guided_missile_route_after_door(wall, segments, count, secret_area_player_radius(), secret_area_guided_work, NULL, result, door, aim);
}

static int secret_area_guided_route_nearby_interior(void *user, int wall, const int *segments, int count, guided_missile_route *result)
{
	(void) user;
	return guided_missile_route_find_nearby_interior(wall, segments, count, secret_area_player_radius(), secret_area_guided_work, NULL, result);
}
#endif

static int secret_area_door_shot_aim_from_position(void *user, int seg, const int from_pos[3], int wall_num, int aim_pos[3])
{
	(void) user;
	return level_metadata_door_shot_aim_from_position(seg, from_pos, wall_num, aim_pos);
}

enum level_metadata_visibility_scope {
	LEVEL_METADATA_VISIBILITY_SCAN,
	LEVEL_METADATA_VISIBILITY_LIVE
};

static int level_metadata_wall_shootable_from_position_impl(
    int seg,
    const int from_pos[3],
    int wall_num,
    int allow_transparency,
    int conditional_flags,
    enum level_metadata_visibility_scope scope)
{
	const int cache_visibility = scope == LEVEL_METADATA_VISIBILITY_SCAN;
	level_metadata_visibility_key key;
	fvi_info hit_data;
	fvi_query query;
	vms_vector from;
	vms_vector target;
	int wall_seg;
	int wall_side;
	int navigator_radius;
	fix projectile_radius;
	int fate;
	int hit_target_wall;
	int direct_door_shot;
	level_metadata_route_shot_context route_shot_context;

	Level_metadata_wall_shot_diagnostics.requests++;
	if (seg < 0 || seg >= Num_segments || !from_pos ||
	    !secret_area_wall_index_valid(wall_num)) {
		Level_metadata_wall_shot_diagnostics.invalid_inputs++;
		return 0;
	}
	wall_seg = Walls[wall_num].segnum;
	wall_side = Walls[wall_num].sidenum;
	if (wall_seg < 0 || wall_seg >= Num_segments || wall_side < 0 || wall_side >= MAX_SIDES_PER_SEGMENT) {
		Level_metadata_wall_shot_diagnostics.invalid_inputs++;
		return 0;
	}
	navigator_radius = secret_area_player_radius();
	if (navigator_radius <= 0) {
		Level_metadata_wall_shot_diagnostics.invalid_inputs++;
		return 0;
	}
	memset(&key, 0, sizeof(key));
	if (allow_transparency == 3) {
		if (conditional_flags & LEVEL_METADATA_CONDITIONAL_SHOT_LINKED_DOOR)
			key.kind = (conditional_flags & LEVEL_METADATA_CONDITIONAL_SHOT_COUNTDOWN)
			               ? LEVEL_METADATA_VISIBILITY_TARGET_WALL_LINKED_DOOR_COUNTDOWN
			               : LEVEL_METADATA_VISIBILITY_TARGET_WALL_LINKED_DOOR;
		else
			key.kind = (conditional_flags & LEVEL_METADATA_CONDITIONAL_SHOT_COUNTDOWN)
			               ? LEVEL_METADATA_VISIBILITY_TARGET_WALL_CONDITIONAL_COUNTDOWN
			               : LEVEL_METADATA_VISIBILITY_TARGET_WALL_CONDITIONAL;
	} else
		key.kind = allow_transparency == 2
		               ? LEVEL_METADATA_VISIBILITY_TARGET_WALL_POTENTIAL
		           : allow_transparency
		               ? LEVEL_METADATA_VISIBILITY_TARGET_WALL
		               : LEVEL_METADATA_VISIBILITY_TARGET_WALL_STRICT;
	key.from_seg = seg;
	memcpy(key.from_pos, from_pos, sizeof(key.from_pos));
	key.target_id = wall_num;
	key.clearance_radius = navigator_radius;
	if (cache_visibility && level_metadata_visibility_cache_lookup(&key, &fate)) {
		if (fate)
			Level_metadata_wall_shot_diagnostics.cache_accepts++;
		else
			Level_metadata_wall_shot_diagnostics.cache_rejects++;
		return fate;
	}
	from.x = from_pos[0];
	from.y = from_pos[1];
	from.z = from_pos[2];
	if (!secret_area_position_occupiable_cached(
	        seg, &from, navigator_radius)) {
		Level_metadata_wall_shot_diagnostics.unoccupiable_poses++;
		if (cache_visibility)
			level_metadata_visibility_cache_store(&key, 0);
		return 0;
	}
	compute_center_point_on_side(&target, &Segments[wall_seg], wall_side);
	direct_door_shot = Walls[wall_num].type == WALL_DOOR && allow_transparency == 1;
	if (direct_door_shot) {
		vms_vector direction;
		vm_vec_sub(&direction, &target, &from);
		if (vm_vec_normalize_quick(&direction))
			vm_vec_scale_add2(&target, &direction, F1_0);
	}
	memset(&query, 0, sizeof(query));
	memset(&hit_data, 0, sizeof(hit_data));
	query.p0 = &from;
	query.p1 = &target;
	query.startseg = seg;
	projectile_radius = level_metadata_switch_projectile_radius();
	query.rad = projectile_radius;
	query.thisobjnum = -1;
	query.flags = FQ_GET_SEGLIST;
	if (allow_transparency == 2)
		query.flags |= FQ_TRANSWALL;
	else if (allow_transparency)
		query.flags |= FQ_TRANSPOINT;
	memset(&route_shot_context, 0, sizeof(route_shot_context));
	route_shot_context.target_wall = wall_num;
	route_shot_context.allow_transparency = allow_transparency;
	route_shot_context.control_center_destroyed = conditional_flags & LEVEL_METADATA_CONDITIONAL_SHOT_COUNTDOWN;
	route_shot_context.allow_linked_door = conditional_flags & LEVEL_METADATA_CONDITIONAL_SHOT_LINKED_DOOR;
	route_shot_context.conditional_wall = -1;
	// Closed walls only need a prerequisite when the ray actually hits them
	route_shot_context.first_blocker = allow_transparency == 3
	                                       ? level_metadata_wall_first_shot_blocker_from_position(seg, from_pos, wall_num)
	                                       : -1;
	// A door-opening shot must hit its actual face, without assuming other doors open
	if (!direct_door_shot)
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
	query.wall_is_passable = level_metadata_route_shot_wall_is_passable;
	query.wall_is_passable_user = &route_shot_context;
	Level_metadata_visibility_summary.misses++;
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	fate = find_vector_intersection(&query, &hit_data);
	hit_target_wall =
	    fate == HIT_WALL && hit_data.hit_type == HIT_WALL &&
	    hit_data.hit_side_seg == wall_seg && hit_data.hit_side == wall_side;
	if (hit_target_wall)
		Level_metadata_wall_shot_diagnostics.target_wall_hits++;
	else if (fate == HIT_WALL) {
		if (getenv("DXX_SECRET_AREA_DUMP_TRACE")) {
			const int blocker_seg = hit_data.hit_side_seg;
			const int blocker_side = hit_data.hit_side;
			const int blocker_wall =
			    blocker_seg >= 0 && blocker_seg < Num_segments &&
			            blocker_side >= 0 && blocker_side < MAX_SIDES_PER_SEGMENT
			        ? Segments[blocker_seg].sides[blocker_side].wall_num
			        : -1;

			fprintf(stderr,
			        "SECRET-AREA-DUMP TRACE blocked_wall_ray from_seg=%d "
			        "target_wall=%d target_trigger=%d blocker_seg=%d "
			        "blocker_side=%d blocker_wall=%d",
			        seg, wall_num, wall_trigger_index(Walls[wall_num].trigger), blocker_seg,
			        blocker_side, blocker_wall);
			if (blocker_wall >= 0 && blocker_wall < Num_walls)
				fprintf(stderr,
				        " blocker_type=%d blocker_state=%d blocker_flags=%d "
				        "blocker_trigger=%d keys=%d "
				        "clip=%d clip_flags=%d linked_wall=%d tmap1=%d "
				        "tmap2=%d doorway_flags=%d child=%d",
				        Walls[blocker_wall].type, Walls[blocker_wall].state,
				        Walls[blocker_wall].flags, wall_trigger_index(Walls[blocker_wall].trigger),
				        Walls[blocker_wall].keys, Walls[blocker_wall].clip_num,
				        Walls[blocker_wall].clip_num >= 0 &&
				                Walls[blocker_wall].clip_num < Num_wall_anims
				            ? WallAnims[Walls[blocker_wall].clip_num].flags
				            : 0,
				        Walls[blocker_wall].linked_wall,
				        Segments[blocker_seg].sides[blocker_side].tmap_num,
				        Segments[blocker_seg].sides[blocker_side].tmap_num2,
				        WALL_IS_DOORWAY(&Segments[blocker_seg], blocker_side),
				        Segments[blocker_seg].children[blocker_side]);
			fprintf(stderr, "\n");
			fflush(stderr);
		}
		Level_metadata_wall_shot_diagnostics.blocked_by_other_wall++;
	} else if (fate == HIT_BAD_P0)
		Level_metadata_wall_shot_diagnostics.bad_start_points++;
	else if (fate != HIT_NONE)
		Level_metadata_wall_shot_diagnostics.other_fates++;
	/*
	 * An intended-wall collision is already direct physical proof that FVI
	 * traversed from the firing pose to the switch without an earlier blocker.
	 * Do not invalidate that proof using FVI's advisory segment list, which the
	 * engine itself documents as occasionally incorrect.  A transparent/no-hit
	 * trace still needs an independently credible connected traversal.
	 */
	fate = hit_target_wall || (!direct_door_shot && allow_transparency && fate == HIT_NONE);
	if (fate && !hit_target_wall &&
	    !level_metadata_fvi_visibility_credible(
	        &hit_data, &from, seg, &target, wall_seg, wall_seg, wall_side,
	        projectile_radius)) {
		int index;

		if (getenv("DXX_SECRET_AREA_DUMP_TRACE")) {
			fprintf(stderr,
			        "SECRET-AREA-DUMP TRACE rejected_disconnected_wall_ray "
			        "from_seg=%d wall=%d target_seg=%d hit_type=%d seglist=",
			        seg, wall_num, wall_seg, hit_data.hit_type);
			for (index = 0; index < hit_data.n_segs; ++index)
				fprintf(stderr, "%s%d", index ? "," : "", hit_data.seglist[index]);
			fprintf(stderr, "\n");
			fflush(stderr);
		}
		fate = 0;
		Level_metadata_wall_shot_diagnostics.transparent_disconnected++;
	} else if (fate && !hit_target_wall) {
		Level_metadata_wall_shot_diagnostics.transparent_connected++;
	}
	/* A connected child can still be barred by a grate. The generic
	 * occupancy test only checks mine geometry, so validate the player's
	 * full hull before caching a direct door or switch pose. */
	int direct_switch_shot = 0;
	if (fate && cache_visibility && allow_transparency == 1 && !direct_door_shot) {
		const int trigger = wall_trigger_index(Walls[wall_num].trigger);
		direct_switch_shot = trigger >= 0 && trigger < Num_triggers &&
		                     secret_area_wall_is_shootable_trigger(NULL, wall_num);
	}
	if (fate && (direct_door_shot || direct_switch_shot)) {
		object ship = { 0 };
		ship.segnum = seg;
		ship.size = navigator_radius;
		ship.pos = from;
		if (route_object_intersects_blocking_wall(&ship))
			fate = 0;
	}
	if (allow_transparency == 3 && route_shot_context.conditional_multiple)
		fate = 0;
	if (cache_visibility)
		level_metadata_visibility_cache_store(&key, fate);
	return fate;
}

int level_metadata_wall_shootable_from_position(
    int seg, const int from_pos[3], int wall_num)
{
	return level_metadata_wall_shootable_from_position_impl(
	    seg, from_pos, wall_num, 1, 0, LEVEL_METADATA_VISIBILITY_SCAN);
}

int level_metadata_wall_potentially_shootable_from_position(
    int seg, const int from_pos[3], int wall_num)
{
	return level_metadata_wall_shootable_from_position_impl(
	    seg, from_pos, wall_num, 2, 0, LEVEL_METADATA_VISIBILITY_SCAN);
}

int level_metadata_wall_conditionally_shootable_from_position(
    int seg, const int from_pos[3], int wall_num, int flags)
{
	return level_metadata_wall_shootable_from_position_impl(
	    seg, from_pos, wall_num, 3, flags, LEVEL_METADATA_VISIBILITY_SCAN);
}

int level_metadata_wall_first_shot_blocker_from_position(
    int seg, const int from_pos[3], int wall_num)
{
	fvi_info hit_data;
	fvi_query query;
	vms_vector from;
	vms_vector target;
	level_metadata_route_shot_context route_shot_context;
	int wall_seg;
	int wall_side;
	int blocker_seg;
	int blocker_side;

	if (seg < 0 || seg >= Num_segments || !from_pos ||
	    !secret_area_wall_index_valid(wall_num))
		return -1;
	wall_seg = Walls[wall_num].segnum;
	wall_side = Walls[wall_num].sidenum;
	if (wall_seg < 0 || wall_seg >= Num_segments || wall_side < 0 ||
	    wall_side >= MAX_SIDES_PER_SEGMENT)
		return -1;
	from.x = from_pos[0];
	from.y = from_pos[1];
	from.z = from_pos[2];
	compute_center_point_on_side(&target, &Segments[wall_seg], wall_side);
	memset(&query, 0, sizeof(query));
	memset(&hit_data, 0, sizeof(hit_data));
	query.p0 = &from;
	query.p1 = &target;
	query.startseg = seg;
	query.rad = level_metadata_switch_projectile_radius();
	query.thisobjnum = -1;
	query.flags = FQ_TRANSPOINT | FQ_PASSABLE_WALL_CALLBACK;
	memset(&route_shot_context, 0, sizeof(route_shot_context));
	route_shot_context.target_wall = wall_num;
	route_shot_context.allow_transparency = 1;
	route_shot_context.conditional_wall = -1;
	query.wall_is_passable = level_metadata_route_shot_wall_is_passable;
	query.wall_is_passable_user = &route_shot_context;
	if (!level_metadata_analysis_consume_fvi() ||
	    find_vector_intersection(&query, &hit_data) != HIT_WALL ||
	    hit_data.hit_type != HIT_WALL)
		return -1;
	blocker_seg = hit_data.hit_side_seg;
	blocker_side = hit_data.hit_side;
	if (blocker_seg == wall_seg && blocker_side == wall_side)
		return -1;
	if (blocker_seg < 0 || blocker_seg >= Num_segments || blocker_side < 0 ||
	    blocker_side >= MAX_SIDES_PER_SEGMENT)
		return -1;
	return Segments[blocker_seg].sides[blocker_side].wall_num;
}

#ifdef DXX_BUILD_DESCENT_II
/* Return -1 on analysis budget exhaustion, 0 on a miss, 1 on an actual
 * opaque hit. A clear ray to a transparent pixel cannot operate a switch. */
static int secret_area_opaque_switch_hit(fvi_query query, int room, int side, vms_vector *point, unsigned char *observed, int restore)
{
	const unsigned int overlay = (unsigned short) Segments[room].sides[side].tmap_num2;
	fix u, v;
	find_hitpoint_uv(&u, &v, NULL, point, &Segments[room], side, 0);
	if (!collide_effect_pixel_opaque(overlay, u, v))
		return 0;
	vms_vector direction, end;
	vm_vec_sub(&direction, point, query.p0);
	if (!vm_vec_normalize(&direction))
		return 0;
	vm_vec_scale_add(&end, point, &direction, F1_0);
	query.p1 = &end;
	fvi_info hit = { 0 };
	if (!level_metadata_analysis_consume_fvi())
		return -1;
	const int fate = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(fate, &hit, observed);
	if (restore) {
		/* Nothing can be hit yet. Require the live ray to pass through
		 * the exact aperture from the adjoining room, then test the
		 * projectile's impact on that side as if it were closed. */
		if (fate != HIT_NONE || hit.n_segs != 3 || hit.seglist[0] != query.startseg ||
		    hit.seglist[1] != room || hit.seglist[2] != Segments[room].children[side] ||
		    !fvi_closed_side_impact(&query, room, side, &hit.hit_pnt))
			return 0;
	} else if (fate != HIT_WALL || hit.hit_side_seg != room || hit.hit_side != side)
		return 0;
	find_hitpoint_uv(&u, &v, NULL, &hit.hit_pnt, &Segments[room], side, 0);
	return collide_effect_pixel_opaque(overlay, u, v);
}

/* Check the current ship hull and exactly one hit without a projected
 * passage, cached visibility answer or search over the texture. */
static int secret_area_live_switch_ray(int seg, const int from_pos[3], int wall_num, const int aim_pos[3], unsigned char *observed_wall, int restore, int face)
{
	if ((Game_mode & GM_MULTI) ||
	    seg < 0 || seg >= Num_segments || !secret_area_wall_is_shootable_trigger(NULL, wall_num))
		return 0;
	object ship = { 0 };
	ship.segnum = seg;
	ship.size = secret_area_player_radius();
	ship.pos.x = from_pos[0];
	ship.pos.y = from_pos[1];
	ship.pos.z = from_pos[2];
	if (find_point_seg(&ship.pos, seg) != seg || route_object_intersects_blocking_wall(&ship))
		return 0;
	const int room = Walls[wall_num].segnum;
	const int side = Walls[wall_num].sidenum;
	vms_vector point;
	if (aim_pos) {
		point.x = aim_pos[0];
		point.y = aim_pos[1];
		point.z = aim_pos[2];
	} else
		compute_center_point_on_side(&point, &Segments[room], side);
	fvi_query query = { 0 };
	query.p0 = &ship.pos;
	query.startseg = seg;
	query.thisobjnum = -1;
	query.rad = level_metadata_switch_projectile_radius();
	query.flags = FQ_TRANSPOINT | (observed_wall || restore ? FQ_GET_SEGLIST : 0);
	int pair[2];
	secret_area_open_walls opening = { pair, 2 };
	if (face >= 0) {
		if (!secret_area_wall_index_valid(face) || Walls[face].type != WALL_CLOSED)
			return 0;
		/* A contact can reveal the switch from several rooms away. Only
		 * the exact pair at the entrance may be treated as open. */
		const int outside = Walls[face].segnum;
		const int front = Walls[face].sidenum;
		if (outside < 0 || outside >= Num_segments || front < 0 || front >= MAX_SIDES_PER_SEGMENT ||
		    Segments[outside].sides[front].wall_num != face || Segments[outside].children[front] != room)
			return 0;
		const int reverse = find_connect_side(&Segments[outside], &Segments[room]);
		if (reverse < 0)
			return 0;
		pair[0] = face;
		pair[1] = Segments[room].sides[reverse].wall_num;
		if (!secret_area_wall_index_valid(pair[1]) || Walls[pair[1]].type != WALL_CLOSED ||
		    Walls[pair[1]].segnum != room || Walls[pair[1]].sidenum != reverse)
			return 0;
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = secret_area_listed_wall_passable;
		query.wall_is_passable_user = &opening;
	}
	return secret_area_opaque_switch_hit(query, room, side, &point, observed_wall, restore) == 1;
}

static int secret_area_live_switch_center_hit(void *user, int seg, const int from_pos[3], int wall_num, unsigned char *observed_wall)
{
	(void) user;
	return secret_area_live_switch_ray(seg, from_pos, wall_num, NULL, observed_wall, 0, -1);
}

static int secret_area_switch_obstruction(int room, int source, const int *pose, int opening, unsigned char *observed, int laser);

int level_metadata_switch_after_open(int room, const int position[3], int source, int wall, unsigned char *observed)
{
	if (position && observed && secret_area_wall_index_valid(wall) && (Walls[wall].segnum != room || Walls[wall].type == WALL_DOOR))
		return secret_area_switch_obstruction(room, source, position, wall, observed, -1) == wall;
	return position && observed && wall >= 0 && secret_area_live_switch_ray(room, position, source, NULL, observed, 0, wall);
}

static int secret_area_restored_switch_hit(void *user, int seg, const int from_pos[3], int wall_num, unsigned char *observed_wall)
{
	(void) user;
	return secret_area_live_switch_ray(seg, from_pos, wall_num, NULL, observed_wall, 1, -1);
}

#ifdef DXX_XL_RUNTIME
static int secret_area_live_switch_hit(int seg, const int from_pos[3], int wall_num, const int aim_pos[3], unsigned char *observed_wall)
{
	return secret_area_live_switch_ray(seg, from_pos, wall_num, aim_pos, observed_wall, 0, -1);
}
#endif

/* A narrow passage can exclude even a partial entry. Try an
 * ordinary switch shot from half a hull radius before the portal,
 * with only the actual texture openings available to the emitter. */
int level_metadata_outside_shot(int room, int side, int source, int position[3], int emitter, unsigned char *observed)
{
	if (!Current_mission || (Game_mode & GM_MULTI) || !observed || !position ||
	    room < 0 || room >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
	    !secret_area_wall_index_valid(source) || !secret_area_wall_is_shootable_trigger(NULL, source))
		return 0;
	const int opposite = Side_opposite[side];
	const int grille = Segments[room].sides[opposite].wall_num;
	const int other = Segments[room].children[side];
	if (!secret_area_wall_index_valid(grille) || Walls[grille].type != WALL_CLOSED ||
	    Walls[grille].segnum != room || Walls[grille].sidenum != opposite ||
	    other < 0 || other >= Num_segments || other == room)
		return 0;
	const int back = secret_area_reverse_side(NULL, room, other);
	if (back < 0 || !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) ||
	    !(WALL_IS_DOORWAY(&Segments[other], back) & WID_FLY_FLAG))
		return 0;
	if (emitter) {
		/* Zero masks allow no projected passage, but require an
		 * opaque emitter hit. A flare can fire even at zero energy. */
		secret_area_open_door_pair closed = { { 0, 0 }, { 0, 0 } };
		int aim[3];
		return secret_area_side_center(NULL, Walls[source].segnum, Walls[source].sidenum, aim) &&
		       secret_area_emitter_reaches_face(other, position, source, aim, observed, FLARE_ID, 6, &closed);
	}
	object ship = { 0 };
	ship.segnum = room;
	ship.size = secret_area_player_radius();
	compute_segment_center(&ship.pos, &Segments[room]);
	if (!route_object_intersects_blocking_wall(&ship))
		return 0;
	secret_area_watch_shot_room(room, observed);
	secret_area_watch_shot_room(other, observed);
	vms_vector from, entry, direction, to;
	compute_segment_center(&from, &Segments[other]);
	compute_center_point_on_side(&entry, &Segments[room], side);
	if (vm_vec_normalized_dir(&direction, &from, &entry) <= ship.size / 2)
		return 0;
	vm_vec_scale_add(&to, &entry, &direction, ship.size / 2);
	if (!secret_area_open_sweep(other, from, other, to, ship.size))
		return 0;
	position[0] = to.x;
	position[1] = to.y;
	position[2] = to.z;
	return 1;
}

/* In a short cell between a portal and a grate, a ship can straddle
 * the entrance without fitting at the center. Keep both rooms live and
 * require the same radius for the approach, the stance and the shot. */
static int secret_area_live_switch_entry_pose(void *user, int seg, int side, int position[3], unsigned char *observed_wall)
{
	if ((Game_mode & GM_MULTI) ||
	    seg < 0 || seg >= Num_segments || side < 0 || side >= LEVEL_METADATA_MAX_SIDES)
		return 0;
	const int other = Segments[seg].children[side];
	if (other < 0 || other >= Num_segments || other == seg)
		return 0;
	const int back = secret_area_reverse_side(user, seg, other);
	if (back < 0 || !(WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG) ||
	    !(WALL_IS_DOORWAY(&Segments[other], back) & WID_FLY_FLAG))
		return 0;
	object ship = { 0 };
	ship.segnum = seg;
	ship.size = secret_area_player_radius();
	compute_segment_center(&ship.pos, &Segments[seg]);
	if (!route_object_intersects_blocking_wall(&ship))
		return 0;
	secret_area_watch_shot_room(seg, observed_wall);
	secret_area_watch_shot_room(other, observed_wall);
	vms_vector from, entry;
	compute_segment_center(&from, &Segments[other]);
	compute_center_point_on_side(&entry, &Segments[seg], side);
	/* Stay inside this room, one quarter of the way in from the entrance. */
	const vms_vector to = {
		ship.pos.x + (fix) (((long long) entry.x - ship.pos.x) * 3 / 4),
		ship.pos.y + (fix) (((long long) entry.y - ship.pos.y) * 3 / 4),
		ship.pos.z + (fix) (((long long) entry.z - ship.pos.z) * 3 / 4)
	};
	if (!secret_area_open_sweep(other, from, seg, to, ship.size))
		return 0;
	position[0] = to.x;
	position[1] = to.y;
	position[2] = to.z;
	return 1;
}
#endif

#ifdef DXX_XL_RUNTIME
static int secret_area_live_contact_destination(void *user, int wall_num, unsigned char *observed_trigger)
{
	(void) user;
	const int landing = xl_route_live_contact_destination(wall_num, observed_trigger);
	if (landing < 0)
		return landing;
	/* Keep a live check local. A hull extending into adjoining rooms
	 * could depend on walls beyond the six faces of this landing. */
	vms_vector center;
	compute_segment_center(&center, &Segments[landing]);
	const segmasks masks = get_seg_masks(&center, landing, secret_area_player_radius(), __FILE__, __LINE__);
	return masks.centermask || masks.facemask ? -2 : landing;
}

#ifdef DXX_BUILD_DESCENT_II
static int secret_area_adjust_panel_aim(void *user, int room, const int position[3], int wall_num, int aim[3]);
#endif

static int secret_area_opaque_switch_aim(void *user, int seg, const int from_pos[3], int wall_num, int aperture, int aim_pos[3])
{
	vms_vector from = { from_pos[0], from_pos[1], from_pos[2] };
	int corners[4];
	const int divisions = 32;
	(void) user;
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) ||
	    seg < 0 || seg >= Num_segments || !secret_area_wall_is_shootable_trigger(NULL, wall_num) ||
	    !secret_area_position_occupiable_cached(seg, &from, secret_area_player_radius()))
		return 0;
	const int room = Walls[wall_num].segnum;
	const int side = Walls[wall_num].sidenum;
	if (get_side_verts(corners, room, side) != 4)
		return 0;
	fvi_query query = { 0 };
	query.p0 = &from;
	query.startseg = seg;
	query.thisobjnum = -1;
	query.rad = level_metadata_switch_projectile_radius();
	query.flags = FQ_TRANSPOINT;
	if (aperture >= 0) {
		if (!secret_area_wall_index_valid(aperture) || Walls[aperture].segnum != room ||
		    Walls[aperture].sidenum < 0 || Walls[aperture].sidenum >= MAX_SIDES_PER_SEGMENT ||
		    Walls[aperture].type != WALL_CLOSED || !IS_CHILD(Segments[room].children[Walls[aperture].sidenum]))
			return 0;
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = secret_area_planned_wall_passable;
		query.wall_is_passable_user = &aperture;
	}
	for (int ring = 0; ring < divisions / 2; ++ring) {
		for (int row = divisions / 2 - ring; row <= divisions / 2 + ring; ++row) {
			for (int column = divisions / 2 - ring; column <= divisions / 2 + ring; ++column) {
				if (abs(row - divisions / 2) != ring && abs(column - divisions / 2) != ring)
					continue;
				const int weights[4] = { (divisions - column) * (divisions - row), column * (divisions - row),
					                     column * row, (divisions - column) * row };
				long long xyz[3] = { 0 };
				for (int i = 0; i < 4; ++i) {
					xyz[0] += (long long) Vertices[corners[i]].x * weights[i];
					xyz[1] += (long long) Vertices[corners[i]].y * weights[i];
					xyz[2] += (long long) Vertices[corners[i]].z * weights[i];
				}
				vms_vector point = { (fix) (xyz[0] / (divisions * divisions)),
					                 (fix) (xyz[1] / (divisions * divisions)),
					                 (fix) (xyz[2] / (divisions * divisions)) };
				const int hit = secret_area_opaque_switch_hit(query, room, side, &point, NULL, 0);
				if (hit < 0)
					return 0;
				if (hit) {
					aim_pos[0] = point.x;
					aim_pos[1] = point.y;
					aim_pos[2] = point.z;
					return 1;
				}
			}
		}
	}
	return 0;
}
#endif

static int secret_area_wall_shootable_from_position(
    void *user, int seg, const int from_pos[3], int wall_num)
{
	(void) user;
	return level_metadata_wall_shootable_from_position(
	    seg, from_pos, wall_num);
}

#ifdef DXX_BUILD_DESCENT_II
static int secret_area_wall_shootable_from_live_pose(
    void *user, int seg, const int from_pos[3], int wall_num)
{
	object ship = { 0 };
	(void) user;
	/* A door can open or close between metadata scans. A live check
	 * must trace this ray against the current walls. Request searches
	 * already remember the answer for each source during a search. */
	if (!level_metadata_wall_shootable_from_position_impl(seg, from_pos, wall_num, 1, 0, LEVEL_METADATA_VISIBILITY_LIVE))
		return 0;
	ship.segnum = seg;
	ship.size = secret_area_player_radius();
	ship.pos.x = from_pos[0];
	ship.pos.y = from_pos[1];
	ship.pos.z = from_pos[2];
	return !route_object_intersects_blocking_wall(&ship);
}
#endif

#ifdef DXX_BUILD_DESCENT_II
enum { GUIDED_PENDING = -3,
	   GUIDED_OUT = -1,
	   GUIDED_WAIT = -2,
	   GUIDED_PICKUP = 1,
	   GUIDED_HELD = 2,
	   GUIDED_HELD_OTHER_BARREL = 3 };

/* Geometry for optional destinations belongs to the loaded mine, independently
 * of which (if any) switches were selected for the normal exit. */
enum { MAX_OPTIONAL_SWITCHES = GUIDEBOT_GUIDED_DOORS,
	   OPTIONAL_SWITCH_WORK = 100000 };
typedef struct {
	int contact_step;
	int buddy_blocked;
	int return_muzzle_segment;
	level_metadata_route_step step;
	guided_missile_route path;
	unsigned char crossed[(LEVEL_METADATA_MAX_SEGMENTS + 7) / 8];
} optional_switch;
static struct {
	level_metadata_route_step pickup;
	int signature, count;
	int cover_back;
	level_metadata_route_step cover;
	optional_switch switches[MAX_OPTIONAL_SWITCHES];
} Optional_guidance;

static int optional_switch_work(void *remaining)
{
	return --*(int *) remaining >= 0;
}

static int optional_switch_link(int source, int gate, int type)
{
	if (!secret_area_wall_index_valid(source) || !secret_area_wall_is_shootable_trigger(NULL, source))
		return 0;
	const int t = wall_trigger_index(Walls[source].trigger);
	const int count = secret_area_bounded_trigger_link_count(t);
	if (!count || (type >= 0 && Triggers[t].type != type) || (Triggers[t].type != TT_OPEN_DOOR && Triggers[t].type != TT_UNLOCK_DOOR && Triggers[t].type != TT_OPEN_WALL))
		return 0;
	for (int i = 0; i < count; ++i) {
		const int seg = Triggers[t].seg[i], side = Triggers[t].side[i];
		if (seg < 0 || seg >= Num_segments || side < 0 || side >= 6)
			continue;
		const int w = secret_area_wall_num(NULL, seg, side);
		if (secret_area_wall_index_valid(w) && (gate < 0 || w == gate) &&
		    (Triggers[t].type != TT_OPEN_WALL ? Walls[w].type == WALL_DOOR && (Walls[w].flags & WALL_DOOR_LOCKED) : Walls[w].type == WALL_CLOSED))
			return 1;
	}
	return 0;
}

static void store_optional_link(optional_switch *entry, int w)
{
	guided_missile_route *path = &entry->path;
	entry->contact_step = 0;
	entry->return_muzzle_segment = -1;
	level_metadata_route_step *step = &entry->step;
	memset(step, 0, sizeof(*step));
	step->seg = path->launch.segment;
	step->side = step->key_index = step->key_carrier_objnum = -1;
	step->wall_num = w;
	step->requires_guided_missile = 1;
	step->trigger_num = wall_trigger_index(Walls[w].trigger);
	if (step->trigger_num < 0) {
		step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
		snprintf(step->label, sizeof(step->label), "Guided missile door");
	} else {
		step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
		step->trigger_type = Triggers[step->trigger_num].type;
		snprintf(step->label, sizeof(step->label), "Guided missile switch");
	}
	step->guided_missile_point_count = path->point_count;
	step->activation_pos_valid = step->aim_pos_valid = 1;
	memcpy(step->activation_pos, path->launch.position, sizeof(step->activation_pos));
	memcpy(step->aim_pos, path->points[0].position, sizeof(step->aim_pos));
	++Optional_guidance.count;
}

static void prepare_optional_links(int first, int type, const unsigned short *seen, const int *rooms, int count, int *remaining)
{
	for (int w = first; w < secret_area_safe_wall_count() && *remaining > 0 && Optional_guidance.count < MAX_OPTIONAL_SWITCHES; ++w) {
		const int seg = Walls[w].segnum;
		if (seg < 0 || seg >= Num_segments || seen[seg] || !optional_switch_link(w, -1, type))
			continue;
		optional_switch *entry = &Optional_guidance.switches[Optional_guidance.count];
		guided_missile_route *path = &entry->path;
		if (!guided_missile_route_find_optional(w, rooms, count, secret_area_player_radius(), optional_switch_work, remaining, path))
			continue;
		store_optional_link(entry, w);
	}
}

/* Candidate poses only. An unlock can affect just its named face.
 * Leave disabled sources and all keyed doors out of this pass. */
static int optional_unlock_faces(unsigned char *faces)
{
	int found = 0;
	memset(faces, 0, (LEVEL_METADATA_MAX_WALLS + 7) / 8);
	for (int t = 0; t < Num_triggers && t < MAX_TRIGGERS; ++t) {
		if (Triggers[t].type != TT_UNLOCK_DOOR || (trigger_navigation_flags(t) & TF_DISABLED))
			continue;
		const int count = secret_area_bounded_trigger_link_count(t);
		for (int i = 0; i < count; ++i) {
			const int w = secret_area_wall_num(NULL, Triggers[t].seg[i], Triggers[t].side[i]);
			if (w >= 0 && w < LEVEL_METADATA_MAX_WALLS && Walls[w].type == WALL_DOOR &&
			    Walls[w].keys == KEY_NONE && (Walls[w].flags & WALL_DOOR_LOCKED)) {
				faces[w / 8] |= 1u << (w % 8);
				found = 1;
			}
		}
	}
	return found;
}

/* A fly-through contact may remove a partition on the projectile
 * path. Identify both actual faces, never an unrelated closed wall. */
static int guided_partition(const level_metadata_route_step *contact, int pair[2])
{
	const int w = contact->wall_num;
	if (contact->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
	    contact->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
	    contact->trigger_type != TT_OPEN_WALL || contact->opened_link_count != 1 ||
	    !secret_area_wall_index_valid(w) || Walls[w].type != WALL_OPEN ||
	    secret_area_wall_num(NULL, contact->seg, contact->side) != w ||
	    !secret_area_side_is_flyable(NULL, contact->seg, contact->side))
		return 0;
	const int t = wall_trigger_index(Walls[w].trigger);
	if (t < 0 || t >= Num_triggers || t >= MAX_TRIGGERS || t != contact->trigger_num ||
	    Triggers[t].type != TT_OPEN_WALL || secret_area_bounded_trigger_link_count(t) != 1)
		return 0;
	const int from = Triggers[t].seg[0], side = Triggers[t].side[0];
	const int wall = secret_area_wall_num(NULL, from, side);
	if (wall < 0 || wall != contact->opened_link_wall[0] || wall >= LEVEL_METADATA_MAX_WALLS ||
	    from != contact->opened_link_seg[0] || side != contact->opened_link_side[0])
		return 0;
	const int to = Segments[from].children[side];
	if (to < 0 || to >= Num_segments)
		return 0;
	const int reverse = find_connect_side(&Segments[from], &Segments[to]);
	const int back = secret_area_wall_num(NULL, to, reverse);
	if (back < 0 || back >= LEVEL_METADATA_MAX_WALLS || back == wall)
		return 0;
	pair[0] = wall;
	pair[1] = back;
	return 1;
}

/* Only when no supply was found in the component, try one authored
 * contact, pickup and launch. The scan is bounded by the same budget
 * and does not modify the exit plan or its serialized representation. */
static void prepare_contact_launch(void)
{
	const level_metadata_state *state = &Level_metadata_canonical_state;
	if (!Level_metadata_canonical_plan_summary_valid || state->route_status != LEVEL_METADATA_ROUTE_OK ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return;
	for (int i = 3; i < state->route_step_count; ++i) {
		const level_metadata_route_step *shot = &state->route_steps[i];
		int pair[2];
		if (!shot->requires_guided_missile || shot->requires_vulcan || shot->requires_phoenix || shot->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
		    shot->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
		    shot->seg < 0 || shot->seg >= Num_segments || !shot->activation_pos_valid ||
		    shot[-1].kind != LEVEL_METADATA_ROUTE_POWERUP || !optional_switch_link(shot->wall_num, -1, TT_OPEN_WALL) ||
		    !guided_partition(shot - 2, pair) || Walls[pair[0]].type != WALL_CLOSED || Walls[pair[1]].type != WALL_CLOSED)
			continue;
		const int item = shot[-1].key_carrier_objnum;
		if (item < 0 || item > Highest_object_index || item >= MAX_OBJECTS || Objects[item].type != OBJ_POWERUP ||
		    (Objects[item].id != POW_GUIDED_MISSILE_1 && Objects[item].id != POW_GUIDED_MISSILE_4))
			continue;
		optional_switch *entry = Optional_guidance.switches;
		int remaining = OPTIONAL_SWITCH_WORK;
		const int room = shot->seg;
		if (!guided_missile_route_after_open_wall(shot->wall_num, &room, 1, secret_area_player_radius(),
		                                          pair[0], optional_switch_work, &remaining, &entry->path))
			return;
		Optional_guidance.pickup = shot[-1];
		Optional_guidance.signature = Objects[item].signature;
		entry->step = *shot;
		entry->contact_step = i - 2;
		entry->step.guided_missile_point_count = entry->path.point_count;
		memcpy(entry->step.activation_pos, entry->path.launch.position, sizeof(entry->step.activation_pos));
		memcpy(entry->step.aim_pos, entry->path.points[0].position, sizeof(entry->step.aim_pos));
		entry->step.aim_pos_valid = 1;
		Optional_guidance.count = 1;
		return;
	}
}

static void set_optional_pickup(int best)
{
	level_metadata_route_step *pickup = &Optional_guidance.pickup;
	const object *o = &Objects[best];
	snprintf(pickup->label, sizeof(pickup->label), "Guided missiles");
	pickup->kind = LEVEL_METADATA_ROUTE_POWERUP;
	pickup->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
	pickup->key_carrier_objnum = best;
	pickup->seg = o->segnum;
	pickup->wall_num = pickup->trigger_num = pickup->key_index = pickup->side = -1;
	pickup->activation_pos_valid = 1;
	memcpy(pickup->activation_pos, &o->pos, sizeof(pickup->activation_pos));
	Optional_guidance.signature = o->signature;
}

/* Try a single pack beside a narrow chute for two linked doors. Launch
 * geometry is only a candidate. Live searches still have to reach
 * this room and revalidate each switch before issuing any action. */
static int prepare_paired_launch(int first, const unsigned short *seen, int *remaining)
{
	for (int i = 0; i <= Highest_object_index && i < MAX_OBJECTS; i++) {
		const object *o = &Objects[i];
		if (o->type != OBJ_POWERUP || o->id != POW_GUIDED_MISSILE_4 || o->segnum < 0 || o->segnum >= Num_segments)
			continue;
		const int room = o->segnum;
		for (int side = 0; side < 6; ++side) {
			if (!secret_area_side_is_narrow_portal(NULL, room, side) || !secret_area_side_is_flyable(NULL, room, side))
				continue;
			prepare_optional_links(first, TT_OPEN_DOOR, seen, &room, 1, remaining);
			if (Optional_guidance.count >= 2) {
				set_optional_pickup(i);
				return 1;
			}
			Optional_guidance.count = 0;
			return 0;
		}
	}
	return 0;
}

/* Test both offset bolts at the marked aim. The target is the
 * destructible face, so keep the intervening grate intact. */
static int cover_hit(const level_metadata_route_step *step, unsigned char *observed)
{
	int laser = level_metadata_grille_laser() - 1;
	return laser >= 0 && secret_area_emitter_through(step->seg, step->activation_pos, step->wall_num, step->aim_pos, observed, laser, 0, NULL, NULL, 0, 1) &&
	       secret_area_emitter_through(step->seg, step->activation_pos, step->wall_num, step->aim_pos, observed, laser, 1, NULL, NULL, 0, 1);
}

/* The ship can fit off center while a straight shot from the center
 * clips the frame. Store only one pose, and retrace it at command time. */
static int cover_pose(int room, int face, int side, int *remaining)
{
	int center[3], aim[3];
	if (!secret_area_segment_center(NULL, room, center) || !secret_area_side_center(NULL, face, side, aim)) return 0;
	level_metadata_route_step *step = &Optional_guidance.cover;
	memset(step, 0, sizeof(*step));
	step->seg = room;
	step->wall_num = secret_area_wall_num(NULL, face, side);
	step->kind = LEVEL_METADATA_ROUTE_BLASTABLE_WALL;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL;
	step->trigger_num = step->key_index = step->key_carrier_objnum = step->side = -1;
	step->activation_pos_valid = step->aim_pos_valid = step->label_pos_valid = 1;
	snprintf(step->label, sizeof(step->label), "Blastable wall");
	for (int j = 0; j < 6; ++j) {
		int pos[3];
		if (!secret_area_side_center(NULL, room, j, pos)) continue;
		for (int i = 0; i < 3; ++i) step->activation_pos[i] = ((long long) center[i] + pos[i]) / 2;
		const vms_vector at = { step->activation_pos[0], step->activation_pos[1], step->activation_pos[2] };
		if (!secret_area_position_occupiable(room, &at, secret_area_player_radius())) continue;
		for (int z = 0; z < 12; ++z) {
			if ((*remaining -= 4) < 0) return 0;
			vms_vector v = Vertices[Segments[face].verts[Side_to_verts[side][z % 4]]];
			const int p[3] = { v.x, v.y, v.z };
			for (int i = 0; i < 3; ++i) step->aim_pos[i] = aim[i] + ((long long) p[i] - aim[i]) * (4 + z / 4) / 8;
			if (cover_hit(step, NULL)) {
				memcpy(step->label_pos, step->aim_pos, sizeof(step->label_pos));
				return 1;
			}
		}
	}
	return 0;
}

/* Look down a short straight passage from the supply room. Only
 * predict removal of the first solid wall beyond a linked grate.
 * The ship still needs an independent route to the launch room. */
static int prepare_covered_launch(int room, int side, int first, int *remaining)
{
	const int gate = secret_area_wall_num(NULL, room, side);
	if (!secret_area_wall_index_valid(gate) || Walls[gate].type != WALL_CLOSED)
		return 0;
	int face = room;
	for (int depth = 0; depth < 4 && optional_switch_work(remaining); ++depth) {
		const int next = Segments[face].children[side];
		const int back = secret_area_reverse_side(NULL, face, next);
		if (back < 0)
			return 0;
		face = next;
		side = Side_opposite[back];
		if (!secret_area_side_is_flyable(NULL, face, side))
			break;
	}
	const int barrier = secret_area_wall_num(NULL, face, side);
	if (!secret_area_wall_can_be_damaged(NULL, barrier) || barrier >= LEVEL_METADATA_MAX_WALLS)
		return 0;
	const int child = Segments[face].children[side];
	const int back = secret_area_reverse_side(NULL, face, child);
	if (back < 0)
		return 0;
	const int other = secret_area_wall_num(NULL, child, back);
	if (!secret_area_wall_can_be_damaged(NULL, other) || other >= LEVEL_METADATA_MAX_WALLS)
		return 0;
	for (int w = first; w < secret_area_safe_wall_count() && optional_switch_work(remaining); ++w) {
		if (!optional_switch_link(w, gate, TT_OPEN_WALL))
			continue;
		optional_switch *entry = Optional_guidance.switches;
		if (!guided_missile_route_after_open_wall(w, &room, 1, secret_area_player_radius(), barrier, optional_switch_work, remaining, &entry->path) ||
		    !cover_pose(room, face, side, remaining))
			continue;
		store_optional_link(entry, w);
		Optional_guidance.cover_back = other;
		return 1;
	}
	return 0;
}

/* A pickup can be close to the start but the switch far beyond the
 * first keyed doors. For a two-sided open-door effect, also consider
 * a launch immediately in front of the locked face. Never drive the
 * missile from the pickup to a distant sector. */
static void prepare_distant_launch(int first, const unsigned short *seen, int *remaining)
{
	if (Optional_guidance.pickup.key_carrier_objnum < 0)
		return;
	for (int w = first; w < secret_area_safe_wall_count() && *remaining > 0 && Optional_guidance.count < MAX_OPTIONAL_SWITCHES; ++w) {
		if (!optional_switch_link(w, -1, TT_OPEN_DOOR))
			continue;
		int i = 0;
		while (i < Optional_guidance.count && Optional_guidance.switches[i].step.wall_num != w)
			++i;
		if (i < Optional_guidance.count)
			continue;
		const int t = secret_area_wall_trigger(NULL, w);
		if (secret_area_bounded_trigger_link_count(t) != 2 || (trigger_navigation_flags(t) & TF_DISABLED))
			continue;
		for (int link = 0; link < 2; ++link) {
			const int room = Triggers[t].seg[link], side = Triggers[t].side[link];
			const int door = secret_area_wall_num(NULL, room, side);
			if (door < 0 || seen[room] || Walls[door].type != WALL_DOOR || Walls[door].keys != KEY_NONE ||
			    !(Walls[door].flags & WALL_DOOR_LOCKED) || !(Walls[door].flags & WALL_DOOR_AUTO))
				continue;
			const int next = Segments[room].children[side];
			const int reverse = secret_area_reverse_side(NULL, room, next);
			if (reverse < 0 || Triggers[t].seg[1 - link] != next || Triggers[t].side[1 - link] != reverse)
				continue;
			const int other = secret_area_wall_num(NULL, next, reverse);
			if (other < 0 || Walls[other].type != WALL_DOOR || Walls[other].flags & WALL_DOOR_LOCKED)
				continue;
			optional_switch *entry = &Optional_guidance.switches[Optional_guidance.count];
			if (guided_missile_route_find_optional(w, &room, 1, secret_area_player_radius(), optional_switch_work, remaining, &entry->path)) {
				store_optional_link(entry, w);
				break;
			}
		}
	}
}

/* A switch can open a partition onto a locked door. Try both
 * switches from the near side, using one pack. Bound the search to
 * the first partition with paired faces and one intervening passage. */
static int prepare_partition_launch(int first, const unsigned short *seen, int *remaining)
{
	const int item = Optional_guidance.pickup.key_carrier_objnum;
	if ((item < 0 || Objects[item].id != POW_GUIDED_MISSILE_4) && Players[Player_num].secondary_ammo[GUIDED_INDEX] < 2)
		return 0;
	for (int w = first; w < secret_area_safe_wall_count(); ++w) {
		if (!optional_switch_link(w, -1, TT_OPEN_WALL)) continue;
		int t = secret_area_wall_trigger(NULL, w);
		if (secret_area_bounded_trigger_link_count(t) != 2 || (trigger_navigation_flags(t) & TF_DISABLED)) continue;
		for (int i = 0; i < 2; ++i) {
			const int room = Triggers[t].seg[i], side = Triggers[t].side[i];
			const int wall = secret_area_wall_num(NULL, room, side);
			if (wall < 0 || !seen[room] || Walls[wall].type != WALL_CLOSED) continue;
			const int child = Segments[room].children[side], back = secret_area_reverse_side(NULL, room, child);
			const int rear = secret_area_wall_num(NULL, child, back);
			if (rear < 0 || seen[child] || Walls[rear].type != WALL_CLOSED ||
			    Triggers[t].seg[1 - i] != child || Triggers[t].side[1 - i] != back) continue;
			for (int u = first; u < secret_area_safe_wall_count(); ++u) {
				if (!optional_switch_link(u, -1, TT_UNLOCK_DOOR)) continue;
				const int trigger = secret_area_wall_trigger(NULL, u);
				if (secret_area_bounded_trigger_link_count(trigger) != 2 || (trigger_navigation_flags(trigger) & TF_DISABLED)) continue;
				for (int j = 0; j < 2; ++j) {
					const int approach = Triggers[trigger].seg[j], edge = Triggers[trigger].side[j];
					const int door = secret_area_wall_num(NULL, approach, edge);
					if (door < 0 || seen[approach] || !optional_switch_link(u, door, TT_UNLOCK_DOOR)) continue;
					const int passage = secret_area_reverse_side(NULL, approach, child);
					if (passage < 0 || !secret_area_side_is_flyable(NULL, child, passage) ||
					    secret_area_side_is_narrow_portal(NULL, child, passage)) continue;
					const int next = Segments[approach].children[edge], reverse = secret_area_reverse_side(NULL, approach, next);
					if (reverse < 0 || Triggers[trigger].seg[1 - j] != next || Triggers[trigger].side[1 - j] != reverse) continue;
					optional_switch *pair = Optional_guidance.switches;
					if (!guided_missile_route_find_optional(w, &room, 1, secret_area_player_radius(), optional_switch_work, remaining, &pair[0].path) ||
					    !guided_missile_route_find_optional(u, &room, 1, secret_area_player_radius(), optional_switch_work, remaining, &pair[1].path))
						return 0;
					store_optional_link(pair, w);
					store_optional_link(pair + 1, u);
					return 1;
				}
			}
			return 0;
		}
	}
	return 0;
}

static int panel_back(int w);

static int guided_door_front(int source)
{
	if (!secret_area_wall_index_valid(source) || Walls[source].type != WALL_DOOR ||
	    Walls[source].keys != KEY_NONE || (Walls[source].flags & WALL_DOOR_LOCKED) ||
	    secret_area_wall_trigger(NULL, source) >= 0)
		return -1;
	const int gate = panel_back(source);
	if (gate < 0 || panel_back(gate) != source || Walls[gate].type != WALL_DOOR ||
	    Walls[gate].keys != KEY_NONE || !(Walls[gate].flags & WALL_DOOR_LOCKED) ||
	    secret_area_wall_trigger(NULL, gate) >= 0)
		return -1;
	return gate;
}

static int return_has_objective(int start, const unsigned short *reachable)
{
	unsigned char seen[LEVEL_METADATA_MAX_SEGMENTS] = { 0 };
	int rooms[128] = { start };
	int count = 1;
	seen[start] = 1;
	for (int cursor = 0; cursor < count; ++cursor) {
		const int room = rooms[cursor];
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT && count < (int) (sizeof(rooms) / sizeof(*rooms)); ++side) {
			const int child = Segments[room].children[side];
			if (child < 0 || child >= Num_segments || reachable[child] || seen[child]) continue;
			const int wall = secret_area_wall_num(NULL, room, side);
			if (!secret_area_side_is_flyable(NULL, room, side) &&
			    !(secret_area_wall_index_valid(wall) && Walls[wall].type == WALL_DOOR &&
			      Walls[wall].keys == KEY_NONE && !(Walls[wall].flags & WALL_DOOR_LOCKED))) continue;
			seen[child] = 1;
			rooms[count++] = child;
		}
	}
	for (int item = 0; item <= Highest_object_index; ++item) {
		const object *stock = &Objects[item];
		if ((stock->type == OBJ_HOSTAGE || (stock->type == OBJ_POWERUP && (stock->id == POW_ENERGY || stock->id == POW_SHIELD_BOOST))) &&
		    !(stock->flags & OF_SHOULD_BE_DEAD) && stock->segnum >= 0 && stock->segnum < Num_segments && seen[stock->segnum]) return 1;
	}
	return 0;
}

static void prepare_guided_return(const unsigned short *seen)
{
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active()) return;
#endif
	/* Ordinary switch candidates keep their existing shared budget. The
	 * separate return search spends work only behind an authored stock gate. */
	int remaining = OPTIONAL_SWITCH_WORK / 2;
	for (int wall = 0; wall < secret_area_safe_wall_count() && remaining > 0 && Optional_guidance.count < MAX_OPTIONAL_SWITCHES; ++wall) {
		const int front = guided_door_front(wall);
		if (front < 0 || !seen[Walls[front].segnum] || seen[Walls[wall].segnum] || !return_has_objective(Walls[wall].segnum, seen))
			continue;
		optional_switch *entry = &Optional_guidance.switches[Optional_guidance.count];
		int projectile_room = -1;
		if (guided_missile_route_find_return(wall, Walls[front].segnum, seen, secret_area_player_radius(), secret_area_navigator_radius(Buddy_objnum),
		                                     optional_switch_work, &remaining, &entry->path, &projectile_room)) {
			store_optional_link(entry, wall);
			entry->return_muzzle_segment = projectile_room;
			return;
		}
	}
}

/* The prepared poses are candidates. The live rescue search must
 * reach the launch and ammo before using the exact reverse face. */
static void prepare_guided_doors(const unsigned short *seen, const int *rooms, int count, int *remaining)
{
	if (Current_level_num >= 0) {
		prepare_guided_return(seen);
		return;
	}
	for (int w = 0; w < secret_area_safe_wall_count() && *remaining > 0 && Optional_guidance.count < MAX_OPTIONAL_SWITCHES; ++w) {
		const int front = guided_door_front(w);
		if (front < 0 || !seen[Walls[front].segnum] || seen[Walls[w].segnum])
			continue;
		optional_switch *entry = &Optional_guidance.switches[Optional_guidance.count];
		if (guided_missile_route_find_reverse_door(w, rooms, count, secret_area_player_radius(), optional_switch_work, remaining, &entry->path) &&
		    entry->path.point_count == 2)
			store_optional_link(entry, w);
	}
}

static void prepare_optional_switches(int start)
{
	Optional_guidance.cover_back = -1;
	Optional_guidance.count = 0;
	for (int i = 0; i < MAX_OPTIONAL_SWITCHES; ++i)
		Optional_guidance.switches[i].return_muzzle_segment = -1;
	if (!Current_mission || EMULATING_D1 || (Game_mode & GM_MULTI) || !Player_ship ||
	    start < 0 || start >= Num_segments || Num_segments > LEVEL_METADATA_MAX_SEGMENTS || GUIDEDMISS_ID >= N_weapon_types)
		return;
	int first = 0;
	while (first < secret_area_safe_wall_count() && !optional_switch_link(first, -1, -1))
		++first;
	if (first == secret_area_safe_wall_count()) {
#ifdef DXX_XL_RUNTIME
		if (Current_level_num >= 0 && xl_level_extensions_active()) return;
#endif
		int w = 0;
		while (w < first && guided_door_front(w) < 0) ++w;
		if (w == first) return;
	}
	/* This component only supplies candidate poses. The command search
	 * must independently reach both poses before using the linked edge. */
	static unsigned short seen[LEVEL_METADATA_MAX_SEGMENTS];
	static int rooms[LEVEL_METADATA_MAX_SEGMENTS];
	memset(seen, 0, Num_segments * sizeof(*seen));
	int count = 1;
	rooms[0] = start;
	seen[start] = 1;
	level_metadata_route_step *pickup = &Optional_guidance.pickup;
	memset(pickup, 0, sizeof(*pickup));
	pickup->key_carrier_objnum = -1;
	/* Keep original component order. If empty, try unkeyed unlocks
	 * before keyed doors. The live search independently requires a
	 * common first action for the gate, launch and supply. */
	static unsigned char unlock[(LEVEL_METADATA_MAX_WALLS + 7) / 8];
	int linked = 0;
	for (int pass = 0; pass <= 2; ++pass) {
		if (pass == 1) {
			linked = optional_unlock_faces(unlock);
			if (!linked)
				continue;
		}
		for (int i = 0; i < count; ++i) {
			const int seg = rooms[i];
			for (int side = 0; side < 6; ++side) {
				const int child = Segments[seg].children[side];
				if (child < 0 || child >= Num_segments || seen[child] || secret_area_side_is_narrow_portal(NULL, seg, side))
					continue;
				const int w = secret_area_wall_num(NULL, seg, side);
				if (!secret_area_side_is_flyable(NULL, seg, side) &&
				    !(secret_area_wall_index_valid(w) && Walls[w].type == WALL_DOOR &&
				      (pass == 2 || Walls[w].keys == KEY_NONE) &&
				      (!(Walls[w].flags & WALL_DOOR_LOCKED) || (linked && w < LEVEL_METADATA_MAX_WALLS && (unlock[w / 8] & (1u << (w % 8)))))))
					continue;
				seen[child] = count + 1;
				rooms[count++] = child;
			}
		}
		int best = -1;
		int placed = 0;
		for (int item = 0; item <= Highest_object_index && item < MAX_OBJECTS; ++item) {
			const object *o = &Objects[item];
			if (o->type != OBJ_POWERUP || (o->id != POW_GUIDED_MISSILE_1 && o->id != POW_GUIDED_MISSILE_4) ||
			    o->segnum < 0 || o->segnum >= Num_segments)
				continue;
			placed = 1;
			if (!seen[o->segnum] || (best >= 0 && seen[o->segnum] >= seen[Objects[best].segnum]))
				continue;
			best = item;
			if (!pass)
				break;
		}
		if (best < 0) {
			if (!placed && !Players[Player_num].secondary_ammo[GUIDED_INDEX])
				return;
			continue;
		}
		set_optional_pickup(best);
		break;
	}
	if (pickup->key_carrier_objnum < 0 && !Players[Player_num].secondary_ammo[GUIDED_INDEX]) {
		prepare_contact_launch();
		return;
	}
	/* Stable room order breaks ties between equal-length routes. */
	count = 0;
	for (int i = 0; i < Num_segments; ++i)
		if (seen[i])
			rooms[count++] = i;
	int remaining = OPTIONAL_SWITCH_WORK;
	if (prepare_paired_launch(first, seen, &remaining) || prepare_partition_launch(first, seen, &remaining)) return;
	/* Existing door solutions have priority over new wall candidates.
	 * All candidates share the scan budget and storage. */
	prepare_optional_links(first, TT_OPEN_DOOR, seen, rooms, count, &remaining);

	/* A narrow opening can admit the missile without admitting
	 * the player. Only try a launch from the pickup beside it.
	 * Keep earlier routes and the shared work limit intact. */
	if (pickup->key_carrier_objnum >= 0 && remaining > 0) {
		for (int side = 0; side < 6; ++side) {
			if (!secret_area_side_is_narrow_portal(NULL, pickup->seg, side) ||
			    !secret_area_side_is_flyable(NULL, pickup->seg, side))
				continue;
			prepare_optional_links(first, TT_UNLOCK_DOOR, seen, &pickup->seg, 1, &remaining);
			break;
		}
	}
	prepare_optional_links(first, TT_OPEN_WALL, seen, rooms, count, &remaining);
	prepare_distant_launch(first, seen, &remaining);
	if (Optional_guidance.count) {
		prepare_guided_doors(seen, rooms, count, &remaining);
		return;
	}
	for (int item = 0; item <= Highest_object_index && item < MAX_OBJECTS && remaining > 0; ++item) {
		const object *o = &Objects[item];
		if (o->type != OBJ_POWERUP || (o->id != POW_GUIDED_MISSILE_1 && o->id != POW_GUIDED_MISSILE_4) ||
		    o->segnum < 0 || o->segnum >= Num_segments)
			continue;
		for (int side = 0; side < 6; ++side) {
			if (prepare_covered_launch(o->segnum, side, first, &remaining)) {
				set_optional_pickup(item);
				return;
			}
		}
	}
	prepare_guided_doors(seen, rooms, count, &remaining);
}

static optional_switch *optional_switch_for(int source)
{
	for (int i = 0; i < Optional_guidance.count; ++i)
		if (Optional_guidance.switches[i].step.wall_num == source)
			return &Optional_guidance.switches[i];
	return NULL;
}

int level_metadata_guided_return_available(void)
{
	for (int i = 0; i < Optional_guidance.count; ++i)
		if (Optional_guidance.switches[i].step.kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
		    Optional_guidance.switches[i].return_muzzle_segment >= 0 && Optional_guidance.switches[i].path.point_count > 2) return 1;
	return 0;
}

const guided_missile_route *level_metadata_guided_return_path(int source)
{
	const optional_switch *entry = optional_switch_for(source);
	return entry && entry->step.kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR && entry->return_muzzle_segment >= 0 &&
	               entry->path.point_count > 2
	           ? &entry->path
	           : NULL;
}

int level_metadata_guided_buddy_blocked(int source)
{
	const optional_switch *entry = optional_switch_for(source);
	return entry && entry->buddy_blocked;
}

int level_metadata_guided_crossing(int source, int room)
{
	const optional_switch *entry = optional_switch_for(source);
	return entry && room >= 0 && room < LEVEL_METADATA_MAX_SEGMENTS && (entry->crossed[room / 8] & (1u << (room % 8)));
}

static int secret_area_guided_step(void)
{
	const level_metadata_state *state = &Level_metadata_canonical_state;
	const int i = state->launch.step;
	if (!Level_metadata_canonical_plan_summary_valid || !Current_mission || EMULATING_D1 || (Game_mode & GM_MULTI) ||
	    state->route_status != LEVEL_METADATA_ROUTE_OK || i < 2 || i >= state->route_step_count ||
	    state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS || !ConsoleObject || !Player_ship ||
	    GUIDEDMISS_ID >= N_weapon_types || Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	return i;
}

static int secret_area_launch_laser(void)
{
	const int level = Players[Player_num].laser_level;
	const int id = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || level > MAX_SUPER_LASER_LEVEL || id < 0 || id >= N_weapon_types ||
	    Players[Player_num].energy < Weapon_info[id].energy_usage)
		return -1;
	return id;
}

static int available_grille_laser(int shots)
{
	if (!Current_mission || EMULATING_D1 || !ConsoleObject || Difficulty_level < 0 || Difficulty_level >= NDL ||
	    !(Players[Player_num].primary_weapon_flags & HAS_FLAG(LASER_INDEX)))
		return -1;
	const int base = Primary_weapon_to_weapon_info[LASER_INDEX];
	const int level = Players[Player_num].laser_level;
	const int laser = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (base < 0 || base >= N_weapon_types || level < 0 || level > MAX_SUPER_LASER_LEVEL || laser < 0 || laser >= N_weapon_types)
		return -1;
	fix cost = Weapon_info[base].energy_usage;
	if (Difficulty_level < 2)
		cost = fixmul(cost, i2f(Difficulty_level + 2) / 4);
	return Players[Player_num].energy < (long long) shots * cost ? -1 : laser + 1;
}
int level_metadata_grille_laser(void)
{
	return available_grille_laser(1);
}

/* Two panels can protect each other. One opens the shutter in
 * front of the second. The other opens the grate in front of the
 * first. A laser may fit through a grate the ship cannot enter. */
typedef struct {
	int source, room, position[3], aim[3];
} linked_panel;
static struct {
	linked_panel shots[2];
	int shutter, back;
} Linked_panels = { 0 };

static int linked_panel_hit(const linked_panel *shot, int cover, int reverse, int laser, unsigned char *observed)
{
	const int room = shot->room, source = shot->source;
	if (!secret_area_wall_index_valid(source) || !secret_area_wall_is_shootable_trigger(NULL, source) ||
	    !secret_area_live_switch_ray(room, shot->position, source, shot->aim, observed, 0, cover))
		return 0;
	level_metadata_route_step pose = { 0 };
	pose.seg = room;
	pose.activation_pos_valid = 1;
	memcpy(pose.activation_pos, shot->position, sizeof(pose.activation_pos));
	if (!level_metadata_prepared_pose_reachable(&pose, observed)) return 0;
	int walls[] = { cover, reverse };
	secret_area_open_walls opening = { walls, 2 };
	for (int gun = 0; gun < 2; ++gun)
		if (!secret_area_trace_emitter(room, shot->position, source, shot->aim, observed, laser - 1, gun, NULL,
		                               cover >= 0 ? &opening : NULL, SECRET_AREA_KEEP_AIM, 1, NULL))
			return 0;
	return 1;
}

/* Search once while preparing level geometry. Check at most eight
 * corners at the first grate and four marks on the second panel
 * from each of six offsets per adjacent room. */
static int prepare_linked_pose(linked_panel *shot, int from, int shutter, int back, int laser, unsigned char *observed)
{
	const wall *panel = &Walls[shot->source];
	const int projected = shutter >= 0;
	int corners[4];
	if (get_side_verts(corners, panel->segnum, panel->sidenum) != 4) return 0;
	vms_vector mark;
	compute_center_point_on_side(&mark, &Segments[panel->segnum], panel->sidenum);
	for (int side = 0; side < (projected ? 6 : 1); ++side) {
		if (Level_metadata_analysis_cancelled || Level_metadata_analysis_budget_exhausted) return 0;
		const int r = projected ? Segments[from].children[side] : from;
		if (r < 0 || r >= Num_segments || (projected && !secret_area_side_is_flyable(NULL, from, side))) continue;
		shot->room = r;
		vms_vector center;
		compute_segment_center(&center, &Segments[r]);
		for (int j = 0; j < (projected ? 6 : 8); ++j) {
			vms_vector edge, delta, point;
			if (projected) compute_center_point_on_side(&edge, &Segments[r], j);
			else edge = Vertices[Segments[r].verts[j]];
			vm_vec_sub(&delta, &edge, &center);
			vm_vec_scale_add(&point, &center, &delta, projected ? 3 * F1_0 / 4 : F1_0 / 2);
			memcpy(shot->position, &point, sizeof(point));
			for (int e = 0; e < (projected ? 4 : 1); ++e) {
				vms_vector aim = mark;
				if (projected) {
					vm_vec_avg(&edge, &Vertices[corners[e]], &Vertices[corners[(e + 1) % 4]]);
					vm_vec_avg(&aim, &mark, &edge);
				}
				memcpy(shot->aim, &aim, sizeof(aim));
				if (linked_panel_hit(shot, shutter, back, laser, observed)) return 1;
			}
		}
	}
	return 0;
}

static void prepare_linked_panels(void)
{
	Linked_panels.shutter = -1;
	const int laser = level_metadata_grille_laser();
	if (laser <= 0 || (Game_mode & GM_MULTI)) return;
	for (int a = 0; a < secret_area_safe_wall_count(); ++a) {
		if (!optional_switch_link(a, -1, TT_OPEN_WALL)) continue;
		const int t = secret_area_wall_trigger(NULL, a);
		if (secret_area_bounded_trigger_link_count(t) != 1) continue;
		const int recess = Triggers[t].seg[0], side = Triggers[t].side[0];
		const int face = secret_area_wall_num(NULL, recess, side);
		if (face < 0 || Walls[face].type != WALL_CLOSED) continue;
		const int target = Segments[recess].children[side], reverse = secret_area_reverse_side(NULL, recess, target);
		const int back = secret_area_wall_num(NULL, target, reverse);
		if (back < 0 || Walls[back].type != WALL_CLOSED) continue;
		const int b = secret_area_wall_num(NULL, target, Side_opposite[reverse]);
		if (Walls[a].segnum < 0 || Walls[a].segnum >= Num_segments || Walls[a].sidenum < 0 || Walls[a].sidenum >= 6) continue;
		const int from = Walls[a].segnum, exit = Side_opposite[Walls[a].sidenum];
		const int first = Segments[from].children[exit], entry = secret_area_reverse_side(NULL, from, first);
		const int grille = secret_area_wall_num(NULL, first, entry);
		if (grille < 0 || Walls[grille].type != WALL_CLOSED || b < 0 || a == b || !optional_switch_link(b, grille, TT_OPEN_WALL)) continue;
		const int outer = Side_opposite[side], second = Segments[recess].children[outer];
		const int outside = secret_area_wall_num(NULL, second, secret_area_reverse_side(NULL, recess, second));
		if (outside < 0 || Walls[outside].type != WALL_CLOSED) continue;
		unsigned char observed[LEVEL_METADATA_MAX_WALLS] = { 0 };
		linked_panel *shots = Linked_panels.shots;
		shots[0].source = a;
		shots[1].source = b;
		if (prepare_linked_pose(shots, first, -1, -1, laser, observed) &&
		    prepare_linked_pose(shots + 1, second, face, back, laser, observed)) {
			Linked_panels.back = back;
			Linked_panels.shutter = face;
		}
		return;
	}
}

/* A grate, a shutter and a door that stays open can share a firing
 * line. Opening the door from the shooting room's far side and
 * returning across the same contact would shut it again. Look for
 * a second entrance contact and a separate shutter control. */
static struct {
	linked_panel shots[2];
	int faces[4], contact;
} Shutter_route = { .contact = -1 };

static int panel_back(int w)
{
	if (!secret_area_wall_index_valid(w)) return -1;
	int r = Walls[w].segnum, s = Walls[w].sidenum;
	if (secret_area_wall_num(NULL, r, s) != w) return -1;
	int next = Segments[r].children[s];
	return secret_area_wall_num(NULL, next, secret_area_reverse_side(NULL, r, next));
}

static int opposite_panel(int w)
{
	if (!secret_area_wall_index_valid(w)) return -1;
	int r = Walls[w].segnum, s = Walls[w].sidenum;
	if (secret_area_wall_num(NULL, r, s) != w) return -1;
	return secret_area_wall_num(NULL, r, Side_opposite[s]);
}

static int entry_control(int w, int door, int type)
{
	const int t = secret_area_wall_trigger(NULL, w);
	return secret_area_bounded_trigger_link_count(t) == 1 && Triggers[t].type == type &&
	       secret_area_wall_num(NULL, Triggers[t].seg[0], Triggers[t].side[0]) == door &&
	       !secret_area_wall_is_shootable_trigger(NULL, w);
}

static int check_flare_panel(const linked_panel *shot, secret_area_open_walls *through, unsigned char *observed, int *blocker)
{
	int r = shot->room, src = shot->source;
	if (r < 0 || r >= Num_segments || !secret_area_wall_index_valid(src) || !secret_area_wall_is_shootable_trigger(NULL, src)) return 0;
	level_metadata_route_step hint = { 0 };
	hint.seg = r;
	hint.activation_pos_valid = 1;
	memcpy(hint.activation_pos, shot->position, sizeof(hint.activation_pos));
	if (!level_metadata_prepared_pose_reachable(&hint, observed)) return 0;
	vms_vector pose, aim;
	memcpy(&pose, shot->position, sizeof(pose));
	memcpy(&aim, shot->aim, sizeof(aim));
	fvi_query query = { 0 };
	query.p0 = &pose;
	query.startseg = r;
	query.thisobjnum = -1;
	query.rad = level_metadata_switch_projectile_radius();
	query.flags = FQ_TRANSPOINT | FQ_GET_SEGLIST;
	if (through) {
		query.flags |= FQ_PASSABLE_WALL_CALLBACK;
		query.wall_is_passable = secret_area_listed_wall_passable;
		query.wall_is_passable_user = through;
	}
	if (secret_area_opaque_switch_hit(query, Walls[src].segnum, Walls[src].sidenum, &aim, observed, 0) != 1) return 0;
	return secret_area_trace_emitter(r, shot->position, src, shot->aim, observed, FLARE_ID, 6, NULL, through, SECRET_AREA_KEEP_AIM, 1, blocker);
}

static int flare_panel_hit(const linked_panel *shot, secret_area_open_walls *through, unsigned char *observed)
{
	return check_flare_panel(shot, through, observed, NULL);
}

static struct {
	linked_panel shot;
	int gate, door;
} Grate_shot = { .gate = -1 };

static int grille_flare_hit(const linked_panel *shot, int door, int closed, unsigned char *observed, int *blocker)
{
	int sides[] = { door, panel_back(door) };
	secret_area_open_walls through = { sides, 2 };
	if (!check_flare_panel(shot, closed ? &through : NULL, observed, blocker)) return 0;
	if (!closed) return 1;
	vms_vector center;
	int aim[3];
	compute_center_point_on_side(&center, &Segments[Walls[door].segnum], Walls[door].sidenum);
	memcpy(aim, &center, sizeof(aim));
	return secret_area_trace_emitter(shot->room, shot->position, door, aim, observed, FLARE_ID, 6, NULL, NULL, 0, 1, blocker);
}

/* A locked grille can protect its own control. Find a common pose
 * for opening the intervening door and hitting the control through
 * that door. Keep the pilot outside the grille at full radius. */
static void prepare_grille_flare(void)
{
	Grate_shot.gate = -1;
	if (!Current_mission || EMULATING_D1 || !ConsoleObject || (Game_mode & GM_MULTI)) return;
	for (int w = 0; w < secret_area_safe_wall_count(); ++w) {
		if (!optional_switch_link(w, -1, TT_UNLOCK_DOOR)) continue;
		int trigger = secret_area_wall_trigger(NULL, w);
		if (secret_area_bounded_trigger_link_count(trigger) != 1) continue;
		int r = Triggers[trigger].seg[0], s = Triggers[trigger].side[0];
		int gate = secret_area_wall_num(NULL, r, s);
		int door = panel_back(opposite_panel(w));
		if (gate < 0 || door < 0 || gate == door || Walls[gate].keys != KEY_NONE || panel_back(gate) < 0 ||
		    !(WALL_IS_DOORWAY(&Segments[r], s) & WID_RENDPAST_FLAG) ||
		    Walls[door].type != WALL_DOOR || Walls[door].keys != KEY_NONE || (Walls[door].flags & WALL_DOOR_LOCKED) ||
		    Walls[door].segnum != Segments[r].children[s]) continue;
		int room = Segments[r].children[Side_opposite[s]];
		if (room < 0 || room >= Num_segments) continue;
		linked_panel *shot = &Grate_shot.shot;
		shot->source = w;
		shot->room = room;
		int corners[4], target[4];
		vms_vector center, base, normal, mark;
		get_side_verts(corners, r, s);
		get_side_verts(target, Walls[w].segnum, Walls[w].sidenum);
		compute_center_point_on_side(&center, &Segments[r], s);
		compute_segment_center(&base, &Segments[r]);
		if (!vm_vec_normalized_dir(&normal, &base, &center)) continue;
		compute_center_point_on_side(&mark, &Segments[Walls[w].segnum], Walls[w].sidenum);
		unsigned char observed[LEVEL_METADATA_MAX_WALLS] = { 0 };
		/* Prepare at most two distances, four offsets parallel
		 * to the grille and four marks on the switch. Keep the
		 * live cost independent of the number of candidates. */
		for (int j = 1; j <= 2; ++j) {
			for (int i = 0; i < 4; ++i) {
				vms_vector edge, p;
				vm_vec_avg(&edge, &Vertices[corners[i]], &Vertices[corners[(i + 1) % 4]]);
				vm_vec_avg(&edge, &edge, &center);
				vm_vec_avg(&edge, &edge, &center);
				vm_vec_scale_add(&p, &edge, &normal, secret_area_player_radius() + j * F1_0);
				memcpy(shot->position, &p, sizeof(p));
				for (int l = 0; l < 4; ++l) {
					if (Level_metadata_analysis_cancelled || Level_metadata_analysis_budget_exhausted) return;
					vms_vector aim;
					vm_vec_avg(&edge, &Vertices[target[l]], &Vertices[target[(l + 1) % 4]]);
					vm_vec_avg(&aim, &edge, &mark);
					memcpy(shot->aim, &aim, sizeof(aim));
					if (grille_flare_hit(shot, door, 1, observed, NULL)) {
						Grate_shot.gate = gate;
						Grate_shot.door = door;
						return;
					}
				}
			}
		}
		return;
	}
}

int level_metadata_grille_flare(int gate, int source, int *door, int *room, int position[3], int aim[3], unsigned char *observed, int *blocker)
{
	const linked_panel *shot = &Grate_shot.shot;
	if (!secret_area_wall_index_valid(gate) || gate != Grate_shot.gate || source != shot->source || !door || !room || !position || !aim || !observed ||
	    !optional_switch_link(source, gate, TT_UNLOCK_DOOR) || (Game_mode & GM_MULTI)) return 0;
	int w = Grate_shot.door, back = panel_back(w);
	if (back < 0 || Walls[back].type != WALL_DOOR || Walls[w].type != WALL_DOOR || Walls[w].keys != KEY_NONE || (Walls[w].flags & WALL_DOOR_LOCKED)) return 0;
	*door = w;
	*room = shot->room;
	observed[gate] = observed[w] = observed[back] = 1;
	int closed = !secret_area_side_is_flyable(NULL, Walls[w].segnum, Walls[w].sidenum);
	if ((closed && secret_area_wall_is_opening(NULL, w)) || Walls[w].state == WALL_DOOR_CLOSING) return GUIDEBOT_LINK_OPENING;
	if (!grille_flare_hit(shot, w, closed, observed, blocker)) return 0;
	memcpy(position, shot->position, sizeof(shot->position));
	memcpy(aim, shot->aim, sizeof(shot->aim));
	return closed ? GUIDEBOT_SHUTTER_CLOSED : GUIDEBOT_SHUTTER_OPEN;
}
static int prepare_flare_panel(linked_panel *shot, int r, secret_area_open_walls *through)
{
	const wall *w = &Walls[shot->source];
	if (r < 0 || r >= Num_segments || secret_area_wall_num(NULL, w->segnum, w->sidenum) != shot->source) return 0;
	unsigned char observed[LEVEL_METADATA_MAX_WALLS] = { 0 };
	vms_vector center, aim;
	compute_segment_center(&center, &Segments[r]);
	compute_center_point_on_side(&aim, &Segments[w->segnum], w->sidenum);
	shot->room = r;
	memcpy(shot->aim, &aim, sizeof(aim));
	for (int i = 0; i < (through ? 8 : 6); ++i) {
		if (Level_metadata_analysis_cancelled || Level_metadata_analysis_budget_exhausted) return 0;
		vms_vector edge, delta, p;
		if (through) edge = Vertices[Segments[r].verts[i]];
		else compute_center_point_on_side(&edge, &Segments[r], i);
		vm_vec_sub(&delta, &edge, &center);
		vm_vec_scale_add(&p, &center, &delta, through ? F1_0 / 2 : F1_0 / 4);
		memcpy(shot->position, &p, sizeof(p));
		if (flare_panel_hit(shot, through, observed)) return 1;
	}
	return 0;
}

/* Follow the straight passage behind a panel to the first grate. */
static int exterior_grate_room(int source)
{
	int r = Walls[source].segnum, s = Walls[source].sidenum;
	if (secret_area_wall_num(NULL, r, s) != source) return -1;
	for (int i = 0; i < 8; ++i) {
		s = Side_opposite[s];
		int w = secret_area_wall_num(NULL, r, s), next = Segments[r].children[s];
		if (next < 0 || next >= Num_segments) return -1;
		if (w >= 0) return Walls[w].type == WALL_CLOSED ? next : -1;
		s = secret_area_reverse_side(NULL, r, next);
		if (s < 0 || s >= 6) return -1;
		r = next;
	}
	return -1;
}

static void prepare_shutter_route(void)
{
	Shutter_route.contact = -1;
	if (!Current_mission || EMULATING_D1 || !ConsoleObject || (Game_mode & GM_MULTI)) return;
	/* At most one pair of contacts. Try six offsets at the
	 * exterior grate and eight corners per interior entry. */
	int n = secret_area_safe_wall_count();
	for (int b = 0; b < n; ++b) {
		if (!optional_switch_link(b, -1, TT_OPEN_WALL)) continue;
		int inside = opposite_panel(b), door = panel_back(inside);
		if (door < 0 || Walls[inside].type != WALL_DOOR || Walls[door].type != WALL_DOOR || Walls[door].keys != KEY_NONE ||
		    (Walls[door].flags & (WALL_DOOR_LOCKED | WALL_DOOR_AUTO)) != WALL_DOOR_LOCKED) continue;
		int grille = opposite_panel(door), far_side = panel_back(grille);
		if (far_side < 0 || Walls[grille].type != WALL_CLOSED || Walls[far_side].type != WALL_CLOSED) continue;
		int back = opposite_panel(far_side), cover = panel_back(back);
		if (cover < 0 || (Walls[cover].type != WALL_CLOSED && Walls[cover].type != WALL_OPEN)) continue;
		int a = -1, contacts[2], count = 0;
		for (int w = 0; w < n; ++w) {
			if (entry_control(w, door, TT_OPEN_DOOR) && entry_control(panel_back(w), door, TT_CLOSE_DOOR)) {
				if (count == 2) return;
				contacts[count++] = w;
			}
			int t = secret_area_wall_trigger(NULL, w);
			if (w == b || !secret_area_wall_is_shootable_trigger(NULL, w) || !secret_area_bounded_trigger_link_count(t) || Triggers[t].type != TT_OPEN_WALL) continue;
			for (int l = 0; l < secret_area_bounded_trigger_link_count(t); ++l)
				if (secret_area_wall_num(NULL, Triggers[t].seg[l], Triggers[t].side[l]) == cover) a = w;
		}
		if (a < 0 || count != 2) return;
		linked_panel *shots = Shutter_route.shots;
		shots[0].source = a;
		shots[1].source = b;
		int *f = Shutter_route.faces;
		f[0] = cover;
		f[1] = back;
		f[2] = door;
		f[3] = inside;
		secret_area_open_walls through = { f, 4 };
		if (!prepare_flare_panel(shots, exterior_grate_room(a), NULL)) return;
		for (int i = 0; i < 2; ++i) {
			int room = Walls[panel_back(contacts[i])].segnum;
			if (prepare_flare_panel(shots + 1, room, &through)) {
				Shutter_route.contact = contacts[1 - i];
				return;
			}
		}
		return;
	}
}

/* The newly opened door can expose a switch while its opening
 * animation still holds the ordinary search. Check that line on
 * the first pass after the contact. */
int level_metadata_linked_door_active(void)
{
	if (Shutter_route.contact < 0 || !secret_area_wall_index_valid(Shutter_route.faces[2]) || !secret_area_wall_index_valid(Shutter_route.faces[0])) return 0;
	const wall *door = &Walls[Shutter_route.faces[2]];
	return Walls[Shutter_route.faces[0]].type == WALL_OPEN && door->type == WALL_DOOR &&
	       (door->state == WALL_DOOR_OPENING || door->state == WALL_DOOR_OPEN);
}

static int shutter_route_step(int *first, int rooms[2], int position[3], int aim[3], unsigned char *observed)
{
	int *f = Shutter_route.faces;
	for (int i = 0; i < 4; ++i) {
		if (!secret_area_wall_index_valid(f[i])) return 0;
		observed[f[i]] = 1;
	}
	if (secret_area_wall_is_opening(NULL, f[0])) return GUIDEBOT_LINK_OPENING;
	const int closed = Walls[f[0]].type == WALL_CLOSED;
	if (Walls[f[1]].type != Walls[f[0]].type || (!closed && Walls[f[0]].type != WALL_OPEN) ||
	    Walls[f[2]].type != WALL_DOOR || Walls[f[3]].type != WALL_DOOR) return 0;
	const int need = !secret_area_side_is_flyable(NULL, Walls[f[2]].segnum, Walls[f[2]].sidenum);
	if (need && secret_area_wall_is_opening(NULL, f[2])) return GUIDEBOT_LINK_OPENING;
	if (Walls[f[2]].state == WALL_DOOR_CLOSING || (Walls[f[2]].flags & WALL_DOOR_AUTO)) return 0;
	if (need) {
		const int contact = Shutter_route.contact;
		if (!entry_control(contact, f[2], TT_OPEN_DOOR) || !entry_control(panel_back(contact), f[2], TT_CLOSE_DOOR)) return 0;
		const int trigger = secret_area_wall_trigger(NULL, contact);
		observed[contact] = 1;
		if (trigger_navigation_flags(trigger) & TF_DISABLED) return 0;
#ifdef DXX_XL_RUNTIME
		if (secret_area_trigger_is_pending(NULL, trigger)) return 0;
#endif
	}
	const linked_panel *shots = Shutter_route.shots;
	if (closed && (!optional_switch_link(shots->source, f[0], TT_OPEN_WALL) || !flare_panel_hit(shots, NULL, observed))) return 0;
	secret_area_open_walls through = { f + (closed ? 0 : 2), (closed ? 2 : 0) + (need ? 2 : 0) };
	if (!flare_panel_hit(shots + 1, (closed || need) ? &through : NULL, observed)) return 0;
	const linked_panel *selected = shots + !closed;
	rooms[0] = selected->room;
	rooms[1] = shots[1].room;
	if (!closed && need) {
		*first = Shutter_route.contact;
		return GUIDEBOT_LINK_CONTACT;
	}
	*first = selected->source;
	memcpy(position, selected->position, sizeof(selected->position));
	memcpy(aim, selected->aim, sizeof(selected->aim));
	return GUIDEBOT_LINK_FLARE;
}

int level_metadata_linked_shot(int source, int *first, int rooms[2], int position[3], int aim[3], unsigned char *observed)
{
	if (Shutter_route.contact >= 0 && source == Shutter_route.shots[1].source && first && rooms && position && aim && observed && !(Game_mode & GM_MULTI))
		return shutter_route_step(first, rooms, position, aim, observed);
	const int cover = Linked_panels.shutter, back = Linked_panels.back;
	const linked_panel *shots = Linked_panels.shots;
	if (!observed || !first || !rooms || !position || !aim || !secret_area_wall_index_valid(cover) ||
	    !secret_area_wall_index_valid(back) || cover == back || source != shots[1].source || (Game_mode & GM_MULTI)) return 0;
	const int closed = Walls[cover].type == WALL_CLOSED;
	const int laser = available_grille_laser(closed ? 2 : 1);
	observed[cover] = observed[back] = 1;
	if (laser <= 0 || Walls[back].type != Walls[cover].type || (!closed && Walls[cover].type != WALL_OPEN)) return 0;
	if (closed && (!optional_switch_link(shots[0].source, cover, TT_OPEN_WALL) ||
	               !linked_panel_hit(shots, -1, -1, laser, observed))) return 0;
	if (!linked_panel_hit(shots + 1, closed ? cover : -1, back, laser, observed)) return 0;
	const linked_panel *selected = shots + !closed;
	*first = selected->source;
	rooms[0] = selected->room;
	rooms[1] = shots[1].room;
	memcpy(position, selected->position, sizeof(selected->position));
	memcpy(aim, selected->aim, sizeof(selected->aim));
	return laser;
}

/* If recrossing a contact seals the panel, a second crossing inside
 * the passage can unlock a door on the firing line. Keep the player on
 * that side. Only the approached door face needs to be unlocked. */
int level_metadata_return_shot(int contact, int source, int opening, int *room, int *laser, int *blocker, unsigned char *observed)
{
	if (!room || !laser || !blocker || !observed || !ConsoleObject || !Current_mission ||
	    EMULATING_D1 || (Game_mode & GM_MULTI) || !secret_area_wall_index_valid(contact) ||
	    !secret_area_wall_index_valid(source) || !secret_area_wall_is_shootable_trigger(NULL, source))
		return 0;
	const int from = Walls[contact].segnum, side = Walls[contact].sidenum;
	const int t = secret_area_wall_trigger(NULL, contact);
	if (secret_area_wall_num(NULL, from, side) != contact || secret_area_bounded_trigger_link_count(t) != 2 ||
	    Triggers[t].type != TT_OPEN_WALL || secret_area_wall_is_shootable_trigger(NULL, contact))
		return 0;
	const int entry = Segments[from].children[side], back = secret_area_reverse_side(NULL, from, entry);
	const int closer = secret_area_wall_num(NULL, entry, back);
	const int close = secret_area_wall_trigger(NULL, closer);
	if (secret_area_bounded_trigger_link_count(close) != 2 || Triggers[close].type != TT_CLOSE_WALL ||
	    (trigger_navigation_flags(close) & TF_DISABLED) || secret_area_wall_is_shootable_trigger(NULL, closer))
		return 0;
	int walls[4];
	for (int i = 0; i < 2; ++i) {
		walls[2 + i] = secret_area_wall_num(NULL, Triggers[t].seg[i], Triggers[t].side[i]);
		if (walls[2 + i] < 0 || (walls[2 + i] != secret_area_wall_num(NULL, Triggers[close].seg[0], Triggers[close].side[0]) &&
		                         walls[2 + i] != secret_area_wall_num(NULL, Triggers[close].seg[1], Triggers[close].side[1])))
			return 0;
	}
	const int target = Walls[source].segnum;
	const int front = Walls[walls[2]].segnum == target ? walls[3] : walls[2];
	const int rear = front == walls[2] ? walls[3] : walls[2];
	if (front == rear || Walls[rear].segnum != target || secret_area_reverse_side(NULL, Walls[front].segnum, target) != Walls[rear].sidenum ||
	    secret_area_reverse_side(NULL, target, Walls[front].segnum) != Walls[front].sidenum)
		return 0;
	const int exit = Side_opposite[back], pose = Segments[entry].children[exit];
	const int unlock = secret_area_wall_num(NULL, entry, exit);
	const int u = secret_area_wall_trigger(NULL, unlock);
	if (pose < 0 || pose >= Num_segments || (opening >= 0 ? opening != front : (ConsoleObject->segnum != entry && ConsoleObject->segnum != pose)) ||
	    secret_area_bounded_trigger_link_count(u) != 1 || Triggers[u].type != TT_UNLOCK_DOOR ||
	    secret_area_wall_is_shootable_trigger(NULL, unlock))
		return 0;
	observed[contact] = observed[closer] = observed[unlock] = observed[front] = observed[rear] = 1;
	const int type = opening >= 0 ? WALL_CLOSED : WALL_OPEN;
	if (Walls[front].type != type || Walls[rear].type != type || !secret_area_side_is_flyable(NULL, entry, exit) ||
	    secret_area_side_is_narrow_portal(NULL, entry, exit))
		return -1;
	const int seg = Triggers[u].seg[0], edge = Triggers[u].side[0];
	const int door = secret_area_wall_num(NULL, seg, edge);
	if (door < 0 || Walls[door].segnum != seg || Walls[door].sidenum != edge)
		return -1;
	const int next = Segments[seg].children[edge], reverse = secret_area_reverse_side(NULL, seg, next);
	const int other = secret_area_wall_num(NULL, next, reverse);
	if (other < 0 || other == door || Walls[other].segnum != next || Walls[other].sidenum != reverse)
		return -1;
	walls[0] = door;
	walls[1] = other;
	const int open = secret_area_side_is_flyable(NULL, seg, edge);
	const int locked = Walls[door].flags & WALL_DOOR_LOCKED;
	if (locked && ((trigger_navigation_flags(u) & TF_DISABLED) || open))
		return -1;
	for (int i = 0; i < 2; ++i) {
		const int w = walls[i];
		observed[w] = 1;
		if (Walls[w].type != WALL_DOOR || Walls[w].keys != KEY_NONE || secret_area_wall_trigger(NULL, w) >= 0 ||
		    (!open && Walls[w].state != WALL_DOOR_CLOSED))
			return -1;
	}
	*room = pose;
	*laser = level_metadata_grille_laser();
	int p[3], aim[3];
	if (*laser <= 0 || !secret_area_segment_center(NULL, pose, p) ||
	    !secret_area_side_center(NULL, target, Walls[source].sidenum, aim))
		return -1;
	secret_area_open_walls through = { walls + (open ? 2 : 0), (open ? 0 : 2) + (opening >= 0 ? 2 : 0) };
	/* Fire straight at the same mark. First both bolts must strike the
	 * door. Then both must hit opaque pixels on the actual panel. */
	for (int gun = 0; gun < 2; ++gun) {
		if (!open && !secret_area_trace_emitter(pose, p, door, aim, observed, *laser - 1, gun, NULL, NULL, 0, 1, blocker))
			return -1;
		if (!secret_area_trace_emitter(pose, p, source, aim, observed, *laser - 1, gun, NULL, &through, SECRET_AREA_KEEP_AIM, 1, blocker))
			return -1;
	}
	return (locked ? unlock : source) + 1;
}

int level_metadata_grille_shot(int room, int side, int source, int opening, int position[3], int *laser, unsigned char *observed)
{
	if (EMULATING_D1 || (Game_mode & GM_MULTI) || !position || !observed || room < 0 || room >= Num_segments ||
	    side < 0 || side >= LEVEL_METADATA_MAX_SIDES || !secret_area_wall_index_valid(source) ||
	    !secret_area_wall_is_shootable_trigger(NULL, source))
		return 0;
	const int other = Segments[room].children[side];
	if (other < 0 || other >= Num_segments || other == room)
		return 0;
	const int reverse = secret_area_reverse_side(NULL, room, other);
	if (reverse < 0 || !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG) ||
	    !(WALL_IS_DOORWAY(&Segments[other], reverse) & WID_FLY_FLAG))
		return 0;
	if (laser) {
		*laser = level_metadata_grille_laser();
		if (opening >= 0)
			return *laser > 0 && secret_area_switch_obstruction(other, source, position, opening, observed, *laser - 1) == opening;
		int aim[3];
		return *laser > 0 && secret_area_side_center(NULL, Walls[source].segnum, Walls[source].sidenum, aim) &&
		       secret_area_emitter_through(other, position, source, aim, observed, *laser - 1, 0, NULL, NULL, 1, 0);
	}
	secret_area_watch_shot_room(room, observed);
	secret_area_watch_shot_room(other, observed);
	vms_vector center, entry, to;
	compute_segment_center(&center, &Segments[other]);
	compute_center_point_on_side(&entry, &Segments[room], side);
	vm_vec_avg(&to, &entry, &center);
	if (!secret_area_open_sweep(other, center, other, to, secret_area_player_radius()))
		return 0;
	position[0] = to.x;
	position[1] = to.y;
	position[2] = to.z;
	return 1;
}

/* Compare just the relevant inventory and pickup during idle frames.
 * Never rebuild the projectile route or scan the objects here. */
static int guided_inventory(const level_metadata_route_step *supply, const int *signature)
{
	const player *pilot = &Players[Player_num];
	if (pilot->energy < Weapon_info[GUIDEDMISS_ID].energy_usage)
		return GUIDED_OUT;
	if ((pilot->secondary_weapon_flags & (1 << GUIDED_INDEX)) && pilot->secondary_ammo[GUIDED_INDEX] > 0 &&
	    pilot->secondary_ammo[GUIDED_INDEX] >= Weapon_info[GUIDEDMISS_ID].ammo_usage)
		return GUIDED_HELD;
	const int item = supply->key_carrier_objnum;
	if (supply->kind != LEVEL_METADATA_ROUTE_POWERUP || supply->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP ||
	    !supply->activation_pos_valid || item < 0 || item > Highest_object_index || item >= MAX_OBJECTS)
		return GUIDED_OUT;
	const object *obj = &Objects[item];
	if ((signature && obj->signature != *signature) || obj->type != OBJ_POWERUP || (obj->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED | OF_EXPLODING)) ||
	    obj->segnum != supply->seg || (obj->id != POW_GUIDED_MISSILE_1 && obj->id != POW_GUIDED_MISSILE_4) ||
	    obj->pos.x != supply->activation_pos[0] || obj->pos.y != supply->activation_pos[1] || obj->pos.z != supply->activation_pos[2])
		return GUIDED_OUT;
	return GUIDED_PICKUP;
}

int level_metadata_guided_pair(int first, int second)
{
	const optional_switch *a = optional_switch_for(first), *b = optional_switch_for(second);
	if (!a || !b || a == b || a->step.kind != LEVEL_METADATA_ROUTE_TRIGGER ||
	    b->step.kind != LEVEL_METADATA_ROUTE_TRIGGER || a->step.trigger_num == b->step.trigger_num ||
	    a->step.seg != b->step.seg)
		return 0;
	if (!(a->step.trigger_type == TT_OPEN_WALL && b->step.trigger_type == TT_UNLOCK_DOOR) &&
	    (a->step.trigger_type != TT_OPEN_DOOR || b->step.trigger_type != TT_OPEN_DOOR || a->step.seg != Optional_guidance.pickup.seg))
		return 0;
	const int supply = level_metadata_guided_supply(first);
	if (Players[Player_num].energy < 2LL * Weapon_info[GUIDEDMISS_ID].energy_usage)
		return 0;
	if (supply == GUIDED_PICKUP)
		return Weapon_info[GUIDEDMISS_ID].ammo_usage <= 2 && Objects[Optional_guidance.pickup.key_carrier_objnum].id == POW_GUIDED_MISSILE_4;
	return supply == GUIDED_HELD && Players[Player_num].secondary_ammo[GUIDED_INDEX] >= 2 &&
	       Players[Player_num].secondary_ammo[GUIDED_INDEX] >= 2 * Weapon_info[GUIDEDMISS_ID].ammo_usage;
}

extern int Missile_gun;

int level_metadata_guided_supply(int source)
{
	const optional_switch *entry = optional_switch_for(source);
	if (entry) {
		const int supply = guided_inventory(&Optional_guidance.pickup, &Optional_guidance.signature);
		if (entry->step.kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR) {
			const object *missile = Guided_missile[Player_num];
			const int in_flight = missile && missile->signature == Guided_missile_sig[Player_num] &&
			                      missile->type == OBJ_WEAPON && missile->id == GUIDEDMISS_ID &&
			                      !(missile->flags & OF_SHOULD_BE_DEAD) && missile->lifeleft > 0;
			/* Native fire advances the barrel and spends the round immediately.
			 * Keep the published shot valid until impact, release, or expiry. */
			if (in_flight || supply == GUIDED_HELD)
				return ((Missile_gun & 1) ^ in_flight) ? GUIDED_HELD_OTHER_BARREL : GUIDED_HELD;
		}
		return supply;
	}
	const int index = secret_area_guided_step();
	if (!index) {
		const int readiness = level_metadata_get_route_readiness();
		return readiness == LEVEL_METADATA_READINESS_CALCULATING || readiness == LEVEL_METADATA_READINESS_NEXT_READY ? GUIDED_PENDING : 0;
	}
	const level_metadata_route_step *shot = &Level_metadata_canonical_state.route_steps[index];
	const int face = shot[-1].wall_num;
	if (!secret_area_wall_index_valid(face))
		return GUIDED_OUT;
	const int state = Walls[face].state;
	if (state == WALL_DOOR_CLOSING || (state == WALL_DOOR_OPENING && !(Walls[face].flags & WALL_DOOR_OPENED)) ||
	    (state == WALL_DOOR_CLOSED && secret_area_launch_laser() < 0))
		return GUIDED_WAIT;
	return guided_inventory(shot - 2, NULL);
}

int level_metadata_prepared_pose_reachable(const level_metadata_route_step *step, unsigned char *observed)
{
	if (!step || !observed || step->seg < 0 || step->seg >= Num_segments || !step->activation_pos_valid)
		return 0;
	object ship = { 0 };
	ship.segnum = step->seg;
	ship.size = secret_area_player_radius();
	ship.pos = (vms_vector) { step->activation_pos[0], step->activation_pos[1], step->activation_pos[2] };
	if (find_point_seg(&ship.pos, ship.segnum) != ship.segnum || route_object_intersects_blocking_wall(&ship))
		return 0;
	vms_vector center;
	compute_segment_center(&center, &Segments[ship.segnum]);
	fvi_query query = { 0 };
	fvi_info hit = { 0 };
	query.thisobjnum = Players[Player_num].objnum;
	query.startseg = ship.segnum;
	query.p0 = &center;
	query.p1 = &ship.pos;
	query.rad = ship.size;
	query.flags = FQ_GET_SEGLIST;
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int fate = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(fate, &hit, observed);
	return fate == HIT_NONE && hit.hit_seg == ship.segnum;
}

static int secret_area_launch_link(const level_metadata_route_step *step, int face)
{
	if (!secret_area_wall_index_valid(face) || step->opened_link_count < 1 || step->opened_link_count > LEVEL_METADATA_MAX_ROUTE_LINKS)
		return 0;
	for (int i = 0; i < step->opened_link_count; ++i)
		if (step->opened_link_wall[i] == face && step->opened_link_seg[i] == Walls[face].segnum &&
		    step->opened_link_side[i] == Walls[face].sidenum &&
		    secret_area_wall_num(NULL, step->opened_link_seg[i], step->opened_link_side[i]) == face)
			return 1;
	return 0;
}

/* Compare only the equipped item, its cost and the exact pickup. This
 * check can run while a station command waits for a world change. */
int level_metadata_phoenix_supply(int index)
{
	const level_metadata_state *state = &Level_metadata_canonical_state;
	const int id = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	if (!Level_metadata_canonical_plan_summary_valid || !Current_mission || EMULATING_D1 || (Game_mode & GM_MULTI) ||
	    state->route_status != LEVEL_METADATA_ROUTE_OK || state->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS ||
	    index < 1 || index >= state->route_step_count || !state->route_steps[index].requires_phoenix ||
	    id < 0 || id >= N_weapon_types || Difficulty_level < 0 || Difficulty_level >= NDL)
		return -1;
	fix cost = Weapon_info[id].energy_usage;
	if (Difficulty_level < 2)
		cost = fixmul(cost, i2f(Difficulty_level + 2) / 4);
	if (Players[Player_num].energy < cost)
		return -1;
	if (Players[Player_num].primary_weapon_flags & HAS_FLAG(PHOENIX_INDEX))
		return 1;
	const level_metadata_route_step *item = &state->route_steps[index - 1];
	const int object_num = item->key_carrier_objnum;
	if (item->kind != LEVEL_METADATA_ROUTE_POWERUP || item->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP ||
	    !item->activation_pos_valid || object_num < 0 || object_num > Highest_object_index || object_num >= MAX_OBJECTS)
		return -1;
	const object *pickup = &Objects[object_num];
	return pickup->type == OBJ_POWERUP && pickup->id == POW_PHOENIX_WEAPON &&
	               !(pickup->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED | OF_EXPLODING)) &&
	               pickup->segnum == item->seg && pickup->pos.x == item->activation_pos[0] &&
	               pickup->pos.y == item->activation_pos[1] && pickup->pos.z == item->activation_pos[2]
	           ? 2
	           : -1;
}

/* Recheck one prepared aim and the actual linked gate. There is no
 * reflector search here, just the two emitters and at most two bounces. */
const level_metadata_route_step *level_metadata_phoenix_approach(int index, int source, int gate, unsigned char *observed, int *supply)
{
	if (!observed || !supply || !secret_area_wall_index_valid(source))
		return NULL;
	*supply = level_metadata_phoenix_supply(index);
	if (*supply < 0)
		return NULL;
	const level_metadata_route_step *shot = &Level_metadata_canonical_state.route_steps[index];
	if (shot->kind != LEVEL_METADATA_ROUTE_TRIGGER || shot->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    !shot->activation_pos_valid || !shot->aim_pos_valid || shot->requires_guided_missile || shot->requires_vulcan ||
	    shot->wait_for_phoenix_reflector || shot->wall_num != source || Walls[source].type != WALL_OVERLAY ||
	    secret_area_wall_num(NULL, Walls[source].segnum, Walls[source].sidenum) != source ||
	    shot->trigger_type != TT_OPEN_DOOR || shot->trigger_num < 0 || shot->trigger_num >= Num_triggers ||
	    shot->trigger_num != wall_trigger_index(Walls[source].trigger) || Triggers[shot->trigger_num].type != TT_OPEN_DOOR ||
	    !secret_area_launch_link(shot, gate) || !secret_area_wall_is_shootable_trigger(NULL, source) ||
	    !secret_area_phoenix_switch_hit(shot, observed))
		return NULL;
	return *supply == 1 ? shot : shot - 1;
}

int level_metadata_phoenix_reverse_available(void)
{
	const int weapon = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	if (EMULATING_D1 || (Game_mode & GM_MULTI) || weapon < 0 || weapon >= N_weapon_types ||
	    Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return 0;
#endif
	fix cost = Weapon_info[weapon].energy_usage;
	if (Difficulty_level < 2)
		cost = fixmul(cost, i2f(Difficulty_level + 2) / 4);
	return Players[Player_num].energy >= cost;
}

int level_metadata_phoenix_reverse_door(int source, int room, level_metadata_route_step *step, unsigned char *observed)
{
	if (!step || !observed || !level_metadata_phoenix_reverse_available() ||
	    !secret_area_wall_index_valid(source) || Walls[source].type != WALL_DOOR)
		return 0;
	memset(step, 0, sizeof(*step));
	step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	step->seg = room;
	step->wall_num = source;
	step->side = step->trigger_num = step->key_index = step->key_carrier_objnum = -1;
	step->requires_phoenix = 1;
	if (!secret_area_find_phoenix_shot(source, room, step->activation_pos, step->aim_pos, NULL, NULL))
		return 0;
	step->activation_pos_valid = step->aim_pos_valid = 1;
	if (!level_metadata_prepared_pose_reachable(step, observed))
		return 0;
	/* Watch the actual reflected route so that a changed blocker
	 * withdraws the instruction before a new shot is issued. */
	const int weapon = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	const vms_vector from = { step->activation_pos[0], step->activation_pos[1], step->activation_pos[2] };
	const vms_vector aim = { step->aim_pos[0], step->aim_pos[1], step->aim_pos[2] };
	vms_vector direction;
	vms_matrix orient, inverse;
	if (!vm_vec_normalized_dir(&direction, &aim, &from))
		return 0;
	vm_vector_2_matrix(&orient, &direction, NULL, NULL);
	vm_copy_transpose_matrix(&inverse, &orient);
	const fix radius = level_metadata_get_weapon_projectile_radius(weapon);
	for (int gun = 0; gun < 2; ++gun) {
		if (!secret_area_phoenix_hits_door(room, &from, &direction, &inverse, gun, source,
		                                   &Weapon_info[weapon], radius, NULL, NULL, observed))
			continue;
		step->label_pos_valid = 1;
		memcpy(step->label_pos, step->aim_pos, sizeof(step->label_pos));
		snprintf(step->label, sizeof(step->label), "Fire the Phoenix through the grate");
		return 1;
	}
	return 0;
}

/* The prepared path supplies candidates only. Trace every complete leg
 * against current geometry. Only a proved opening can be assumed on the
 * first leg, never on subsequent legs or on the pilot's route. */
static int secret_area_launch_hits(const level_metadata_route_step *shot, optional_switch *entry, const int pair[2], int closed, unsigned char *observed)
{
	const int count = shot->guided_missile_point_count;
	/* Only the canonical route uses the compact saved launch array. */
	if (count < 1 || count > (entry ? GUIDED_MISSILE_ROUTE_MAX_POINTS : LEVEL_METADATA_LAUNCH_POINTS))
		return 0;
	const int id = GUIDEDMISS_ID;
	const fix speed = Weapon_info[id].speed[Difficulty_level];
	const long long range = (long long) speed * Weapon_info[id].lifetime / F1_0;
	int room = shot->seg;
	vms_vector from = { shot->activation_pos[0], shot->activation_pos[1], shot->activation_pos[2] };
	const wall *target = &Walls[shot->wall_num];
	if (entry && shot->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR) {
		const guided_missile_route_point *origin = &entry->path.launch;
		from = (vms_vector) { origin->position[0], origin->position[1], origin->position[2] };
		if (entry->return_muzzle_segment >= 0 && count > 2)
			room = entry->return_muzzle_segment;
	}
	secret_area_open_walls opening = { pair, 2 };
	long long length = 0;
	fvi_query query = { 0 };
	query.thisobjnum = Players[Player_num].objnum;
	query.rad = level_metadata_get_weapon_projectile_radius(id);
	if (speed <= 0 || query.rad <= 0)
		return 0;
	for (int i = 0; i < count; ++i) {
		const guided_missile_route_point *p = entry ? &entry->path.points[i] : &Level_metadata_canonical_state.launch.points[i];
		if (p->segment < 0 || p->segment >= Num_segments)
			return 0;
		vms_vector to = { p->position[0], p->position[1], p->position[2] };
		const fix distance = vm_vec_dist(&from, &to);
		length += distance;
		if (distance <= 0 || length >= range || (!i && pair && !entry && (Walls[pair[0]].flags & WALL_DOOR_AUTO) && distance >= fixmul(DOOR_WAIT_TIME / 2, speed)))
			return 0;
		fvi_info hit = { 0 };
		query.flags = FQ_GET_SEGLIST | FQ_TRANSPOINT | FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
		query.p0 = &from;
		query.p1 = &to;
		query.startseg = room;
		if (!i && closed) {
			if (!level_metadata_analysis_consume_fvi())
				return 0;
			const int fate = find_vector_intersection(&query, &hit);
			secret_area_watch_shot_path(fate, &hit, observed);
			if (fate != HIT_WALL || hit.hit_side_seg != Walls[pair[0]].segnum || hit.hit_side != Walls[pair[0]].sidenum)
				return 0;
			query.flags |= FQ_PASSABLE_WALL_CALLBACK;
			query.wall_is_passable = secret_area_listed_wall_passable;
			query.wall_is_passable_user = &opening;
		}
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		if (entry && pair) {
			query.flags |= FQ_PASSABLE_WALL_CALLBACK;
			query.wall_is_passable = secret_area_listed_wall_passable;
			query.wall_is_passable_user = &opening;
		}
		const int fate = find_vector_intersection(&query, &hit);
		secret_area_watch_shot_path(fate, &hit, observed);
		if (entry) {
			/* A large blocker may project into the ray from an adjacent room. */
			if (fate == HIT_OBJECT && hit.hit_object >= 0 && hit.hit_object <= Highest_object_index) {
				entry->buddy_blocked = hit.hit_object == Buddy_objnum;
				const int room = Objects[hit.hit_object].segnum;
				if (room >= 0 && room < LEVEL_METADATA_MAX_SEGMENTS)
					entry->crossed[room / 8] |= 1u << (room % 8);
			}
			for (int j = 0; j < hit.n_segs && j < MAX_FVI_SEGS; ++j) {
				const int seg = hit.seglist[j];
				if (seg >= 0 && seg < LEVEL_METADATA_MAX_SEGMENTS)
					entry->crossed[seg / 8] |= 1u << (seg % 8);
			}
		}
		if (hit.n_segs >= MAX_FVI_SEGS)
			return 0;
		if (i + 1 == count) {
			if (fate != HIT_WALL || p->segment != target->segnum || hit.hit_side_seg != target->segnum || hit.hit_side != target->sidenum)
				return 0;
			if (shot->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR)
				return 1;
			fix u, v;
			segment *seg = &Segments[target->segnum];
			find_hitpoint_uv(&u, &v, NULL, &hit.hit_pnt, seg, target->sidenum, 0);
			return collide_effect_pixel_opaque((unsigned short) seg->sides[target->sidenum].tmap_num2, u, v);
		}
		if (fate != HIT_NONE || hit.hit_seg != p->segment || find_point_seg(&to, p->segment) != p->segment)
			return 0;
		from = to;
		room = p->segment;
	}
	return 0;
}

/* The route stores the projectile's first point. Turn its launch origin
 * into a ship stance for the barrel the stock weapon will fire next. */
static int guided_door_stance(optional_switch *entry, int supply, unsigned char *observed)
{
	const guided_missile_route *path = &entry->path;
	level_metadata_route_step *step = &entry->step;
	const int extended = entry->return_muzzle_segment >= 0 && path->point_count > 2;
	if (!ConsoleObject || !Player_ship || (!extended && path->point_count != 2) || path->launch.segment != step->seg)
		return 0;
	vms_vector origin = { path->launch.position[0], path->launch.position[1], path->launch.position[2] };
	const vms_vector aim = { path->points[0].position[0], path->points[0].position[1], path->points[0].position[2] };
	object ship = *ConsoleObject;
	ship.segnum = step->seg;
	vms_vector direction;
	if (!vm_vec_normalized_dir(&direction, &aim, &origin))
		return 0;
	vm_vector_2_matrix(&ship.orient, &direction, NULL, NULL);
	vms_matrix inverse;
	vm_copy_transpose_matrix(&inverse, &ship.orient);
	const int gun = 4 + (supply == GUIDED_PICKUP ? (Missile_gun & 1) : supply == GUIDED_HELD_OTHER_BARREL);
	vms_vector point = Player_ship->gun_points[gun], offset;
#ifdef DXX_XL_RUNTIME
	xl_model_gun_point(&ship, gun, &point);
#endif
	vm_vec_rotate(&offset, &point, &inverse);
	vm_vec_sub(&ship.pos, &origin, &offset);
	step->activation_pos[0] = ship.pos.x;
	step->activation_pos[1] = ship.pos.y;
	step->activation_pos[2] = ship.pos.z;
	if (!level_metadata_prepared_pose_reachable(step, observed))
		return 0;
	/* Match the native firing function's initial muzzle query. */
	fvi_query query = { 0 };
	fvi_info hit = { 0 };
	query.p0 = &ship.pos;
	query.p1 = &origin;
	query.startseg = ship.segnum;
	query.thisobjnum = Players[Player_num].objnum;
	query.rad = 0x10;
	query.flags = FQ_GET_SEGLIST | FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int fate = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(fate, &hit, observed);
	if (extended)
		return fate == HIT_NONE && hit.hit_seg == entry->return_muzzle_segment && hit.n_segs < MAX_FVI_SEGS;
	return fate == HIT_NONE && hit.hit_seg == ship.segnum && hit.n_segs == 1;
}

const level_metadata_route_step *level_metadata_guided_approach(int source, int gate, unsigned char *observed, int *room, int *supply)
{
	optional_switch *entry = optional_switch_for(source);
	if (entry && observed && room && supply) {
		const level_metadata_route_step *step = &entry->step;
		if (step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR) {
			if (gate < 0 || guided_door_front(source) != gate ||
			    gate >= LEVEL_METADATA_MAX_WALLS || source < 0 || source >= LEVEL_METADATA_MAX_WALLS)
				return NULL;
			observed[source] = observed[gate] = 1;
		} else if (!optional_switch_link(source, gate, step->trigger_type) || step->trigger_num != wall_trigger_index(Walls[source].trigger))
			return NULL;
		*room = step->seg;
		*supply = level_metadata_guided_supply(source);
		memset(entry->crossed, 0, sizeof(entry->crossed));
		entry->buddy_blocked = 0;
		int pair[2];
		const level_metadata_route_step *contact = NULL;
		if (entry->contact_step) {
			const level_metadata_state *state = &Level_metadata_canonical_state;
			const int i = entry->contact_step;
			if (i < 1 || i + 2 >= state->route_step_count || i + 2 >= LEVEL_METADATA_MAX_ROUTE_STEPS ||
			    state->route_steps[i + 2].wall_num != source || !guided_partition(&state->route_steps[i], pair))
				return NULL;
			observed[pair[0]] = observed[pair[1]] = 1;
			if (Walls[pair[0]].type == WALL_CLOSED && Walls[pair[1]].type == WALL_CLOSED)
				contact = &state->route_steps[i];
			else if (Walls[pair[0]].type != WALL_OPEN || Walls[pair[1]].type != WALL_OPEN)
				return NULL;
		}
		if (Optional_guidance.cover_back >= 0) {
			const level_metadata_route_step *cover = &Optional_guidance.cover;
			pair[0] = cover->wall_num;
			pair[1] = Optional_guidance.cover_back;
			if (!secret_area_wall_index_valid(pair[0]) || !secret_area_wall_index_valid(pair[1]) ||
			    Walls[pair[0]].type != WALL_BLASTABLE || Walls[pair[1]].type != WALL_BLASTABLE)
				return NULL;
			observed[pair[0]] = observed[pair[1]] = 1;
			if (!((Walls[pair[0]].flags & WALL_BLASTED) && (Walls[pair[1]].flags & WALL_BLASTED))) {
				if (!secret_area_wall_can_be_damaged(NULL, pair[0]) || !secret_area_wall_can_be_damaged(NULL, pair[1]) ||
				    !level_metadata_prepared_pose_reachable(cover, observed) || !cover_hit(cover, observed))
					return NULL;
				contact = cover;
			}
		}
		if (*supply <= 0 ||
		    !(step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR ? guided_door_stance(entry, *supply, observed) : level_metadata_prepared_pose_reachable(step, observed)) ||
		    !secret_area_launch_hits(step, entry, contact ? pair : NULL, 0, observed))
			return NULL;
		if (*supply == GUIDED_PICKUP && !level_metadata_prepared_pose_reachable(&Optional_guidance.pickup, observed))
			return NULL;
		if (contact)
			return contact;
		return *supply == GUIDED_PICKUP ? &Optional_guidance.pickup : step;
	}
	const int index = secret_area_guided_step();
	if (!index && supply)
		*supply = level_metadata_guided_supply(source);
	if (!index || !observed || !room || !supply || !secret_area_wall_index_valid(source))
		return NULL;
	const level_metadata_route_step *shot = &Level_metadata_canonical_state.route_steps[index];
	const level_metadata_route_step *door = shot - 1;
	if (shot->kind != LEVEL_METADATA_ROUTE_TRIGGER || shot->wall_num != source || !shot->requires_guided_missile ||
	    shot->requires_phoenix || shot->requires_vulcan || Walls[source].type != WALL_OVERLAY ||
	    secret_area_wall_num(NULL, Walls[source].segnum, Walls[source].sidenum) != source ||
	    shot->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH || shot->trigger_type != TT_OPEN_WALL ||
	    shot->trigger_num < 0 || shot->trigger_num >= Num_triggers || shot->trigger_num != wall_trigger_index(Walls[source].trigger) ||
	    Triggers[shot->trigger_num].type != TT_OPEN_WALL || !secret_area_launch_link(shot, gate) ||
	    !secret_area_wall_is_shootable_trigger(NULL, source) || !shot->aim_pos_valid ||
	    door->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR || door->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    !door->activation_pos_valid || !door->aim_pos_valid || door->seg != shot->seg || door->trigger_num >= 0 ||
	    door->requires_guided_missile || door->requires_phoenix || door->requires_vulcan || door->side >= 0 ||
	    memcmp(door->activation_pos, shot->activation_pos, sizeof(door->activation_pos)) ||
	    !secret_area_launch_link(door, door->wall_num))
		return NULL;
	const wall *front = &Walls[door->wall_num];
	const int other = Segments[front->segnum].children[front->sidenum];
	if (other < 0 || other >= Num_segments)
		return NULL;
	const int back = find_connect_side(&Segments[front->segnum], &Segments[other]);
	const int pair[] = { door->wall_num, secret_area_wall_num(NULL, other, back) };
	if (!secret_area_launch_link(door, pair[1]) || pair[0] == pair[1])
		return NULL;
	for (int i = 0; i < 2; ++i) {
		observed[pair[i]] = 1;
		const wall *w = &Walls[pair[i]];
		if (w->type != WALL_DOOR || w->keys != KEY_NONE || (w->flags & WALL_DOOR_LOCKED) ||
		    wall_trigger_index(w->trigger) >= 0 || w->state != front->state)
			return NULL;
	}
	*room = shot->seg;
	*supply = level_metadata_guided_supply(source);
	const int closed = front->state == WALL_DOOR_CLOSED;
	if (*supply <= 0 || !level_metadata_prepared_pose_reachable(shot, observed))
		return NULL;
	if (closed) {
		const int laser = secret_area_launch_laser();
		for (int gun = 0; gun < 2; ++gun)
			if (laser < 0 || !secret_area_emitter_reaches_door(door->seg, door->activation_pos, door->wall_num, door->aim_pos, observed, laser, gun))
				return NULL;
	} else if (!(WALL_IS_DOORWAY(&Segments[front->segnum], front->sidenum) & WID_FLY_FLAG))
		return NULL;
	if (!secret_area_launch_hits(shot, NULL, pair, closed, observed))
		return NULL;
	if (*supply == GUIDED_PICKUP)
		return level_metadata_prepared_pose_reachable(shot - 2, observed) ? shot - 2 : NULL;
	return closed ? door : shot;
}
#endif

#ifdef DXX_BUILD_DESCENT_II
/* A switch beyond a transparent barrier can be covered by an ordinary
 * keyed door. Prove the shot on the current door and project only its
 * two faces for the subsequent switch check. Never change live walls. */
static int secret_area_switch_obstruction(int room, int source, const int *pose, int opening, unsigned char *observed, int laser)
{
	if (!observed || !Current_mission || (Game_mode & GM_MULTI) || room < 0 || room >= Num_segments ||
	    !secret_area_wall_index_valid(source) || !secret_area_wall_is_shootable_trigger(NULL, source))
		return -1;
	const int target = Walls[source].segnum, side = Walls[source].sidenum;
	if (target < 0 || target >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
	    Segments[target].sides[side].wall_num != source)
		return -1;
	vms_vector from, point;
	if (pose)
		from = (vms_vector) { pose[0], pose[1], pose[2] };
	else
		compute_segment_center(&from, &Segments[room]);
	compute_center_point_on_side(&point, &Segments[target], side);
	if (find_point_seg(&from, room) != room)
		return -1;
	fvi_query ray = { 0 };
	fvi_info hit = { 0 };
	ray.p0 = &from;
	ray.p1 = &point;
	ray.startseg = room;
	ray.thisobjnum = -1;
	ray.rad = level_metadata_switch_projectile_radius();
	ray.flags = FQ_TRANSPOINT | FQ_GET_SEGLIST;
	if (!level_metadata_analysis_consume_fvi())
		return -1;
	const int fate = find_vector_intersection(&ray, &hit);
	secret_area_watch_shot_path(fate, &hit, observed);
	const int front = hit.hit_side_seg, face = hit.hit_side;
	if (fate != HIT_WALL || (front == room && opening < 0) || front < 0 || front >= Num_segments || face < 0 || face >= MAX_SIDES_PER_SEGMENT)
		return -1;
	const int wall = Segments[front].sides[face].wall_num, rear = Segments[front].children[face];
	if (!secret_area_wall_index_valid(wall) || rear < 0 || rear >= Num_segments ||
	    Walls[wall].segnum != front || Walls[wall].sidenum != face)
		return -1;
	if (opening >= 0) {
		if (wall != opening || Walls[wall].type != (front == room || laser >= 0 ? WALL_DOOR : WALL_CLOSED))
			return -1;
	} else if (Walls[wall].type != WALL_DOOR || Walls[wall].state != WALL_DOOR_CLOSED ||
	           (Walls[wall].flags & (WALL_DOOR_LOCKED | WALL_DOOR_OPENED)) || secret_area_wall_trigger(NULL, wall) >= 0 ||
	           (Walls[wall].keys != KEY_BLUE && Walls[wall].keys != KEY_GOLD && Walls[wall].keys != KEY_RED))
		return -1;
	const int reverse = find_connect_side(&Segments[front], &Segments[rear]);
	if (reverse < 0)
		return -1;
	const int back = Segments[rear].sides[reverse].wall_num;
	if (!secret_area_wall_index_valid(back) || Walls[back].type != Walls[wall].type ||
	    Walls[back].segnum != rear || Walls[back].sidenum != reverse)
		return -1;
	observed[back] = 1;
	if (front == room || laser >= 0) {
		if (rear != target)
			return -1;
		/* Project only the two locked faces the contact will open.
		 * A timed shutter could close again before the player returns. */
		for (int i = 0; i < 2; ++i) {
			const int face_num = i ? back : wall;
			if (Walls[face_num].state != WALL_DOOR_CLOSED || Walls[face_num].keys != KEY_NONE ||
			    (Walls[face_num].flags & (WALL_DOOR_LOCKED | WALL_DOOR_AUTO | WALL_DOOR_OPENED)) != WALL_DOOR_LOCKED ||
			    secret_area_wall_trigger(NULL, face_num) >= 0)
				return -1;
		}
	}
	if (pose && opening < 0 && (Walls[wall].flags & WALL_DOOR_AUTO) &&
	    (FLARE_ID >= N_weapon_types || Difficulty_level < 0 || Difficulty_level >= NDL ||
	     vm_vec_dist(&from, &point) >= fixmul(DOOR_WAIT_TIME / 2, Weapon_info[FLARE_ID].speed[Difficulty_level])))
		return -1;
	const int position[3] = { from.x, from.y, from.z }, aim[3] = { point.x, point.y, point.z };
	int door[3];
	if (opening < 0 &&
	    (!secret_area_side_center(NULL, front, face, door) ||
	     !secret_area_wall_shootable_from_live_pose(NULL, room, position, wall) ||
	     !secret_area_emitter_reaches_door(room, position, wall, door, observed, FLARE_ID, 6)))
		return -1;
	secret_area_open_door_pair pair = { { front, rear }, { 1u << face, 1u << reverse } };
	ray.flags |= FQ_PASSABLE_WALL_CALLBACK;
	ray.wall_is_passable = secret_area_projects_door_face;
	ray.wall_is_passable_user = &pair;
	if (secret_area_opaque_switch_hit(ray, target, side, &point, observed, 0) != 1)
		return -1;
	const int hits = laser >= 0 ? secret_area_emitter_through(room, position, source, aim, observed, laser, 0, &pair, NULL, 1, 0)
	                            : secret_area_emitter_reaches_face(room, position, source, aim, observed, FLARE_ID, 6, &pair);
	return hits ? wall : -1;
}

int level_metadata_current_switch_door(int room, int source, const int *pose, unsigned char *observed)
{
	return secret_area_switch_obstruction(room, source, pose, -1, observed, -1);
}

static int secret_area_alcove_back(int room, int source, int door)
{
	if (!Current_mission || (Game_mode & GM_MULTI) || room < 0 || room >= Num_segments ||
	    !secret_area_wall_index_valid(door) || !secret_area_wall_index_valid(source) ||
	    !secret_area_wall_is_shootable_trigger(NULL, source))
		return -1;
	const int front = Walls[door].segnum, face = Walls[door].sidenum;
	const int target = Walls[source].segnum, side = Walls[source].sidenum;
	if (front < 0 || front >= Num_segments || face < 0 || face >= MAX_SIDES_PER_SEGMENT ||
	    target < 0 || target >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
	    Segments[front].sides[face].wall_num != door || Segments[target].sides[side].wall_num != source ||
	    Segments[front].children[face] != target)
		return -1;
	const int reverse = find_connect_side(&Segments[front], &Segments[target]);
	if (reverse < 0)
		return -1;
	const int back = Segments[target].sides[reverse].wall_num;
	if (!secret_area_wall_index_valid(back) || Walls[back].segnum != target || Walls[back].sidenum != reverse)
		return -1;
	return back;
}

int level_metadata_shutter_pose(int room, int door, int source, int unlock, unsigned char *observed, int position[3])
{
	const int back = secret_area_alcove_back(room, source, door);
	if (back < 0 || !observed || !position)
		return 0;
	const int front = Walls[door].segnum, face = Walls[door].sidenum;
	const int target = Walls[source].segnum, side = Walls[source].sidenum;
	const int reverse = Walls[back].sidenum;
	const int live = secret_area_side_is_flyable(NULL, front, face) &&
	                 secret_area_side_is_flyable(NULL, target, reverse);
	for (int i = 0; i < 2; ++i) {
		const int w = i ? back : door;
		if (Walls[w].type != WALL_DOOR || Walls[w].keys != KEY_NONE ||
		    (!live && Walls[w].state != WALL_DOOR_CLOSED) || (Walls[w].flags & WALL_DOOR_AUTO) ||
		    secret_area_wall_trigger(NULL, w) >= 0)
			return GUIDEBOT_SHUTTER_BLOCKED;
		observed[w] = 1;
	}
	int center[3], aim[3], panel[3];
	if (!secret_area_segment_center(NULL, room, center) || !secret_area_side_center(NULL, front, face, aim) ||
	    !secret_area_side_center(NULL, target, side, panel))
		return GUIDEBOT_SHUTTER_BLOCKED;
	if (unlock >= 0) {
		int from[3], address[3];
		secret_area_open_door_pair actual = { 0 };
		if (!secret_area_wall_index_valid(unlock) ||
		    !secret_area_segment_center(NULL, Walls[unlock].segnum, from) ||
		    !secret_area_side_center(NULL, Walls[unlock].segnum, Walls[unlock].sidenum, address) ||
		    !secret_area_emitter_reaches_face(Walls[unlock].segnum, from, unlock, address, observed, FLARE_ID, 6, &actual))
			return GUIDEBOT_SHUTTER_BLOCKED;
	}
	/* Test one pair of lateral offsets. Use exactly the same position
	 * for the door and the switch, and no virtual faces after opening. */
	const int entry = find_connect_side(&Segments[front], &Segments[room]);
	if (entry < 0)
		return GUIDEBOT_SHUTTER_BLOCKED;
	const int lateral = entry == 4 || entry == 5 ? 3 : 5;
	for (int j = 0; j < 2; ++j) {
		int point[3];
		if (!secret_area_side_center(NULL, room, j ? Side_opposite[lateral] : lateral, point))
			continue;
		for (int k = 0; k < 3; ++k)
			position[k] = (int) (((long long) center[k] * 3 + point[k]) / 4);
		level_metadata_route_step stance = { 0 };
		stance.seg = room;
		stance.activation_pos_valid = 1;
		memcpy(stance.activation_pos, position, sizeof(stance.activation_pos));
		if (!level_metadata_prepared_pose_reachable(&stance, observed))
			continue;
		secret_area_open_door_pair pair = { { front, target }, { 0, 0 } };
		if (live) {
			if (secret_area_live_switch_center_hit(NULL, room, position, source, observed) &&
			    secret_area_emitter_reaches_face(room, position, source, panel, observed, FLARE_ID, 6, &pair))
				return GUIDEBOT_SHUTTER_OPEN;
			continue;
		}
		if (!secret_area_wall_shootable_from_live_pose(NULL, room, position, door) ||
		    !secret_area_emitter_reaches_door(room, position, door, aim, observed, FLARE_ID, 6))
			continue;
		pair.faces[0] = 1u << face;
		pair.faces[1] = 1u << reverse;
		vms_vector from = { position[0], position[1], position[2] };
		vms_vector dest = { panel[0], panel[1], panel[2] };
		fvi_query ray = { 0 };
		ray.startseg = room;
		ray.p0 = &from;
		ray.p1 = &dest;
		ray.flags = FQ_GET_SEGLIST | FQ_TRANSPOINT | FQ_PASSABLE_WALL_CALLBACK;
		ray.wall_is_passable = secret_area_projects_door_face;
		ray.wall_is_passable_user = &pair;
		ray.thisobjnum = -1;
		ray.rad = level_metadata_switch_projectile_radius();
		if (secret_area_opaque_switch_hit(ray, target, side, &dest, observed, 0) == 1 &&
		    secret_area_emitter_reaches_face(room, position, source, panel, observed, FLARE_ID, 6, &pair))
			return GUIDEBOT_SHUTTER_CLOSED;
	}
	return GUIDEBOT_SHUTTER_BLOCKED;
}

/* The entrance has already been proved reachable. Permit just the
 * reciprocal door faces when checking the follow-up switch hit. */
int level_metadata_check_alcove_shot(int room, int source, int door, int check, const int *entry, unsigned char *observed)
{
	const int back = secret_area_alcove_back(room, source, door);
	if (back < 0 || !observed)
		return 0;
	const int front = Walls[door].segnum, face = Walls[door].sidenum;
	const int target = Walls[source].segnum, side = Walls[source].sidenum;
	const int reverse = Walls[back].sidenum;
	for (int i = 0; i < 2; ++i) {
		const int w = i ? back : door;
		if (Walls[w].type != WALL_DOOR || Walls[w].state != WALL_DOOR_CLOSED || Walls[w].keys != KEY_NONE ||
		    (Walls[w].flags & (WALL_DOOR_LOCKED | WALL_DOOR_OPENED)) || secret_area_wall_trigger(NULL, w) >= 0)
			return 0;
		observed[w] = 1;
	}
	vms_vector from, point;
	if (entry && check != GUIDEBOT_ALCOVE_DOOR) {
		room = front;
		from = (vms_vector) { entry[0], entry[1], entry[2] };
	} else
		compute_segment_center(&from, &Segments[room]);
	compute_center_point_on_side(&point, &Segments[target], side);
	const int position[3] = { from.x, from.y, from.z }, aim[3] = { point.x, point.y, point.z };
	if (check == GUIDEBOT_ALCOVE_DOOR) {
		int hit[3];
		return secret_area_side_center(NULL, front, face, hit) &&
		       secret_area_emitter_reaches_door(room, position, door, hit, observed, FLARE_ID, 6);
	}
	secret_area_open_door_pair pair = { { front, target }, { 1u << face, 1u << reverse } };
	if (check == GUIDEBOT_ALCOVE_EMITTER) {
		if ((Walls[door].flags & WALL_DOOR_AUTO) &&
		    (FLARE_ID >= N_weapon_types || Difficulty_level < 0 || Difficulty_level >= NDL ||
		     vm_vec_dist(&from, &point) >= fixmul(DOOR_WAIT_TIME / 2, Weapon_info[FLARE_ID].speed[Difficulty_level])))
			return 0;
		return secret_area_emitter_reaches_face(room, position, source, aim, observed, FLARE_ID, 6, &pair);
	}
	fvi_query ray = { 0 };
	ray.p0 = &from;
	ray.p1 = &point;
	ray.startseg = room;
	ray.thisobjnum = -1;
	ray.rad = level_metadata_switch_projectile_radius();
	ray.flags = FQ_TRANSPOINT | FQ_GET_SEGLIST;
	if (check == GUIDEBOT_ALCOVE_BLOCKER) {
		fvi_info hit = { 0 };
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		const int fate = find_vector_intersection(&ray, &hit);
		secret_area_watch_shot_path(fate, &hit, observed);
		return fate == HIT_WALL && hit.hit_side_seg == front && hit.hit_side == face;
	}
	ray.flags |= FQ_PASSABLE_WALL_CALLBACK;
	ray.wall_is_passable = secret_area_projects_door_face;
	ray.wall_is_passable_user = &pair;
	return check == GUIDEBOT_ALCOVE_CENTER && secret_area_opaque_switch_hit(ray, target, side, &point, observed, 0) == 1;
}

/* The search has already established an action that removes the
 * paired entrance. Check only the dependency here. A new request
 * after removal must verify the actual wall again before guiding to it. */
static int secret_area_recess_after_open(int entry, const int position[3], int cover, int wall,
                                         const int center[3], unsigned char *observed)
{
	const int room = Walls[wall].segnum;
	const int front = find_connect_side(&Segments[room], &Segments[entry]);
	const int rear = find_connect_side(&Segments[entry], &Segments[room]);
	if (front < 0 || rear < 0 || Segments[entry].sides[front].wall_num != cover ||
	    !secret_area_wall_index_valid(cover) || Walls[cover].type != WALL_CLOSED ||
	    Walls[cover].segnum != entry || Walls[cover].sidenum != front)
		return 0;
	const int other = Segments[room].sides[rear].wall_num;
	if (!secret_area_wall_index_valid(other) || Walls[other].type != WALL_CLOSED ||
	    Walls[other].segnum != room || Walls[other].sidenum != rear)
		return 0;
	observed[cover] = observed[other] = 1;
	vms_vector origin = { position[0], position[1], position[2] };
	vms_vector dest = { center[0], center[1], center[2] };
	vms_vector dir;
	if (!secret_area_position_occupiable_cached(entry, &origin, secret_area_player_radius()) ||
	    !vm_vec_normalized_dir(&dir, &dest, &origin))
		return 0;
	vm_vec_scale_add2(&dest, &dir, F1_0);
	const int faces[] = { cover, other };
	secret_area_open_walls open = { faces, 2 };
	fvi_query query = { 0 };
	query.p0 = &origin;
	query.p1 = &dest;
	query.startseg = entry;
	query.thisobjnum = -1;
	query.flags = FQ_GET_SEGLIST | FQ_PASSABLE_WALL_CALLBACK;
	query.rad = level_metadata_switch_projectile_radius();
	query.wall_is_passable = secret_area_listed_wall_passable;
	query.wall_is_passable_user = &open;
	fvi_info hit = { 0 };
	if (!level_metadata_analysis_consume_fvi())
		return 0;
	const int fate = find_vector_intersection(&query, &hit);
	secret_area_watch_shot_path(fate, &hit, observed);
	return fate == HIT_WALL && hit.hit_side_seg == room && hit.hit_side == Walls[wall].sidenum &&
	       secret_area_emitter_through(entry, position, wall, center, observed, FLARE_ID, 6, NULL, &open, 0, 0);
}

/* A closed door or side wall can overlap the room center. Try the
 * opposite entrance, or the only open entrance of a bent recess.
 * A supplied cover identifies a previously resolved entrance. Keep
 * the live geometry intact for both contact checks. */
int level_metadata_current_recess_shot(int wall, int cover, unsigned char *observed, int position[3], int aim[3])
{
	if (!observed || !Current_mission || (Game_mode & GM_MULTI) || !secret_area_wall_index_valid(wall))
		return -1;
	const int room = Walls[wall].segnum, side = Walls[wall].sidenum;
	if (room < 0 || room >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
	    Segments[room].sides[side].wall_num != wall)
		return -1;
	object ship = { 0 };
	ship.segnum = room;
	ship.size = secret_area_player_radius();
	compute_segment_center(&ship.pos, &Segments[room]);
	if (!route_object_intersects_blocking_wall(&ship))
		return -1;
	secret_area_watch_shot_room(room, observed);
	int entry = -1;
	for (int i = 0; i < MAX_SIDES_PER_SEGMENT; ++i) {
		const int child = Segments[room].children[i];
		if (i == side || child < 0 || child >= Num_segments)
			continue;
		const int back = find_connect_side(&Segments[room], &Segments[child]);
		if (back < 0)
			continue;
		if (cover >= 0) {
			if (Segments[child].sides[back].wall_num != cover)
				continue;
		} else if (!secret_area_side_is_flyable(NULL, room, i) || !secret_area_side_is_flyable(NULL, child, back))
			continue;
		if (i == Side_opposite[side]) {
			entry = child;
			break;
		}
		entry = entry == -1 ? child : -2;
	}
	secret_area_watch_shot_room(entry, observed);
	int center[3];
	if (entry < 0 || !secret_area_segment_center(NULL, entry, position) || !secret_area_side_center(NULL, room, side, center))
		return -1;
	if (cover >= 0 && Walls[wall].type == WALL_BLASTABLE &&
	    secret_area_recess_after_open(entry, position, cover, wall, center, observed)) {
		memcpy(aim, center, sizeof(center));
		return entry;
	}
	if (!secret_area_wall_shootable_from_live_pose(NULL, entry, position, wall)) {
		/* The entrance can also have a pinched center. Try one point
		 * halfway to the shared face, staying inside the entrance room.
		 * Keep the same clear approach and exact contact requirements. */
		int portal[3];
		const int back = find_connect_side(&Segments[room], &Segments[entry]);
		if (cover >= 0 || Walls[wall].type != WALL_BLASTABLE || back < 0 ||
		    !secret_area_side_center(NULL, entry, back, portal))
			return -1;
		vms_vector origin = { position[0], position[1], position[2] };
		for (int i = 0; i < 3; ++i)
			position[i] = (int) (((long long) position[i] + portal[i]) / 2);
		if (!secret_area_passage_join(entry, position, &origin, ship.size, 1) ||
		    !secret_area_wall_shootable_from_live_pose(NULL, entry, position, wall))
			return -1;
		memcpy(aim, center, sizeof(center));
		return secret_area_emitter_reaches_door(entry, position, wall, aim, observed, FLARE_ID, 6) ? entry : -1;
	}
	memcpy(aim, center, sizeof(center));
	if (secret_area_emitter_reaches_door(entry, position, wall, aim, observed, FLARE_ID, 6))
		return entry;
	/* A shallow destructible face may admit the cockpit ray but clip
	 * the offset launch. Keep the same stance and verify the exact
	 * face before exposing an alternate point to the player. */
	if (Walls[wall].type == WALL_BLASTABLE) {
		for (int i = 0; i < 4; ++i) {
			const vms_vector *corner = &Vertices[Segments[room].verts[Side_to_verts[side][i]]];
			aim[0] = (int) (((long long) center[0] + corner->x) / 2);
			aim[1] = (int) (((long long) center[1] + corner->y) / 2);
			aim[2] = (int) (((long long) center[2] + corner->z) / 2);
			if (secret_area_emitter_reaches_door(entry, position, wall, aim, observed, FLARE_ID, 6))
				return entry;
		}
	}
	return -1;
}

/* D1 uses the energy cost of the primary laser and the projectile of
 * the installed level. A change within the same energy band is immaterial. */
int level_metadata_door_laser(void)
{
	if (!Current_mission || !EMULATING_D1 || !ConsoleObject || Difficulty_level < 0 || Difficulty_level >= NDL)
		return -1;
	const player *pilot = &Players[Player_num];
	const int id = Primary_weapon_to_weapon_info[LASER_INDEX];
	const int level = pilot->laser_level;
	if (!(pilot->primary_weapon_flags & (1 << LASER_INDEX)) || id < 0 || id >= N_weapon_types ||
	    level < 0 || level > MAX_LASER_LEVEL || LASER_ID_L1 + level >= N_weapon_types ||
	    pilot->primary_ammo[LASER_INDEX] < Weapon_info[id].ammo_usage)
		return -1;
	fix cost = Weapon_info[id].energy_usage;
	if (Difficulty_level < 2)
		cost = fixmul(cost, i2f(Difficulty_level + 2) / 4);
	return pilot->energy < cost ? -1 : level + 1;
}

/* Only use the prepared shot as a candidate. Opening this particular
 * door still requires a clear hull, current launch and exact contact */
static const level_metadata_route_step *secret_area_reverse_door(int wall, int source, unsigned char *observed, int *missed, int *laser)
{
	const level_metadata_state *route = &Level_metadata_canonical_state;
	if (!observed || !missed || !Level_metadata_canonical_plan_summary_valid || !secret_area_wall_index_valid(wall) ||
	    !Current_mission || (Game_mode & GM_MULTI) ||
	    route->route_status != LEVEL_METADATA_ROUTE_OK || route->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS ||
	    Walls[wall].type != WALL_DOOR || !!(Walls[wall].flags & WALL_DOOR_LOCKED) != (source >= 0) || Walls[wall].keys != KEY_NONE)
		return NULL;
	for (int i = 1; i < route->route_step_count; ++i) {
		const level_metadata_route_step *step = &route->route_steps[i];
		if (step->kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR ||
		    step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
		    step->wall_num != wall || step->trigger_num >= 0 || step->side >= 0 || step->seg < 0 || step->seg >= Num_segments ||
		    step->path_terminal_segment != step->seg || step->seg == Walls[wall].segnum ||
		    step->requires_guided_missile || step->requires_phoenix || step->requires_vulcan ||
		    !step->activation_pos_valid || !step->aim_pos_valid)
			continue;
		if (source >= 0) {
			const level_metadata_route_step *prior = step - 1;
			if (!secret_area_wall_index_valid(source) || prior->kind != LEVEL_METADATA_ROUTE_TRIGGER || prior->wall_num != source ||
			    prior->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
			    prior->trigger_num != secret_area_wall_trigger(NULL, source) ||
			    prior->seg != Walls[source].segnum || !secret_area_launch_link(prior, wall) ||
			    prior->requires_guided_missile || prior->requires_phoenix || prior->requires_vulcan)
				continue;
		}
		const int flare = secret_area_emitter_reaches_door(step->seg, step->activation_pos, wall, step->aim_pos,
		                                                   observed, FLARE_ID, 6);
		if ((flare || (EMULATING_D1 && laser)) &&
		    secret_area_wall_shootable_from_live_pose(NULL, step->seg, step->activation_pos, wall)) {
			if (flare)
				return step;
			/* Both laser bolts fire together. Either may clear a grate
			 * that blocks the offset flare from this exact pose. */
			if (level_metadata_prepared_pose_reachable(step, observed)) {
				*laser = level_metadata_door_laser();
				if (*laser > 0) {
					const int id = LASER_ID_L1 + *laser - 1;
					for (int gun = 0; gun < 2; ++gun)
						if (secret_area_emitter_reaches_door(step->seg, step->activation_pos, wall,
						                                     step->aim_pos, observed, id, gun))
							return step;
				}
			}
		}
		/* A narrow window can expose the prepared aiming point but
		 * hide the center. Require the same live aim, clear stance
		 * and exact first contact, including intervening objects. */
		if (flare && source < 0) {
			int aim[3];
			if (level_metadata_prepared_pose_reachable(step, observed) &&
			    level_metadata_door_shot_aim_from_position(step->seg, step->activation_pos, wall, aim) &&
			    !memcmp(aim, step->aim_pos, sizeof(aim)) &&
			    secret_area_emitter_through(step->seg, step->activation_pos, wall, aim, observed,
			                                FLARE_ID, 6, NULL, NULL, 0, 1))
				return step;
		}
		*missed = 1;
		return NULL;
	}
	return NULL;
}

const level_metadata_route_step *level_metadata_current_remote_door(int wall, unsigned char *observed, int *missed, int *laser)
{
	return secret_area_reverse_door(wall, -1, observed, missed, laser);
}

const level_metadata_route_step *level_metadata_unlock_door(int back, int source, unsigned char *observed)
{
	int missed = 0;
	return secret_area_reverse_door(back, source, observed, &missed, NULL);
}
#endif

static int secret_area_wall_potentially_shootable_from_position(
    void *user, int seg, const int from_pos[3], int wall_num)
{
	(void) user;
	return level_metadata_wall_potentially_shootable_from_position(
	    seg, from_pos, wall_num);
}

static int secret_area_wall_conditionally_shootable_from_position(
    void *user, int seg, const int from_pos[3], int wall_num, int flags)
{
	(void) user;
	return level_metadata_wall_conditionally_shootable_from_position(
	    seg, from_pos, wall_num, flags);
}

static int secret_area_wall_first_shot_blocker_from_position(
    void *user, int seg, const int from_pos[3], int wall_num)
{
	(void) user;
	return level_metadata_wall_first_shot_blocker_from_position(
	    seg, from_pos, wall_num);
}

static int secret_area_wall_shot_incidence_cosine(
    void *user, const int from_pos[3], int wall_num)
{
	vms_vector direction;
	vms_vector from;
	vms_vector target;
	fix first;
	fix second;
	int wall_seg;
	int wall_side;

	(void) user;
	if (!from_pos || !secret_area_wall_index_valid(wall_num))
		return F1_0;
	wall_seg = Walls[wall_num].segnum;
	wall_side = Walls[wall_num].sidenum;
	if (wall_seg < 0 || wall_seg >= Num_segments || wall_side < 0 ||
	    wall_side >= MAX_SIDES_PER_SEGMENT)
		return F1_0;
	from.x = from_pos[0];
	from.y = from_pos[1];
	from.z = from_pos[2];
	compute_center_point_on_side(&target, &Segments[wall_seg], wall_side);
	if (!vm_vec_normalized_dir(&direction, &target, &from))
		return F1_0;
	first = vm_vec_dot(
	    &direction, &Segments[wall_seg].sides[wall_side].normals[0]);
	second = vm_vec_dot(
	    &direction, &Segments[wall_seg].sides[wall_side].normals[1]);
	if (first < 0)
		first = -first;
	if (second < 0)
		second = -second;
	return first > second ? first : second;
}

static int secret_area_wall_shootable_without_transparency_from_position(
    void *user, int seg, const int from_pos[3], int wall_num)
{
	(void) user;
	return level_metadata_wall_shootable_from_position_impl(
	    seg, from_pos, wall_num, 0, 0, LEVEL_METADATA_VISIBILITY_SCAN);
}

static int secret_area_trigger_opens_side(int trigger_num, int seg, int side)
{
	int i;

	if (!trigger_navigation_opens_links(trigger_num))
		return 0;
#ifdef DXX_BUILD_DESCENT_II
	if (trigger_navigation_flags(trigger_num) & TF_DISABLED)
		return 0;
#endif
	for (i = 0; i < secret_area_bounded_trigger_link_count(trigger_num); ++i)
		if (Triggers[trigger_num].seg[i] == seg && Triggers[trigger_num].side[i] == side)
			return 1;
	return 0;
}

static void secret_area_rebuild_level_topology(int clearance_radius)
{
	// Reused only while rebuilding the global topology cache
	static unsigned char clearance_seen[LEVEL_METADATA_MAX_SEGMENTS];
	static int clearance_queue[LEVEL_METADATA_MAX_SEGMENTS];
	static short opener_last[LEVEL_METADATA_MAX_SEGMENTS][MAX_SIDES_PER_SEGMENT];
	short first_source[MAX_TRIGGERS], next_source[MAX_WALLS];
	int seg;
	int side;
	int trigger_num;

	Level_metadata_topology_valid = 0;
#ifdef LEVEL_METADATA_REQUEST_TRANSITS
	Level_metadata_request_transits.num_segments = 0;
#ifdef DXX_XL_RUNTIME
	Level_metadata_snapshot_turns.num_segments = 0;
#endif
#endif
	Level_metadata_clearance_radius = clearance_radius;
	Level_metadata_opener_index_valid = 1;
	Level_metadata_opener_entry_count = 0;
	memset(Level_metadata_opener_first, 0xff, sizeof(Level_metadata_opener_first));
	memset(opener_last, 0xff, sizeof(opener_last));
	memset(Level_metadata_side_clearance, 0,
	       sizeof(Level_metadata_side_clearance));
	memset(Level_metadata_narrow_portal, 0, sizeof(Level_metadata_narrow_portal));
	memset(Level_metadata_broad_transits, 0, sizeof(Level_metadata_broad_transits));
	memset(
	    Level_metadata_segment_clearance, 0,
	    sizeof(Level_metadata_segment_clearance));
	memset(clearance_seen, 0, sizeof(clearance_seen));
	for (seg = 0; seg < Num_segments && seg < LEVEL_METADATA_MAX_SEGMENTS; ++seg)
		compute_segment_center(&Level_metadata_segment_centers[seg], &Segments[seg]);
	for (seg = 0; seg < Num_segments && seg < LEVEL_METADATA_MAX_SEGMENTS; ++seg) {
		Level_metadata_segment_clearance[seg] =
		    secret_area_compute_segment_clearance_radius(seg, clearance_radius);
		Level_metadata_no_hull_position[seg] =
		    Level_metadata_segment_clearance[seg] < clearance_radius &&
		    secret_area_inside_solid_face_radius(seg, clearance_radius);
	}
	/* Isolated bad centers occur in otherwise navigable skewed geometry. */
	for (seg = 0; seg < Num_segments && seg < LEVEL_METADATA_MAX_SEGMENTS; ++seg) {
		int head = 0;
		int tail = 0;
		if (clearance_seen[seg] ||
		    Level_metadata_segment_clearance[seg] <= 0 ||
		    Level_metadata_segment_clearance[seg] >= clearance_radius)
			continue;
		clearance_seen[seg] = 1;
		clearance_queue[tail++] = seg;
		while (head < tail) {
			int component_seg = clearance_queue[head++];
			for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
				int child = Segments[component_seg].children[side];
				if (child < 0 || child >= Num_segments ||
				    child >= LEVEL_METADATA_MAX_SEGMENTS || clearance_seen[child] ||
				    Level_metadata_segment_clearance[child] <= 0 ||
				    Level_metadata_segment_clearance[child] >= clearance_radius)
					continue;
				clearance_seen[child] = 1;
				clearance_queue[tail++] = child;
			}
		}
		if (tail < LEVEL_METADATA_MIN_NARROW_COMPONENT_SEGMENTS)
			for (head = 0; head < tail; ++head)
				if (!Level_metadata_no_hull_position[clearance_queue[head]])
					Level_metadata_segment_clearance[clearance_queue[head]] = clearance_radius;
	}
	for (seg = 0; seg < Num_segments && seg < LEVEL_METADATA_MAX_SEGMENTS; ++seg) {
		for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side)
			if (Segments[seg].children[side] >= 0 &&
			    Segments[seg].children[side] < Num_segments &&
			    Segments[seg].children[side] < LEVEL_METADATA_MAX_SEGMENTS) {
				Level_metadata_narrow_portal[seg][side] =
				    secret_area_portal_too_narrow(seg, side, clearance_radius);
				Level_metadata_side_clearance[seg][side] =
				    Level_metadata_narrow_portal[seg][side] ? 1 : Level_metadata_segment_clearance[Segments[seg].children[side]];
			}
	}
	secret_area_find_bent_transits(clearance_radius);
	/* Index connections once. A linked action can alternate between opening
	 * and closing or be enabled later without changing its source or links.
	 * Insert backwards so each trigger keeps ascending source wall order */
	memset(first_source, 0xff, sizeof(first_source));
	for (int wall = secret_area_safe_wall_count() - 1; wall >= 0; --wall) {
		const int trigger = wall_trigger_index(Walls[wall].trigger);
		if (trigger < 0 || trigger >= Num_triggers || trigger >= MAX_TRIGGERS)
			continue;
		next_source[wall] = first_source[trigger];
		first_source[trigger] = (short) wall;
	}
	for (trigger_num = 0; trigger_num < Num_triggers && trigger_num < MAX_TRIGGERS; ++trigger_num) {
		int link;

		if (first_source[trigger_num] < 0)
			continue;
		for (link = 0; link < secret_area_bounded_trigger_link_count(trigger_num); ++link) {
			int prior_link;
			int source_wall;

			seg = Triggers[trigger_num].seg[link];
			side = Triggers[trigger_num].side[link];
			if (seg < 0 || seg >= Num_segments || seg >= LEVEL_METADATA_MAX_SEGMENTS ||
			    side < 0 || side >= MAX_SIDES_PER_SEGMENT)
				continue;
			for (prior_link = 0; prior_link < link; ++prior_link)
				if (Triggers[trigger_num].seg[prior_link] == seg &&
				    Triggers[trigger_num].side[prior_link] == side)
					break;
			if (prior_link < link)
				continue;
			secret_area_certify_opened_door(trigger_num, seg, side, clearance_radius);
			const int child = Segments[seg].children[side];
			if (child >= 0 && child < Num_segments) {
				const int reverse = find_connect_side(&Segments[seg], &Segments[child]);
				if (reverse >= 0)
					secret_area_certify_opened_door(trigger_num, child, reverse, clearance_radius);
			}
			for (source_wall = first_source[trigger_num]; source_wall >= 0; source_wall = next_source[source_wall]) {
				int entry;

				if (Level_metadata_opener_entry_count >= LEVEL_METADATA_MAX_OPENER_ENTRIES) {
					Level_metadata_opener_index_valid = 0;
					continue;
				}
				entry = Level_metadata_opener_entry_count++;
				Level_metadata_opener_entries[entry].source_wall = (short) source_wall;
				Level_metadata_opener_entries[entry].next = -1;
				if (Level_metadata_opener_first[seg][side] < 0)
					Level_metadata_opener_first[seg][side] = (short) entry;
				else
					Level_metadata_opener_entries[opener_last[seg][side]].next = (short) entry;
				opener_last[seg][side] = (short) entry;
			}
		}
	}
	Level_metadata_topology_num_segments = Num_segments;
	Level_metadata_topology_num_walls = Num_walls;
	Level_metadata_topology_num_triggers = Num_triggers;
	Level_metadata_topology_valid = Num_segments <= LEVEL_METADATA_MAX_SEGMENTS;
	if (!Level_metadata_topology_valid)
		Level_metadata_opener_index_valid = 0;
}

static void secret_area_ensure_level_topology(void)
{
	if (!Level_metadata_topology_valid ||
	    Level_metadata_topology_num_segments != Num_segments ||
	    Level_metadata_topology_num_walls != Num_walls ||
	    Level_metadata_topology_num_triggers != Num_triggers)
		secret_area_rebuild_level_topology(max(Level_metadata_clearance_radius, secret_area_player_radius()));
}

/* Enumerate the static links once so live searches can observe a source
 * even while it is a closer. The scan view already owns the topology. */
static int secret_area_next_linked_trigger_wall(void *user, int seg, int side, int *cursor)
{
	(void) user;
	if (!Level_metadata_opener_index_valid || seg < 0 || seg >= Num_segments || side < 0 ||
	    side >= MAX_SIDES_PER_SEGMENT || !cursor || *cursor < 0)
		return -1;
	const int entry = *cursor ? *cursor - 1 : Level_metadata_opener_first[seg][side];
	if (entry < 0 || entry >= Level_metadata_opener_entry_count)
		return -1;
	const level_metadata_opener_entry *link = &Level_metadata_opener_entries[entry];
	*cursor = link->next < 0 ? -1 : link->next + 1;
	return link->source_wall;
}

static int secret_area_side_opener_source_wall_at(int seg, int side, int wanted_index, int allow_keyed_target)
{
	int trigger_num;
	int wall_num;
	int found = 0;

	if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return -1;
	wall_num = Segments[seg].sides[side].wall_num;
	if (!secret_area_wall_index_valid(wall_num))
		return -1;
	if (!allow_keyed_target && Walls[wall_num].keys != KEY_NONE)
		return -1;
	secret_area_ensure_level_topology();
	if (Level_metadata_topology_valid && Level_metadata_opener_index_valid) {
		int entry = Level_metadata_opener_first[seg][side];

		while (entry >= 0) {
			const int source_wall = Level_metadata_opener_entries[entry].source_wall;
			entry = Level_metadata_opener_entries[entry].next;
			trigger_num = wall_trigger_index(Walls[source_wall].trigger);
			if (!secret_area_trigger_opens_side(trigger_num, seg, side))
				continue;
			if (found++ == wanted_index)
				return source_wall;
		}
		return -1;
	}
	found = 0;
	for (trigger_num = 0; trigger_num < Num_triggers; ++trigger_num) {
		int source_wall;

		if (!secret_area_trigger_opens_side(trigger_num, seg, side))
			continue;
		for (source_wall = 0; source_wall < secret_area_safe_wall_count(); ++source_wall) {
			if (wall_trigger_index(Walls[source_wall].trigger) != trigger_num)
				continue;
			if (found == wanted_index)
				return source_wall;
			found++;
		}
	}
	return -1;
}

static int secret_area_side_opener_segment_at(int seg, int side, int wanted_index)
{
	int source_wall = secret_area_side_opener_source_wall_at(seg, side, wanted_index, 0);

	if (!secret_area_wall_index_valid(source_wall))
		return -1;
	return Walls[source_wall].segnum;
}

static int secret_area_triggered_side_opener_count(void *user, int seg, int side)
{
	int count = 0;

	(void) user;
	while (secret_area_side_opener_segment_at(seg, side, count) >= 0)
		count++;
	return count;
}

static int secret_area_metadata_triggered_side_opener_count(void *user, int seg, int side)
{
	int count = 0;

	(void) user;
	/* Metadata travel treats trigger-opened keyed walls as progress doors. */
	while (secret_area_side_opener_source_wall_at(seg, side, count, 1) >= 0)
		count++;
	return count;
}

static int secret_area_triggered_side_opener_segment(void *user, int seg, int side, int index)
{
	(void) user;
	return secret_area_side_opener_segment_at(seg, side, index);
}

static int secret_area_triggered_side_opener_side(void *user, int seg, int side, int index)
{
	int source_wall;

	(void) user;
	source_wall = secret_area_side_opener_source_wall_at(seg, side, index, 0);
	if (!secret_area_wall_index_valid(source_wall))
		return -1;
	return Walls[source_wall].sidenum;
}

static int secret_area_triggered_side_opener_wall_num(void *user, int seg, int side, int index)
{
	(void) user;
	return secret_area_side_opener_source_wall_at(seg, side, index, 0);
}

static int secret_area_metadata_triggered_side_opener_wall_num(void *user, int seg, int side, int index)
{
	(void) user;
	return secret_area_side_opener_source_wall_at(seg, side, index, 1);
}

static int secret_area_trigger_type(void *user, int trigger_num)
{
	(void) user;
	return trigger_navigation_primary_type(trigger_num);
}

static int secret_area_trigger_flags(void *user, int trigger_num)
{
	(void) user;
	return trigger_navigation_flags(trigger_num);
}

static int secret_area_trigger_action_types(void *user, int trigger_num, int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS])
{
	(void) user;
	return trigger_navigation_action_types(trigger_num, types);
}

#if defined(DXX_BUILD_DESCENT_II) && (defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER))
static int secret_area_trigger_was_activated(void *user, int trigger_num)
{
	(void) user;
	return escort_route_trigger_was_activated(trigger_num);
}
#endif

static int secret_area_trigger_link_count(void *user, int trigger_num)
{
	(void) user;
	return secret_area_bounded_trigger_link_count(trigger_num);
}

static int secret_area_trigger_link_segment(void *user, int trigger_num, int link_index)
{
	(void) user;
	if (trigger_num < 0 || trigger_num >= Num_triggers ||
	    link_index < 0 ||
	    link_index >= secret_area_bounded_trigger_link_count(trigger_num))
		return -1;
	return Triggers[trigger_num].seg[link_index];
}

static int secret_area_trigger_link_side(void *user, int trigger_num, int link_index)
{
	(void) user;
	if (trigger_num < 0 || trigger_num >= Num_triggers ||
	    link_index < 0 ||
	    link_index >= secret_area_bounded_trigger_link_count(trigger_num))
		return -1;
	return Triggers[trigger_num].side[link_index];
}

#ifdef DXX_BUILD_DESCENT_II
static int level_metadata_native_reactor_pack(void *user, int item, level_metadata_reactor_pack *pack);
static int level_metadata_native_reactor_shot(void *user, int owner, int room, int slot, level_metadata_reactor_shot *shot);
#endif

static void level_metadata_initialize_scan_view(void)
{
	level_metadata_scan_view *view = &Level_metadata_scan_view;

	if (Level_metadata_scan_view_initialized)
		return;
	memset(view, 0, sizeof(*view));
	view->user = &Level_metadata_game_context;
	view->segment_special_fuelcen = SEGMENT_IS_FUELCEN;
	view->segment_special_robotmaker = SEGMENT_IS_ROBOTMAKER;
	view->segment_special_control_center = SEGMENT_IS_CONTROLCEN;
	view->wall_type_blastable = WALL_BLASTABLE;
	view->wall_type_door = WALL_DOOR;
	view->wall_type_illusion = WALL_ILLUSION;
	view->wall_type_open = WALL_OPEN;
	view->wall_type_closed = WALL_CLOSED;
#ifdef DXX_BUILD_DESCENT_II
	view->wall_type_overlay = WALL_OVERLAY;
#else
	view->wall_type_overlay = -1;
#endif
	view->wall_flag_door_locked = WALL_DOOR_LOCKED;
	view->wall_flag_door_auto = WALL_DOOR_AUTO;
	view->wall_flag_door_opened = WALL_DOOR_OPENED;
#ifdef DXX_BUILD_DESCENT_II
	view->wall_flag_buddy_proof = WALL_BUDDY_PROOF;
#endif
	view->wall_key_none = KEY_NONE;
	view->wall_key_blue = KEY_BLUE;
	view->wall_key_red = KEY_RED;
	view->wall_key_gold = KEY_GOLD;
	view->wall_clip_hidden = WCF_HIDDEN;
	view->obj_type_robot = OBJ_ROBOT;
	view->obj_type_powerup = OBJ_POWERUP;
	view->obj_type_control_center = OBJ_CNTRLCEN;
	view->obj_flag_should_be_dead = OF_SHOULD_BE_DEAD;
	view->powerup_key_blue = POW_KEY_BLUE;
	view->powerup_key_red = POW_KEY_RED;
	view->powerup_key_gold = POW_KEY_GOLD;
#ifdef DXX_BUILD_DESCENT_II
	view->trigger_type_open_door = TT_OPEN_DOOR;
	view->trigger_type_matcen = TT_MATCEN;
	view->trigger_type_close_door = TT_CLOSE_DOOR;
	view->trigger_type_toggle_door = TRIGGER_NAVIGATION_TOGGLE_DOOR;
	view->trigger_type_exit = TT_EXIT;
	view->trigger_type_secret_exit = TT_SECRET_EXIT;
	view->trigger_type_illusion_off = TT_ILLUSION_OFF;
	view->trigger_type_illusion_on = TT_ILLUSION_ON;
	view->trigger_type_unlock_door = TT_UNLOCK_DOOR;
	view->trigger_type_lock_door = TT_LOCK_DOOR;
	view->trigger_type_open_wall = TT_OPEN_WALL;
	view->trigger_type_close_wall = TT_CLOSE_WALL;
	view->trigger_type_illusory_wall = TT_ILLUSORY_WALL;
	view->trigger_flag_one_shot = TF_ONE_SHOT;
	view->trigger_flag_disabled = TF_DISABLED;
#else
	view->trigger_type_open_door = -1;
	view->trigger_type_close_door = -1;
	view->trigger_type_toggle_door = TRIGGER_CONTROL_DOORS;
	view->trigger_type_exit = TRIGGER_EXIT;
	view->trigger_type_secret_exit = TRIGGER_SECRET_EXIT;
	view->trigger_type_illusion_off = TRIGGER_ILLUSION_OFF;
	view->trigger_type_illusion_on = TRIGGER_ILLUSION_ON;
	view->trigger_type_unlock_door = -2;
	view->trigger_type_lock_door = -3;
	view->trigger_type_open_wall = -4;
	view->trigger_type_close_wall = -5;
	view->trigger_type_illusory_wall = -6;
	view->trigger_flag_one_shot = TRIGGER_ONE_SHOT;
	view->trigger_flag_disabled = 0;
#endif
	view->segment_child = secret_area_segment_child;
	view->segment_is_explored = secret_area_segment_is_explored;
	view->reverse_side = secret_area_reverse_side;
	view->side_is_flyable = secret_area_side_is_flyable;
	view->side_clearance_radius = secret_area_side_clearance_radius;
	view->passage_crossing = secret_area_passage_crossing;
	view->side_is_narrow_portal = secret_area_side_is_narrow_portal;
#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
	view->trigger_contact_poses = secret_area_trigger_contact_poses;
#endif
	view->segment_transit_mask = secret_area_segment_transit_mask;
	view->side_is_hard_blocked = secret_area_side_is_hard_blocked;
	view->side_is_control_center_link = secret_area_side_is_control_center_link;
	view->wall_num = secret_area_wall_num;
	view->wall_segment = secret_area_wall_segment;
	view->wall_side = secret_area_wall_side;
	view->wall_type = secret_area_wall_type;
	view->wall_flags = secret_area_wall_flags;
	view->wall_is_opening = secret_area_wall_is_opening;
	view->wall_can_be_damaged = secret_area_wall_can_be_damaged;
	view->wall_keys = secret_area_wall_keys;
	view->wall_clip_flags = secret_area_wall_clip_flags;
	view->wall_trigger = secret_area_wall_trigger;
	view->segment_special = secret_area_segment_special;
	view->segment_center = secret_area_segment_center;
	view->side_center = secret_area_side_center;
	view->segment_vertex = secret_area_segment_vertex;
	view->start_position = secret_area_start_position;
	view->object_count = secret_area_object_count;
	view->object_segment = secret_area_object_segment;
	view->object_type = secret_area_object_type;
	view->object_id = secret_area_object_id;
	view->object_flags = secret_area_object_flags;
	view->object_contains_type = secret_area_object_contains_type;
	view->object_contains_id = secret_area_object_contains_id;
	view->object_contains_count = secret_area_object_contains_count;
	view->loose_key_contact = secret_area_loose_key_contact;
	view->object_position = secret_area_object_position;
#ifdef DXX_XL_RUNTIME
	view->contact_transport_destination = secret_area_contact_transport_destination;
	view->transport_has_arrived = xl_route_transport_has_arrived;
	view->door_station_mode = secret_area_door_station_mode;
	view->recurring_firing_windows = secret_area_recurring_firing_windows;
	view->robot_placements = secret_area_robot_placements;
	view->recurring_door_shot = secret_area_recurring_door_shot;
	view->chamber_departure = secret_area_chamber_departure;
	view->contact_master_transport_trigger = secret_area_contact_master_transport_trigger;
	view->trigger_is_pending = secret_area_trigger_is_pending;
	view->master_opening_child = secret_area_master_opening_child;
	view->transport_opening_child = secret_area_transport_opening_child;
	view->timed_contact_opening_child = secret_area_timed_contact_opening_child;
	view->opaque_switch_aim = secret_area_opaque_switch_aim;
#ifdef DXX_BUILD_DESCENT_II
	view->adjust_panel_aim = secret_area_adjust_panel_aim;
#endif
	view->visit_object_removal_openings = secret_area_visit_object_removal_openings;
	if (xl_object_trigger_count())
		view->robot_unlock_owners = xl_route_robot_unlock_owners;
	view->robot_removal_countdown_seconds = secret_area_robot_removal_countdown_seconds;
	view->visit_counted_gate_openings = secret_area_visit_counted_gate_openings;
	view->visit_level_objectives = secret_area_visit_level_objectives;
#endif
	view->object_is_boss = secret_area_object_is_boss;
	view->object_is_fleeing = secret_area_object_is_fleeing;
#ifdef DXX_BUILD_DESCENT_II
	view->object_is_companion = secret_area_object_is_companion;
#endif
	view->side_has_exit_trigger = secret_area_side_has_exit_trigger;
	view->triggered_side_opener_count = secret_area_metadata_triggered_side_opener_count;
	view->triggered_side_opener_wall_num = secret_area_metadata_triggered_side_opener_wall_num;
	view->next_linked_trigger_wall = secret_area_next_linked_trigger_wall;
	view->trigger_type = secret_area_trigger_type;
	view->trigger_action_types = secret_area_trigger_action_types;
	view->trigger_flags = secret_area_trigger_flags;
#if defined(DXX_BUILD_DESCENT_II) && (defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER))
	view->trigger_was_activated = secret_area_trigger_was_activated;
#endif
	view->trigger_link_count = secret_area_trigger_link_count;
	view->trigger_link_segment = secret_area_trigger_link_segment;
	view->trigger_link_side = secret_area_trigger_link_side;
	view->target_visible_from_segment = secret_area_target_visible_from_segment;
	view->reactor_shot_in_room = secret_area_reactor_shot_in_room;
#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
	view->reflected_reactor_firing_position = secret_area_reflected_reactor_firing_position;
#endif
	view->wall_shootable_from_position =
	    secret_area_wall_shootable_from_position;
#ifdef DXX_BUILD_DESCENT_II
	view->wall_shootable_from_live_pose = secret_area_wall_shootable_from_live_pose;
#endif
	view->door_shot_aim_from_position = secret_area_door_shot_aim_from_position;
	view->slot_door_aim = secret_area_slot_door_aim;
	view->recessed_door_aim = secret_area_recessed_door_aim;
	view->doorway_aim = secret_area_doorway_aim;
#ifdef DXX_BUILD_DESCENT_II
	view->paired_door_aim = secret_area_paired_door_aim;
#endif
#if defined(DXX_BUILD_DESCENT_II)
	view->reactor_pack = level_metadata_native_reactor_pack;
	view->reactor_shot = level_metadata_native_reactor_shot;
	view->vulcan_pickup_ammo = secret_area_vulcan_pickup_ammo;
	view->blastable_vulcan_ammo = secret_area_blastable_vulcan_ammo;
	view->blastable_vulcan_aim = secret_area_blastable_vulcan_aim;
	view->guided_route = secret_area_guided_route;
	view->guided_route_after_open_wall = secret_area_guided_after_open_wall;
	view->guided_route_after_door = secret_area_guided_route_after_door;
	view->guided_route_nearby_interior = secret_area_guided_route_nearby_interior;
#endif
	view->wall_potentially_shootable_from_position =
	    secret_area_wall_potentially_shootable_from_position;
	view->wall_shootable_without_transparency_from_position =
	    secret_area_wall_shootable_without_transparency_from_position;
	view->wall_conditionally_shootable_from_position =
	    secret_area_wall_conditionally_shootable_from_position;
	view->route_recovery_collision_budget = level_metadata_route_recovery_collision_budget;
	view->target_visible_with_open_wall = secret_area_target_visible_with_open_wall;
	view->target_visible_with_open_walls = secret_area_target_visible_with_open_walls;
	view->wall_first_shot_blocker_from_position =
	    secret_area_wall_first_shot_blocker_from_position;
	view->wall_shot_incidence_cosine =
	    secret_area_wall_shot_incidence_cosine;
	view->wall_is_shootable_trigger = secret_area_wall_is_shootable_trigger;
	view->wall_is_restoring = secret_area_wall_is_restoring;
	Level_metadata_scan_view_initialized = 1;
}

static level_metadata_scan_view *level_metadata_refresh_scan_view(int start_objnum)
{
	level_metadata_scan_view *view = &Level_metadata_scan_view;
	int start_segment;
	int clearance_radius = max(secret_area_player_radius(), secret_area_navigator_radius(start_objnum));

	level_metadata_initialize_scan_view();
	/* Clearance and transit masks must describe the same actor size used by
	 * the route query, including companions larger than the player ship */
	if (Level_metadata_clearance_radius != clearance_radius)
		secret_area_rebuild_level_topology(clearance_radius);
	secret_area_ensure_level_topology();
	Level_metadata_game_context.start_objnum = start_objnum;
#ifdef DXX_BUILD_DESCENT_II
	view->live_switch_center_hit = !(Game_mode & GM_MULTI) ? secret_area_live_switch_center_hit : NULL;
	view->restored_switch_hit = view->live_switch_center_hit ? secret_area_restored_switch_hit : NULL;
	view->live_switch_entry_pose = view->live_switch_center_hit ? secret_area_live_switch_entry_pose : NULL;
#endif
#ifdef DXX_XL_RUNTIME
	view->live_contact_destination = xl_level_extensions_active() && !(Game_mode & GM_MULTI) ? secret_area_live_contact_destination : NULL;
	view->live_master_opening_child = xl_level_extensions_active() && !(Game_mode & GM_MULTI) ? xl_route_live_master_opening_child : NULL;
	view->side_entry_rule = xl_level_extensions_active() ? secret_area_side_entry_rule : NULL;
	view->player_side_entry_rule = view->side_entry_rule ? secret_area_player_side_entry_rule : NULL;
#endif
	view->num_segments = Num_segments;
	view->num_walls = secret_area_safe_wall_count();
	view->num_triggers = Num_triggers;
	view->start_segment = secret_area_metadata_start(&Level_metadata_game_context, &start_segment, NULL) ? start_segment : Player_init[Player_num].segnum;
	view->initial_key_mask = secret_area_current_key_mask();
#if defined(DXX_BUILD_DESCENT_II)
#ifdef DXX_XL_RUNTIME
	view->trigger_flag_alternate = xl_level_extensions_active() ? 0x10 : 0;
	view->one_shot_uses_disabled_flag = xl_level_extensions_active() && !(Game_mode & GM_MULTI);
#endif
	view->guided_rounds = Players[Player_num].secondary_ammo[GUIDED_INDEX];
	view->phoenix_door_aim = NULL;
	view->phoenix_door_guidance = NULL;
	view->boss_replaces_reactor = controlcen_boss_replaces_reactor();
	view->phoenix_equipped = 0;
	const int phoenix = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	/* A level-start scan has no live ship. As for the reactor laser,
	 * use the starting energy here and the actual reserve for an actor. */
	const fix available = start_objnum < 0 ? INITIAL_ENERGY : Players[Player_num].energy;
	const fix one_boost = 3 * F1_0 * (1 + NDL - Difficulty_level);
	if (Current_mission && !EMULATING_D1 && !(Game_mode & GM_MULTI) && phoenix >= 0 && phoenix < N_weapon_types &&
	    (long long) available + one_boost >= Weapon_info[phoenix].energy_usage) {
		view->energy_powerup_id = POW_ENERGY;
		view->phoenix_needs_energy = available < Weapon_info[phoenix].energy_usage;
		view->phoenix_door_aim = secret_area_phoenix_door_aim;
		view->phoenix_door_guidance = secret_area_phoenix_door_guidance;
		view->phoenix_powerup_id = POW_PHOENIX_WEAPON;
		view->phoenix_equipped = !!(Players[Player_num].primary_weapon_flags & HAS_FLAG(PHOENIX_INDEX));
	}
	view->vulcan_ammo = Players[Player_num].primary_weapon_flags & HAS_FLAG(VULCAN_INDEX) ? Players[Player_num].primary_ammo[VULCAN_INDEX] : 0;
#endif
	view->initial_control_center_destroyed = Control_center_destroyed != 0;
	view->navigator_radius = secret_area_navigator_radius(start_objnum);
	view->passage_radius = clearance_radius;
	view->normal_player_speed = 0;
	view->control_center_countdown_seconds = control_center_countdown_duration();
	if (Player_ship && Player_ship->mass > 0 && Player_ship->drag > 0 && Player_ship->drag < F1_0) {
		const fix acceleration = fixdiv(Player_ship->max_thrust, Player_ship->mass);
		view->normal_player_speed = fixdiv(fixmul(acceleration, F1_0 - Player_ship->drag), Player_ship->drag);
	}
	view->defer_guidebot_accessibility =
	    !Level_metadata_expensive_planning_allowed ||
	    Level_metadata_defer_guidebot_accessibility;
	view->progress_user = Level_metadata_progress_user;
	view->progress = Level_metadata_progress_callback;
	view->cancel_user = Level_metadata_cancel_user;
	view->cancelled = Level_metadata_cancel_callback;
	if (getenv("DXX_SECRET_AREA_DUMP_TRACE")) {
		int narrow_side_count = 0;
		int seg;
		int side;

		for (seg = 0; seg < Num_segments; ++seg)
			for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side)
				if (Segments[seg].children[side] >= 0 &&
				    Level_metadata_side_clearance[seg][side] > 0 &&
				    Level_metadata_side_clearance[seg][side] <
				        view->navigator_radius)
					++narrow_side_count;
		fprintf(stderr,
		        "SECRET-AREA-DUMP TRACE navigator_radius=%d narrow_sides=%d "
		        "base_laser_render=%d base_laser_radius=%d\n",
		        view->navigator_radius, narrow_side_count,
		        Weapon_info[LASER_ID_L1].render_type,
		        level_metadata_switch_projectile_radius());
	}
	view->energy_center_group_distance = secret_area_energy_center_group_distance();
	return view;
}

static unsigned long long level_metadata_analysis_profile_hash(
    const level_metadata_scan_view *view)
{
	unsigned long long analysis_profile_hash = 1469598103934665603ULL;

	/* Content semantics can differ even when an engine sees identical geometry */
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash,
#ifdef DXX_BUILD_DESCENT_II
	    d1_in_d2_use_d1_gameplay() ? ROUTE_ANALYSIS_CACHE_GAME_D1 : ROUTE_ANALYSIS_CACHE_GAME_D2);
#else
	    ROUTE_ANALYSIS_CACHE_GAME_D1);
#endif
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, view->navigator_radius);
	analysis_profile_hash = level_metadata_visibility_hash_int(analysis_profile_hash, Players[Player_num].laser_level);
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, secret_area_player_radius());
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, level_metadata_switch_projectile_radius());
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, LEVEL_METADATA_SWITCH_SHOT_MODEL_VERSION);
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, view->control_center_countdown_seconds);
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, view->normal_player_speed);
	analysis_profile_hash = level_metadata_visibility_hash_int(
	    analysis_profile_hash, view->phoenix_door_aim ? 1 + view->phoenix_equipped + 2 * view->phoenix_needs_energy : 0);
#ifdef DXX_XL_RUNTIME
	const unsigned long long resources = xl_route_resource_identity();
	if (resources) {
		analysis_profile_hash = level_metadata_visibility_hash_int(analysis_profile_hash, (int) (unsigned) resources);
		analysis_profile_hash = level_metadata_visibility_hash_int(analysis_profile_hash, (int) (resources >> 32));
	}
#endif
	return analysis_profile_hash ? analysis_profile_hash : 1;
}

static int level_metadata_analysis_cache_key(
    route_analysis_cache_key *key)
{
#ifdef DXX_BUILD_DESCENT_II
	const unsigned int game = ROUTE_ANALYSIS_CACHE_GAME_D2;
#else
	const unsigned int game = ROUTE_ANALYSIS_CACHE_GAME_D1;
#endif

	return Level_metadata_canonical_snapshot_valid &&
	       Level_metadata_canonical_analysis_profile_hash &&
	       route_analysis_cache_make_key(
	           ROUTE_ANALYSIS_CACHE_GENERATION, game,
	           Level_metadata_canonical_analysis_profile_hash,
	           &Level_metadata_canonical_snapshot, key);
}

static unsigned int level_metadata_visibility_chunk_checksum(
    const level_metadata_visibility_chunk *chunk)
{
	level_metadata_visibility_chunk copy = *chunk;
	const unsigned char *bytes = (const unsigned char *) &copy;
	unsigned int hash = 2166136261u;
	size_t index;

	copy.checksum = 0;
	for (index = 0; index < sizeof(copy); ++index) {
		hash ^= bytes[index];
		hash *= 16777619u;
	}
	return hash;
}

static int level_metadata_visibility_chunk_filename(
    const route_analysis_cache_key *key,
    unsigned int sequence,
    char *filename,
    size_t capacity)
{
	char route_filename[192];
	int written;

	if (!route_analysis_cache_filename(
	        key, route_filename, sizeof(route_filename)))
		return 0;
	written = snprintf(
	    filename, capacity, "%s.samples-%06u", route_filename, sequence);
	return written > 0 && (size_t) written < capacity;
}

static void level_metadata_visibility_checkpoint_flush(void)
{
#ifdef __ANDROID__
	char generation_dir[64];
	char filename[224];
	char temporary_filename[256];
	PHYSFS_File *file;
	int write_ok;

	if (!Level_metadata_persistent_cache_enabled ||
	    !Level_metadata_visibility_checkpoint_key_valid ||
	    !Level_metadata_visibility_pending_chunk.count)
		return;
	Level_metadata_visibility_pending_chunk.magic =
	    LEVEL_METADATA_VISIBILITY_CHUNK_MAGIC;
	Level_metadata_visibility_pending_chunk.key =
	    Level_metadata_visibility_checkpoint_key;
	Level_metadata_visibility_pending_chunk.sequence =
	    Level_metadata_visibility_checkpoint_sequence;
	Level_metadata_visibility_pending_chunk.checksum =
	    level_metadata_visibility_chunk_checksum(
	        &Level_metadata_visibility_pending_chunk);
	if (!level_metadata_visibility_chunk_filename(
	        &Level_metadata_visibility_checkpoint_key,
	        Level_metadata_visibility_checkpoint_sequence,
	        filename, sizeof(filename)) ||
	    snprintf(
	        temporary_filename, sizeof(temporary_filename), "%s.tmp-%ld",
	        filename, (long) getpid()) >= (int) sizeof(temporary_filename))
		return;
	PHYSFS_mkdir("route-cache");
	snprintf(
	    generation_dir, sizeof(generation_dir), "route-cache/g%u",
	    Level_metadata_visibility_checkpoint_key.generation);
	if (!PHYSFS_mkdir(generation_dir) && !PHYSFS_exists(generation_dir))
		return;
	file = PHYSFS_openWrite(temporary_filename);
	write_ok = file &&
	           PHYSFS_writeBytes(
	               file, &Level_metadata_visibility_pending_chunk,
	               sizeof(Level_metadata_visibility_pending_chunk)) ==
	               (PHYSFS_sint64) sizeof(Level_metadata_visibility_pending_chunk);
	if (file)
		write_ok = PHYSFS_close(file) && write_ok;
	if (write_ok)
		write_ok = PHYSFSX_rename(temporary_filename, filename);
	if (!write_ok) {
		PHYSFS_delete(temporary_filename);
		return;
	}
	Level_metadata_visibility_checkpoint_sequence++;
	memset(
	    &Level_metadata_visibility_pending_chunk, 0,
	    sizeof(Level_metadata_visibility_pending_chunk));
#endif
}

static void level_metadata_visibility_checkpoint_discard_completed(void)
{
#ifdef __ANDROID__
	unsigned int sequence;

	if (!Level_metadata_visibility_checkpoint_key_valid ||
	    !Level_metadata_analysis_cache_summary.filename[0] ||
	    !PHYSFS_exists(Level_metadata_analysis_cache_summary.filename))
		return;
	for (sequence = 0;
	     sequence < Level_metadata_visibility_checkpoint_sequence;
	     ++sequence) {
		char filename[224];

		if (!level_metadata_visibility_chunk_filename(
		        &Level_metadata_visibility_checkpoint_key,
		        sequence, filename, sizeof(filename)))
			break;
		PHYSFS_delete(filename);
	}
	Level_metadata_visibility_checkpoint_key_valid = 0;
	Level_metadata_visibility_checkpoint_sequence = 0;
	memset(
	    &Level_metadata_visibility_pending_chunk, 0,
	    sizeof(Level_metadata_visibility_pending_chunk));
#endif
}

static void level_metadata_visibility_checkpoint_store(
    const level_metadata_visibility_entry *entry)
{
	unsigned int count;

	if (!Level_metadata_persistent_cache_enabled || !entry ||
	    !Level_metadata_visibility_checkpoint_key_valid ||
	    Level_metadata_visibility_checkpoint_loading)
		return;
	count = Level_metadata_visibility_pending_chunk.count;
	if (count >= LEVEL_METADATA_VISIBILITY_CHUNK_SIZE) {
		level_metadata_visibility_checkpoint_flush();
		count = Level_metadata_visibility_pending_chunk.count;
	}
	Level_metadata_visibility_pending_chunk.entries[count] = *entry;
	Level_metadata_visibility_pending_chunk.count = count + 1;
	if (Level_metadata_visibility_pending_chunk.count >=
	    LEVEL_METADATA_VISIBILITY_CHUNK_SIZE)
		level_metadata_visibility_checkpoint_flush();
}

static void level_metadata_visibility_checkpoint_load(void)
{
#ifdef __ANDROID__
	route_analysis_cache_key key;
	unsigned int sequence;

	if (!Level_metadata_persistent_cache_enabled ||
	    !level_metadata_analysis_cache_key(&key))
		return;
	Level_metadata_visibility_checkpoint_key = key;
	Level_metadata_visibility_checkpoint_key_valid = 1;
	Level_metadata_visibility_checkpoint_loading = 1;
	for (sequence = 0;; ++sequence) {
		char filename[224];
		PHYSFS_File *file;
		level_metadata_visibility_chunk chunk;
		unsigned int index;
		int read_ok;

		if (!level_metadata_visibility_chunk_filename(
		        &key, sequence, filename, sizeof(filename)))
			break;
		file = PHYSFS_openRead(filename);
		if (!file)
			break;
		read_ok =
		    PHYSFS_fileLength(file) == (PHYSFS_sint64) sizeof(chunk) &&
		    PHYSFS_readBytes(file, &chunk, sizeof(chunk)) ==
		        (PHYSFS_sint64) sizeof(chunk);
		read_ok = PHYSFS_close(file) && read_ok;
		if (!read_ok ||
		    chunk.magic != LEVEL_METADATA_VISIBILITY_CHUNK_MAGIC ||
		    chunk.sequence != sequence ||
		    chunk.count > LEVEL_METADATA_VISIBILITY_CHUNK_SIZE ||
		    memcmp(&chunk.key, &key, sizeof(key)) != 0 ||
		    chunk.checksum != level_metadata_visibility_chunk_checksum(&chunk))
			break;
		for (index = 0; index < chunk.count; ++index)
			if (chunk.entries[index].used &&
			    chunk.entries[index].key.kind !=
			        LEVEL_METADATA_VISIBILITY_POSITION_OCCUPIABLE)
				level_metadata_visibility_cache_store(
				    &chunk.entries[index].key,
				    chunk.entries[index].result);
	}
	Level_metadata_visibility_checkpoint_loading = 0;
	Level_metadata_visibility_checkpoint_sequence = sequence;
#endif
}

static int level_metadata_analysis_cache_load(
    level_metadata_state *state,
    route_planner_plan_summary *summary)
{
#if defined(__ANDROID__)
	route_analysis_cache_key key;
	PHYSFS_File *file;
	void *record;
	PHYSFS_sint64 length;
	int valid;

	if (!Level_metadata_persistent_cache_enabled ||
	    !level_metadata_analysis_cache_key(&key) ||
	    !route_analysis_cache_filename(
	        &key, Level_metadata_analysis_cache_summary.filename,
	        sizeof(Level_metadata_analysis_cache_summary.filename)))
		return 0;
	Level_metadata_analysis_cache_summary.generation = key.generation;
	Level_metadata_analysis_cache_summary.topology_hash = key.topology_hash;
	file = PHYSFS_openRead(Level_metadata_analysis_cache_summary.filename);
	if (!file) {
		Level_metadata_analysis_cache_summary.misses++;
		return 0;
	}
	length = PHYSFS_fileLength(file);
	if (length != (PHYSFS_sint64) route_analysis_cache_record_size()) {
		PHYSFS_close(file);
		Level_metadata_analysis_cache_summary.misses++;
		Level_metadata_analysis_cache_summary.rejections++;
		return 0;
	}
	record = malloc((size_t) length);
	if (!record) {
		PHYSFS_close(file);
		Level_metadata_analysis_cache_summary.misses++;
		Level_metadata_analysis_cache_summary.io_errors++;
		return 0;
	}
	valid = PHYSFS_readBytes(file, record, length) == length &&
	        PHYSFS_close(file) &&
	        route_analysis_cache_decode(
	            &key, record, (size_t) length, state, summary);
	free(record);
	if (valid) {
		if (Level_metadata_expensive_planning_allowed &&
		    state->route_status != LEVEL_METADATA_ROUTE_OK) {
			/* A partial route is useful to the live game, but the isolated
			 * analyzer must continue from the visibility checkpoints. */
			level_metadata_state_clear(state);
			memset(summary, 0, sizeof(*summary));
			summary->first_pending_step = -1;
			summary->first_pending_path_terminal_segment = -1;
			summary->partial_frontier_segment = -1;
			return 0;
		}
		Level_metadata_analysis_cache_summary.hits++;
		return 1;
	}
	Level_metadata_analysis_cache_summary.misses++;
	Level_metadata_analysis_cache_summary.rejections++;
#else
	(void) state;
	(void) summary;
#endif
	return 0;
}

static int level_metadata_analysis_cache_save(
    const level_metadata_state *state,
    const route_planner_plan_summary *summary)
{
#if defined(__ANDROID__)
	route_analysis_cache_key key;
	char generation_dir[64];
	char temporary_filename[224];
	PHYSFS_File *file;
	void *record;
	size_t size = route_analysis_cache_record_size();
	int write_ok = 0;

	if (!Level_metadata_persistent_cache_enabled ||
	    !level_metadata_analysis_cache_key(&key) ||
	    !route_analysis_cache_filename(
	        &key, Level_metadata_analysis_cache_summary.filename,
	        sizeof(Level_metadata_analysis_cache_summary.filename)))
		return 0;
	record = malloc(size);
	if (!record ||
	    !route_analysis_cache_encode(&key, state, summary, record, size)) {
		free(record);
		Level_metadata_analysis_cache_summary.io_errors++;
		return 0;
	}
	PHYSFS_mkdir("route-cache");
	snprintf(generation_dir, sizeof(generation_dir),
	         "route-cache/g%u", key.generation);
	if (!PHYSFS_mkdir(generation_dir) && !PHYSFS_exists(generation_dir)) {
		free(record);
		Level_metadata_analysis_cache_summary.io_errors++;
		return 0;
	}
	if (snprintf(temporary_filename, sizeof(temporary_filename), "%s.tmp-%ld",
	             Level_metadata_analysis_cache_summary.filename,
	             (long) getpid()) >= (int) sizeof(temporary_filename)) {
		free(record);
		Level_metadata_analysis_cache_summary.io_errors++;
		return 0;
	}
	file = PHYSFS_openWrite(temporary_filename);
	if (file) {
		write_ok = PHYSFS_writeBytes(
		               file, record, (PHYSFS_uint64) size) ==
		           (PHYSFS_sint64) size;
		write_ok = PHYSFS_close(file) && write_ok;
	}
	if (write_ok)
		write_ok = PHYSFSX_rename(
		    temporary_filename,
		    Level_metadata_analysis_cache_summary.filename);
	if (!write_ok) {
		PHYSFS_delete(temporary_filename);
		Level_metadata_analysis_cache_summary.io_errors++;
	} else
		Level_metadata_analysis_cache_summary.writes++;
	free(record);
	return write_ok;
#else
	(void) state;
	(void) summary;
	return 0;
#endif
}

#ifdef __ANDROID__
static void level_metadata_log_unresolved_link_state(
    const level_metadata_scan_view *view,
    int step_index,
    const level_metadata_route_step *step,
    const char *role,
    int wall_num,
    int seg,
    int side)
{
	int child = -1;
	int doorway = 0;
	int flyable = 0;
	int opening = 0;
	int passable = 0;
	int type = -1;
	int flags = 0;
	int state = -1;

	if (seg >= 0 && seg < Num_segments && side >= 0 &&
	    side < MAX_SIDES_PER_SEGMENT) {
		child = Segments[seg].children[side];
		doorway = WALL_IS_DOORWAY(&Segments[seg], side);
		flyable = view->side_is_flyable &&
		          view->side_is_flyable(view->user, seg, side);
	}
	if (wall_num >= 0 && wall_num < Num_walls) {
		type = Walls[wall_num].type;
		flags = Walls[wall_num].flags;
		state = Walls[wall_num].state;
		opening = view->wall_is_opening &&
		          view->wall_is_opening(view->user, wall_num);
		passable = type == view->wall_type_open ||
		           (flags & view->wall_flag_door_opened) != 0 || flyable;
	}
	debug_log(
	    DLOG_GUIDEBOT,
	    "route_unresolved_link step=%d trigger=%d role=%s wall=%d seg=%d "
	    "side=%d child=%d type=%d state=%d flags=0x%x doorway=0x%x "
	    "flyable=%d opening=%d completion_passable=%d\n",
	    step_index, step->trigger_num, role, wall_num, seg, side, child, type,
	    state, flags, doorway, flyable, opening, passable);
}

static void level_metadata_log_unresolved_completion_evidence(
    const level_metadata_scan_view *view)
{
	static unsigned long long previous_signature;
	static int previous_level = 0;
	unsigned long long signature = 1469598103934665603ULL;
	int step_index;
	int completed_count = 0;

	for (step_index = 0;
	     step_index < Level_metadata_canonical_state.route_step_count;
	     ++step_index) {
		const level_metadata_route_step *step =
		    &Level_metadata_canonical_state.route_steps[step_index];
		int link;

		if (step->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
		    step->activation_kind !=
		        LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER ||
		    level_metadata_route_step_required_by_world_state(view, step))
			continue;
		++completed_count;
		signature = (signature ^ (unsigned int) step_index) * 1099511628211ULL;
		signature = (signature ^ (unsigned int) step->trigger_num) * 1099511628211ULL;
		for (link = -1; link < step->opened_link_count; ++link) {
			const int wall_num = link < 0 ? step->wall_num
			                              : step->opened_link_wall[link];

			if (wall_num < 0 || wall_num >= Num_walls)
				continue;
			signature = (signature ^ (unsigned int) wall_num) * 1099511628211ULL;
			signature = (signature ^ (unsigned int) Walls[wall_num].type) *
			            1099511628211ULL;
			signature = (signature ^ (unsigned int) Walls[wall_num].state) *
			            1099511628211ULL;
			signature = (signature ^ (unsigned int) Walls[wall_num].flags) *
			            1099511628211ULL;
		}
	}
	if (!completed_count)
		return;
	if (previous_level == Current_level_num && previous_signature == signature)
		return;
	previous_level = Current_level_num;
	previous_signature = signature;

	for (step_index = 0;
	     step_index < Level_metadata_canonical_state.route_step_count;
	     ++step_index) {
		const level_metadata_route_step *step =
		    &Level_metadata_canonical_state.route_steps[step_index];
		int link;
		int source_wall;
		int trigger_flags = 0;

		if (step->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
		    step->activation_kind !=
		        LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER ||
		    level_metadata_route_step_required_by_world_state(view, step))
			continue;
		if (view->trigger_flags && step->trigger_num >= 0 &&
		    step->trigger_num < view->num_triggers)
			trigger_flags =
			    view->trigger_flags(view->user, step->trigger_num);
		debug_log(
		    DLOG_GUIDEBOT,
		    "route_unresolved_complete step=%d trigger=%d trigger_flags=0x%x "
		    "locator_wall=%d links=%d\n",
		    step_index, step->trigger_num, trigger_flags, step->wall_num,
		    step->opened_link_count);
		if (step->wall_num >= 0 && step->wall_num < Num_walls)
			level_metadata_log_unresolved_link_state(
			    view, step_index, step, "locator", step->wall_num,
			    Walls[step->wall_num].segnum,
			    Walls[step->wall_num].sidenum);
		for (link = 0; link < step->opened_link_count; ++link)
			level_metadata_log_unresolved_link_state(
			    view, step_index, step, "effect",
			    step->opened_link_wall[link], step->opened_link_seg[link],
			    step->opened_link_side[link]);
		for (source_wall = 0; source_wall < Num_walls; ++source_wall) {
			int seg;
			int side;

			if (!view->wall_trigger ||
			    view->wall_trigger(view->user, source_wall) != step->trigger_num)
				continue;
			seg = Walls[source_wall].segnum;
			side = Walls[source_wall].sidenum;
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_unresolved_source step=%d trigger=%d wall=%d seg=%d "
			    "side=%d type=%d state=%d flags=0x%x tmap2=%d shootable=%d\n",
			    step_index, step->trigger_num, source_wall, seg, side,
			    Walls[source_wall].type, Walls[source_wall].state,
			    Walls[source_wall].flags,
			    seg >= 0 && seg < Num_segments && side >= 0 &&
			            side < MAX_SIDES_PER_SEGMENT
			        ? Segments[seg].sides[side].tmap_num2
			        : 0,
			    view->wall_is_shootable_trigger &&
			        view->wall_is_shootable_trigger(view->user, source_wall));
		}
	}
}

#endif

static int level_metadata_select_compiled_route(
    const level_metadata_scan_view *view,
    level_metadata_state *state,
    route_planner_plan_summary *summary,
    guidebot_route_validity_certificate *certificate,
    const guidebot_route_certifier_budget *budget)
{
	int valid;
	(void) budget;

	if (!view || !state || !summary ||
	    !Level_metadata_canonical_plan_summary_valid ||
	    !Level_metadata_canonical_snapshot_valid ||
	    !Level_metadata_live_snapshot_valid)
		return 0;
	Level_metadata_live_work_summary.compiled_selector_calls++;
	valid = guidebot_route_select_compiled_current_state(
	    view, &Level_metadata_canonical_state,
	    &Level_metadata_canonical_plan_summary,
	    state, summary, certificate,
	    &Level_metadata_route_certifier_summary);
#ifdef __ANDROID__
	debug_log(
	    DLOG_GUIDEBOT,
	    "route_compiled_selector valid=%d compiled_first=%d selected=%d "
	    "segment=%d blocking=%d blocking_reason=%d start=%d keys=0x%x "
	    "required=0x%llx evaluated=%u rejected=%u prepared=%d\n",
	    valid, Level_metadata_canonical_plan_summary.first_pending_step,
	    Level_metadata_route_certifier_summary.selected_step,
	    Level_metadata_route_certifier_summary.selected_segment,
	    Level_metadata_route_certifier_summary.blocking_step,
	    Level_metadata_route_certifier_summary.blocking_reason,
	    view->start_segment, view->initial_key_mask,
	    Level_metadata_route_certifier_summary.required_steps_low,
	    Level_metadata_route_certifier_summary.evaluated_actions,
	    Level_metadata_route_certifier_summary.rejected_actions,
	    Level_metadata_route_certifier_summary.used_prepared_fallback);
	level_metadata_log_unresolved_completion_evidence(view);
#endif
	if (valid == GUIDEBOT_ROUTE_CERTIFIER_VALID) {
		Level_metadata_live_work_summary.compiled_selector_successes++;
	} else if (valid == GUIDEBOT_ROUTE_CERTIFIER_INVALID)
		Level_metadata_live_work_summary.compiled_selector_failures++;
	if (Level_metadata_route_certifier_summary.evaluated_actions >
	    Level_metadata_live_work_summary
	        .compiled_selector_max_evaluated_actions)
		Level_metadata_live_work_summary
		    .compiled_selector_max_evaluated_actions =
		    Level_metadata_route_certifier_summary.evaluated_actions;
	return valid;
}

static void level_metadata_run_route_shadow(
    const level_metadata_scan_view *view,
    int endpoint_kind,
    int route_target_seg)
{
	guidebot_route_decision primary;
	guidebot_route_decision shadow;
	char problem[128];
	int shadow_valid;
	unsigned int hints = 0;
	unsigned int shadow_fvi_count;
	unsigned long long mismatch_hash;
	const unsigned int saved_fvi_count = Level_metadata_analysis_fvi_count;
	const int saved_budget_exhausted =
	    Level_metadata_analysis_budget_exhausted;
	const int saved_cancelled = Level_metadata_analysis_cancelled;
#ifdef __ANDROID__
	const long long started_us = android_profile_monotonic_us();
	unsigned long long elapsed_us;
#else
	const unsigned long long elapsed_us = 0;
#endif

	if (!Level_metadata_route_shadow_summary.enabled || !view ||
	    endpoint_kind != ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL ||
	    !Level_metadata_live_snapshot_valid)
		return;
#ifdef __ANDROID__
	Level_metadata_live_work_summary.blocked_full_plan_calls++;
	debug_log(
	    DLOG_GUIDEBOT,
	    "route_work_deferred reason=shadow_full_plan stage=shadow "
	    "elapsed_us=0 incumbent=%d",
	    Level_metadata_live_route_state_valid);
	return;
#endif
	level_metadata_state_clear(&Level_metadata_shadow_route_state);
	memset(
	    &Level_metadata_shadow_plan_summary, 0,
	    sizeof(Level_metadata_shadow_plan_summary));
	Level_metadata_shadow_plan_summary.first_pending_step = -1;
	Level_metadata_shadow_plan_summary.first_pending_path_terminal_segment = -1;
	Level_metadata_shadow_plan_summary.partial_frontier_segment = -1;
	problem[0] = '\0';
	level_metadata_analysis_budget_reset();
	shadow_valid = route_planner_plan_view(
	    view,
	    endpoint_kind,
	    route_target_seg,
	    &Level_metadata_shadow_route_state,
	    NULL,
	    &Level_metadata_shadow_plan_summary,
	    problem,
	    sizeof(problem));
	if (Level_metadata_analysis_cancelled ||
	    (Level_metadata_analysis_budget_exhausted && !shadow_valid))
		shadow_valid = 0;
	shadow_fvi_count = Level_metadata_analysis_fvi_count;
#ifdef __ANDROID__
	elapsed_us = (unsigned long long) (android_profile_monotonic_us() -
	                                   started_us);
#endif
	Level_metadata_analysis_fvi_count = saved_fvi_count;
	Level_metadata_analysis_budget_exhausted = saved_budget_exhausted;
	Level_metadata_analysis_cancelled = saved_cancelled;
	guidebot_route_decision_project(
	    Level_metadata_live_route_state_valid
	        ? &Level_metadata_live_route_state
	        : NULL,
	    Level_metadata_live_plan_summary_valid
	        ? &Level_metadata_live_plan_summary
	        : NULL,
	    &Level_metadata_live_snapshot,
	    Level_metadata_route_readiness,
	    route_target_seg,
	    &primary);
	guidebot_route_decision_project(
	    shadow_valid ? &Level_metadata_shadow_route_state : NULL,
	    shadow_valid ? &Level_metadata_shadow_plan_summary : NULL,
	    &Level_metadata_live_snapshot,
	    shadow_valid ? Level_metadata_route_readiness
	                 : LEVEL_METADATA_READINESS_FAILED,
	    route_target_seg,
	    &shadow);
	if (Level_metadata_route_readiness ==
	    LEVEL_METADATA_READINESS_CALCULATING)
		hints |= GUIDEBOT_ROUTE_SHADOW_HINT_CACHE_READINESS;
	if (Level_metadata_canonical_snapshot_valid &&
	    Level_metadata_canonical_snapshot.navigation_hash !=
	        Level_metadata_live_snapshot.navigation_hash)
		hints |= GUIDEBOT_ROUTE_SHADOW_HINT_REVERSIBLE_WALL_STATE;
	guidebot_route_shadow_record(
	    &Level_metadata_route_shadow_summary,
	    Level_metadata_live_route_state_valid &&
	        Level_metadata_live_plan_summary_valid,
	    &primary,
	    shadow_valid,
	    &shadow,
	    shadow_fvi_count,
	    elapsed_us,
	    &Level_metadata_live_snapshot,
#ifdef DXX_BUILD_DESCENT_II
	    ROUTE_ANALYSIS_CACHE_GAME_D2,
#else
	    ROUTE_ANALYSIS_CACHE_GAME_D1,
#endif
	    Current_level_num,
	    hints);
	if (Level_metadata_route_shadow_summary.mismatch_kind !=
	    GUIDEBOT_ROUTE_SHADOW_MATCH)
		route_snapshot_capture_replay_fixture(view);
	mismatch_hash = primary.decision_hash ^
	                (shadow.decision_hash << 1) ^
	                (unsigned long long) (unsigned int) primary.path_terminal_segment << 17 ^
	                (unsigned long long) (unsigned int) shadow.path_terminal_segment << 33 ^
	                (unsigned long long)
	                    Level_metadata_route_shadow_summary.fixture.reason_kind;
#ifdef __ANDROID__
	if (Level_metadata_route_shadow_summary.mismatch_kind !=
	        GUIDEBOT_ROUTE_SHADOW_MATCH &&
	    mismatch_hash != Level_metadata_route_shadow_logged_hash) {
		Level_metadata_route_shadow_logged_hash = mismatch_hash;
		debug_log(
		    DLOG_GUIDEBOT,
		    "route_shadow_mismatch reason=%s level=%d primary=%llu shadow=%llu "
		    "primary_terminal=%d shadow_terminal=%d topology=%llu state=%llu "
		    "fvi=%u us=%llu\n",
		    guidebot_route_shadow_reason_name(
		        Level_metadata_route_shadow_summary.fixture.reason_kind),
		    Current_level_num,
		    primary.decision_hash,
		    shadow.decision_hash,
		    primary.path_terminal_segment,
		    shadow.path_terminal_segment,
		    Level_metadata_live_snapshot.topology_hash,
		    Level_metadata_live_snapshot.state_hash,
		    shadow_fvi_count,
		    elapsed_us);
	}
#else
	(void) mismatch_hash;
#endif
}

#if defined(LEVEL_METADATA_REQUEST_TRANSITS) && defined(DXX_XL_RUNTIME)
static unsigned int secret_area_request_exits(void *user, int segment, int entry);
#endif

/* Snapshot identity and progression are always rebuilt. Share only
 * checked turns with the same hull and collision inputs. */
static int level_metadata_build_snapshot(level_metadata_scan_view *view, route_snapshot_summary *snapshot)
{
#ifndef LEVEL_METADATA_REQUEST_TRANSITS
	return route_snapshot_build_summary(view, snapshot, NULL, 0);
#else
#ifdef DXX_XL_RUNTIME
	const int xl_level = xl_level_extensions_active();
#else
	const int xl_level = 0;
#endif
	if (snapshot != &Level_metadata_canonical_snapshot && !xl_level)
		return route_snapshot_build_summary(view, snapshot, NULL, 0);

	guidebot_transit_cache *cache = &Level_metadata_request_transits;
	cache->num_segments = 0;
	const int eligible = Level_metadata_topology_valid && view->num_segments > 0 &&
	                     view->segment_transit_mask == secret_area_segment_transit_mask &&
	                     view->num_segments <= LEVEL_METADATA_MAX_SEGMENTS && view->passage_radius > 0 &&
	                     Level_metadata_analysis_fvi_limit == LEVEL_METADATA_ANALYSIS_FVI_LIMIT;
#ifdef DXX_XL_RUNTIME
	const int track = eligible && xl_level && !Level_metadata_cancel_callback &&
	                  !Level_metadata_analysis_cancelled && !Level_metadata_analysis_budget_exhausted;
	const int reuse = track ? secret_area_same_sweep_faces(view->num_segments, view->passage_radius) : -1;
#ifdef DXX_XL_NAVIGATION_FIXTURE
	xl_navigation_reused_turns = reuse > 0;
#endif
	Level_metadata_record_sweeps = reuse == 0;
	if (reuse > 0) {
		memcpy(cache->exits, Level_metadata_snapshot_turns.exits, view->num_segments * sizeof(cache->exits[0]));
		view->segment_transit_mask = secret_area_request_exits;
	}
#endif
	if (eligible) {
		cache->num_segments = view->num_segments;
		cache->radius = view->passage_radius;
		if (view->segment_transit_mask == secret_area_segment_transit_mask) {
			memset(cache->exits, 0, view->num_segments * sizeof(cache->exits[0]));
			view->segment_transit_mask = secret_area_record_transit_mask;
		}
	}
	const int valid = route_snapshot_build_summary(view, snapshot, NULL, 0);
	if (eligible)
		view->segment_transit_mask = secret_area_segment_transit_mask;
	if (!valid || Level_metadata_analysis_budget_exhausted || Level_metadata_analysis_cancelled)
		cache->num_segments = 0;
#ifdef DXX_XL_RUNTIME
	Level_metadata_record_sweeps = 0;
	if (reuse < 0 || !cache->num_segments)
		Level_metadata_snapshot_turns.num_segments = 0;
	else if (!reuse) {
		Level_metadata_snapshot_turns.num_segments = cache->num_segments;
		Level_metadata_snapshot_turns.radius = cache->radius;
		memcpy(Level_metadata_snapshot_turns.exits, cache->exits, cache->num_segments * sizeof(cache->exits[0]));
	}
#endif
	return valid;
#endif
}

static void level_metadata_rescan_current_level_internal(
    int start_objnum,
    int route_target_seg,
    int route_only,
    level_metadata_unexplored_route *unexplored_result)
{
#ifdef __ANDROID__
	const long long rescan_started_us = android_profile_monotonic_us();
#endif
	const int continuing_live_work =
	    route_only && Level_metadata_live_route_work_pending;
	const int lightweight_unexplored_work =
	    route_only && unexplored_result &&
	    (Level_metadata_live_snapshot_valid ||
	     Level_metadata_canonical_snapshot_valid);
	level_metadata_scan_view *view = level_metadata_refresh_scan_view(start_objnum);
#ifdef __ANDROID__
	const long long refresh_finished_us = android_profile_monotonic_us();
	long long snapshot_finished_us = refresh_finished_us;
	long long visibility_finished_us = refresh_finished_us;
	long long summary_finished_us = refresh_finished_us;
	long long planning_finished_us = refresh_finished_us;
#endif

	Level_metadata_route_start_objnum = start_objnum;
	Level_metadata_route_start_seg = view->start_segment;
	Level_metadata_live_route_target_seg = route_target_seg;
	if (!route_only) {
		level_metadata_route_shadow_reset();
		memset(
		    &Level_metadata_live_work_summary, 0,
		    sizeof(Level_metadata_live_work_summary));
		memset(
		    &Level_metadata_route_certifier_workspace, 0,
		    sizeof(Level_metadata_route_certifier_workspace));
		memset(
		    &Level_metadata_route_frontier_workspace, 0,
		    sizeof(Level_metadata_route_frontier_workspace));
		level_metadata_invalidate_live_route_work();
		level_metadata_report_progress("level_topology", 0, 1);
		Level_metadata_canonical_analysis_profile_hash =
		    level_metadata_analysis_profile_hash(view);
		Level_metadata_live_route_state_valid = 0;
		Level_metadata_live_plan_summary_valid = 0;
		Level_metadata_live_route_provenance =
		    LEVEL_METADATA_ROUTE_PROVENANCE_NONE;
		Level_metadata_live_snapshot_valid = 0;
		Level_metadata_published_route_decision_valid = 0;
		guidebot_route_decision_clear(
		    &Level_metadata_published_route_decision);
		Level_metadata_canonical_snapshot_valid = level_metadata_build_snapshot(view, &Level_metadata_canonical_snapshot);
#ifdef __ANDROID__
		snapshot_finished_us = android_profile_monotonic_us();
#endif
		level_metadata_visibility_cache_sync();
#ifdef __ANDROID__
		visibility_finished_us = android_profile_monotonic_us();
#endif
		if (Level_metadata_canonical_snapshot_valid)
			level_metadata_seed_snapshot_generations(
			    &Level_metadata_canonical_snapshot);
		level_metadata_report_progress("level_topology", 1, 1);
	} else if (!continuing_live_work && !lightweight_unexplored_work) {
		route_snapshot_summary previous_snapshot;
		int previous_valid = Level_metadata_live_snapshot_valid ||
		                     Level_metadata_canonical_snapshot_valid;
		if (Level_metadata_live_snapshot_valid)
			previous_snapshot = Level_metadata_live_snapshot;
		else if (Level_metadata_canonical_snapshot_valid)
			previous_snapshot = Level_metadata_canonical_snapshot;
		Level_metadata_live_snapshot_valid = level_metadata_build_snapshot(view, &Level_metadata_live_snapshot);
		level_metadata_visibility_cache_sync();
		if (Level_metadata_live_snapshot_valid) {
			if (previous_valid)
				level_metadata_advance_snapshot_generations(
				    &Level_metadata_live_snapshot,
				    &previous_snapshot);
			else
				level_metadata_seed_snapshot_generations(
				    &Level_metadata_live_snapshot);
		}
	}
	if (!continuing_live_work && !lightweight_unexplored_work) {
		Level_metadata_progression_object_audit_hash_valid =
		    route_snapshot_build_domain_hash(
		        view,
		        ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS,
		        &Level_metadata_progression_object_audit_hash,
		        NULL);
		Level_metadata_navigation_access_audit_hash_valid =
		    route_snapshot_build_domain_hash(
		        view,
		        ROUTE_SNAPSHOT_DOMAIN_NAVIGATION_ACCESS,
		        &Level_metadata_navigation_access_audit_hash,
		        NULL);
	}
	if (!route_only) {
		level_metadata_state shared_route;
		char problem[128];
		int route_cache_saved = 0;

		memset(&Level_metadata_wall_shot_diagnostics, 0,
		       sizeof(Level_metadata_wall_shot_diagnostics));
		level_metadata_report_progress("level_summary", 0, 1);
#ifdef DXX_BUILD_DESCENT_II
		Level_metadata_canonical_reactor = 0;
		Level_metadata_canonical_boss = 0;
#endif
		level_metadata_scan_level_summary(view, &Level_metadata_canonical_state);
#ifdef __ANDROID__
		summary_finished_us = android_profile_monotonic_us();
#endif
		level_metadata_report_progress("level_summary", 1, 1);
		level_metadata_state_clear(&shared_route);
		memset(&Level_metadata_canonical_plan_summary, 0,
		       sizeof(Level_metadata_canonical_plan_summary));
		Level_metadata_canonical_plan_summary.first_pending_step = -1;
		Level_metadata_canonical_plan_summary.first_pending_path_terminal_segment = -1;
		Level_metadata_canonical_plan_summary.partial_frontier_segment = -1;
		level_metadata_report_progress("route_planning", 0, 1);
		level_metadata_analysis_budget_reset();
		Level_metadata_canonical_plan_summary_valid =
		    level_metadata_analysis_cache_load(
		        &shared_route, &Level_metadata_canonical_plan_summary);
		if (!Level_metadata_canonical_plan_summary_valid &&
		    Level_metadata_expensive_planning_allowed) {
			level_metadata_visibility_checkpoint_load();
			Level_metadata_canonical_plan_summary_valid = route_planner_plan_view(
			    view,
			    ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL,
			    -1,
			    &shared_route,
			    NULL,
			    &Level_metadata_canonical_plan_summary,
			    problem,
			    sizeof(problem));
			if (Level_metadata_canonical_plan_summary_valid)
				route_cache_saved = level_metadata_analysis_cache_save(
				    &shared_route,
				    &Level_metadata_canonical_plan_summary);
		}
		if (Level_metadata_analysis_cancelled ||
		    (Level_metadata_analysis_budget_exhausted &&
		     !Level_metadata_canonical_plan_summary_valid)) {
			Level_metadata_canonical_plan_summary_valid = 0;
			snprintf(
			    problem, sizeof(problem), "%s",
			    Level_metadata_analysis_cancelled
			        ? "metadata analysis cancelled"
			        : "metadata analysis exceeded its collision-work budget");
		}
		if (Level_metadata_canonical_plan_summary_valid) {
			level_metadata_apply_planned_route(
			    &Level_metadata_canonical_state, &shared_route);
			Level_metadata_expensive_planning_allowed = 1;
			Level_metadata_route_readiness =
			    shared_route.route_status == LEVEL_METADATA_ROUTE_OK ? LEVEL_METADATA_READINESS_COMPLETE : Level_metadata_canonical_plan_summary.first_pending_step >= 0     ? LEVEL_METADATA_READINESS_NEXT_READY
			                                                                                           : Level_metadata_canonical_plan_summary.partial_frontier_segment >= 0 ? LEVEL_METADATA_READINESS_PARTIAL
			                                                                                                                                                                 : LEVEL_METADATA_READINESS_FAILED;
		} else {
			Level_metadata_canonical_state.travel_distance = 0.0;
			Level_metadata_canonical_state.travel_time_seconds = 0;
			Level_metadata_canonical_state.route_status = LEVEL_METADATA_ROUTE_FAILED;
			Level_metadata_canonical_state.route_step_count = 0;
			memset(Level_metadata_canonical_state.route_steps, 0,
			       sizeof(Level_metadata_canonical_state.route_steps));
			snprintf(Level_metadata_canonical_state.route_problem,
			         sizeof(Level_metadata_canonical_state.route_problem),
			         "%s",
			         Level_metadata_expensive_planning_allowed ? (problem[0] ? problem : "shared route planning failed") : "route metadata still calculating");
			Level_metadata_canonical_state.route_note[0] = '\0';
			Level_metadata_route_readiness =
			    Level_metadata_expensive_planning_allowed ? LEVEL_METADATA_READINESS_FAILED : LEVEL_METADATA_READINESS_CALCULATING;
		}
		if (Level_metadata_canonical_plan_summary_valid)
			Level_metadata_route_revision++;
		level_metadata_report_progress("route_planning", 1, 1);
		level_metadata_visibility_checkpoint_flush();
		if (route_cache_saved &&
		    Level_metadata_canonical_plan_summary_valid &&
		    shared_route.route_status == LEVEL_METADATA_ROUTE_OK)
			level_metadata_visibility_checkpoint_discard_completed();
		level_metadata_trace_wall_shot_diagnostics();
#ifdef __ANDROID__
		planning_finished_us = android_profile_monotonic_us();
		debug_log(
		    DLOG_PROFILING,
		    "route_metadata_phases level=%d mode=%s refresh_us=%lld "
		    "snapshot_us=%lld visibility_sync_us=%lld summary_us=%lld "
		    "planning_us=%lld",
		    Current_level_num,
		    Level_metadata_expensive_planning_allowed ? "analyze" : "prepare",
		    refresh_finished_us - rescan_started_us,
		    snapshot_finished_us - refresh_finished_us,
		    visibility_finished_us - snapshot_finished_us,
		    summary_finished_us - visibility_finished_us,
		    planning_finished_us - summary_finished_us);
#endif
	}
	if (route_only) {
		char problem[128];
		int endpoint_kind = ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL;
		const int incumbent_valid =
		    Level_metadata_live_route_state_valid &&
		    Level_metadata_live_plan_summary_valid;
		int candidate_provenance = LEVEL_METADATA_ROUTE_PROVENANCE_NONE;
		int candidate_valid = 0;
		int certifier_pending = 0;
		int deferred = 0;
#ifdef __ANDROID__
		guidebot_route_certifier_budget certifier_budget;
		long long live_stage_started_us;
		unsigned long long live_stage_elapsed_us;
		unsigned long long refresh_elapsed_us;
#endif
		problem[0] = '\0';

		if (unexplored_result)
			endpoint_kind = ROUTE_PLANNER_ENDPOINT_UNEXPLORED;
		else if (route_target_seg >= 0)
			endpoint_kind = ROUTE_PLANNER_ENDPOINT_SEGMENT;

		level_metadata_state_clear(&Level_metadata_live_candidate_state);
		memset(&Level_metadata_live_candidate_summary, 0,
		       sizeof(Level_metadata_live_candidate_summary));
		Level_metadata_live_candidate_summary.first_pending_step = -1;
		Level_metadata_live_candidate_summary
		    .first_pending_path_terminal_segment = -1;
		Level_metadata_live_candidate_summary.partial_frontier_segment = -1;
		level_metadata_analysis_budget_reset();
		memset(
		    &Level_metadata_live_candidate_certificate, 0,
		    sizeof(Level_metadata_live_candidate_certificate));
		Level_metadata_live_candidate_certificate.status =
		    GUIDEBOT_ROUTE_CERTIFICATE_UNCHECKED;
		Level_metadata_live_candidate_certificate.source_trigger = -1;
		Level_metadata_live_candidate_certificate.source_wall = -1;
		Level_metadata_live_candidate_certificate.source_object = -1;
		Level_metadata_live_candidate_certificate.frontier_segment = -1;
		if (!Level_metadata_live_route_work_pending)
			guidebot_route_certifier_reset_job(
			    &Level_metadata_route_certifier_workspace);
#ifdef __ANDROID__
		live_stage_started_us = android_profile_monotonic_us();
		certifier_budget.clock_us = level_metadata_live_work_clock_us;
		certifier_budget.clock_user = NULL;
		certifier_budget.deadline_us =
		    (unsigned long long) live_stage_started_us + 2000ULL;
		certifier_budget.work_limit = 512;
		if (endpoint_kind == ROUTE_PLANNER_ENDPOINT_UNEXPLORED) {
			const int endpoint_result =
			    guidebot_route_find_unexplored_budgeted(
			        view, &Level_metadata_route_certifier_workspace,
			        unexplored_result, &certifier_budget);

			candidate_valid =
			    endpoint_result == GUIDEBOT_ROUTE_CERTIFIER_VALID;
			certifier_pending =
			    endpoint_result == GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			Level_metadata_live_route_work_pending = certifier_pending;
			if (candidate_valid) {
				level_metadata_build_unexplored_candidate(
				    view, unexplored_result,
				    &Level_metadata_live_candidate_state,
				    &Level_metadata_live_candidate_summary);
				if (!Level_metadata_live_snapshot_valid &&
				    Level_metadata_canonical_snapshot_valid) {
					Level_metadata_live_snapshot =
					    Level_metadata_canonical_snapshot;
					Level_metadata_live_snapshot_valid = 1;
				}
				if (Level_metadata_live_snapshot_valid)
					route_snapshot_build_domain_hash(
					    view, ROUTE_SNAPSHOT_DOMAIN_AUTOMAP,
					    &Level_metadata_live_snapshot.automap_hash,
					    NULL);
				Level_metadata_live_candidate_certificate.status =
				    GUIDEBOT_ROUTE_CERTIFICATE_VALID;
				Level_metadata_live_candidate_certificate.frontier_segment =
				    unexplored_result->waypoint_seg;
				candidate_provenance =
				    LEVEL_METADATA_ROUTE_PROVENANCE_CERTIFIER;
			}
		}
#endif
		if (endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL) {
			int certifier_result;

			Level_metadata_analysis_cache_summary.live_reuse_attempts++;
#ifdef __ANDROID__
			live_stage_started_us = android_profile_monotonic_us();
			certifier_budget.deadline_us =
			    (unsigned long long) live_stage_started_us + 2000ULL;
#endif
			certifier_result = level_metadata_select_compiled_route(
			    view, &Level_metadata_live_candidate_state,
			    &Level_metadata_live_candidate_summary,
			    &Level_metadata_live_candidate_certificate,
#ifdef __ANDROID__
			    &certifier_budget
#else
			    NULL
#endif
			);
			candidate_valid =
			    certifier_result == GUIDEBOT_ROUTE_CERTIFIER_VALID;
			certifier_pending =
			    certifier_result == GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			Level_metadata_live_route_work_pending = certifier_pending;
			if (candidate_valid)
				candidate_provenance =
				    LEVEL_METADATA_ROUTE_PROVENANCE_COMPILED_SELECTOR;
#ifdef __ANDROID__
			live_stage_elapsed_us = (unsigned long long) (android_profile_monotonic_us() - live_stage_started_us);
			Level_metadata_analysis_cache_summary.live_reuse_total_us +=
			    live_stage_elapsed_us;
			level_metadata_record_live_reuse_timing(live_stage_elapsed_us);
			if (live_stage_elapsed_us >
			    Level_metadata_analysis_cache_summary.live_reuse_max_us)
				Level_metadata_analysis_cache_summary.live_reuse_max_us =
				    live_stage_elapsed_us;
#endif
		}
		if (candidate_valid)
			Level_metadata_analysis_cache_summary.live_reuses++;
		else if (!certifier_pending &&
		         endpoint_kind != ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL &&
		         Level_metadata_expensive_planning_allowed &&
		         level_metadata_gameplay_full_planner_allowed()) {
			if (endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL)
				Level_metadata_analysis_cache_summary.live_fallbacks++;
			Level_metadata_live_work_summary.full_plan_calls++;
#ifdef __ANDROID__
			live_stage_started_us = android_profile_monotonic_us();
#endif
			candidate_valid = route_planner_plan_view(
			    view,
			    endpoint_kind,
			    route_target_seg,
			    &Level_metadata_live_candidate_state,
			    unexplored_result,
			    &Level_metadata_live_candidate_summary,
			    problem,
			    sizeof(problem));
			if (candidate_valid) {
				Level_metadata_live_candidate_certificate.status =
				    GUIDEBOT_ROUTE_CERTIFICATE_VALID;
				candidate_provenance =
				    LEVEL_METADATA_ROUTE_PROVENANCE_FULL_PLANNER;
			}
#ifdef __ANDROID__
			if (candidate_valid &&
			    Level_metadata_live_candidate_summary.first_pending_step >= 0 &&
			    Level_metadata_live_candidate_summary.first_pending_step <
			        Level_metadata_live_candidate_state.route_step_count) {
				const level_metadata_route_step *pending =
				    &Level_metadata_live_candidate_state.route_steps
				         [Level_metadata_live_candidate_summary.first_pending_step];

				debug_log(
				    DLOG_GUIDEBOT,
				    "route_full_planner step=%d kind=%d activation=%d seg=%d "
				    "terminal=%d wall=%d trigger=%d key=%d label=%s\n",
				    Level_metadata_live_candidate_summary.first_pending_step,
				    pending->kind, pending->activation_kind, pending->seg,
				    Level_metadata_live_candidate_summary
				        .first_pending_path_terminal_segment,
				    pending->wall_num, pending->trigger_num, pending->key_index,
				    pending->label);
			}
#endif
#ifdef __ANDROID__
			if (endpoint_kind == ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL) {
				live_stage_elapsed_us = (unsigned long long) (android_profile_monotonic_us() - live_stage_started_us);
				Level_metadata_analysis_cache_summary.live_fallback_total_us +=
				    live_stage_elapsed_us;
				if (live_stage_elapsed_us >
				    Level_metadata_analysis_cache_summary.live_fallback_max_us)
					Level_metadata_analysis_cache_summary.live_fallback_max_us =
					    live_stage_elapsed_us;
			}
#endif
		} else if (!candidate_valid &&
		           (certifier_pending ||
		            (endpoint_kind != ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL &&
		             Level_metadata_expensive_planning_allowed))) {
			deferred = 1;
			if (!certifier_pending)
				Level_metadata_live_work_summary.blocked_full_plan_calls++;
			Level_metadata_live_work_summary.deferred_refreshes++;
			if (incumbent_valid)
				Level_metadata_live_work_summary.retained_incumbents++;
			else
				Level_metadata_live_work_summary
				    .deferred_without_incumbent++;
#ifdef __ANDROID__
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_work_deferred reason=%s "
			    "stage=live_refresh elapsed_us=%llu pending=0x%x "
			    "incumbent=%d endpoint=%d",
			    certifier_pending ? "budget" : "full_plan_forbidden",
			    (unsigned long long) (android_profile_monotonic_us() -
			                          rescan_started_us),
			    Level_metadata_live_work_summary.pending_event_mask,
			    incumbent_valid, endpoint_kind);
#endif
		}
		if (Level_metadata_analysis_cancelled ||
		    (Level_metadata_analysis_budget_exhausted &&
		     !candidate_valid)) {
			candidate_valid = 0;
			snprintf(
			    problem, sizeof(problem), "%s",
			    Level_metadata_analysis_cancelled
			        ? "metadata analysis cancelled"
			        : "metadata analysis exceeded its collision-work budget");
		}
		if (candidate_valid) {
			Level_metadata_live_route_state =
			    Level_metadata_live_candidate_state;
			Level_metadata_live_plan_summary =
			    Level_metadata_live_candidate_summary;
			Level_metadata_live_certificate =
			    Level_metadata_live_candidate_certificate;
			Level_metadata_live_route_state_valid = 1;
			Level_metadata_live_plan_summary_valid = 1;
			Level_metadata_live_route_provenance = candidate_provenance;
			if (candidate_provenance ==
			    LEVEL_METADATA_ROUTE_PROVENANCE_FULL_PLANNER)
				level_metadata_certify_fresh_live_plan();
			level_metadata_publish_live_route_decision();
		} else if (deferred && incumbent_valid) {
			Level_metadata_live_route_state_valid = 1;
			Level_metadata_live_plan_summary_valid = 1;
		} else if (!deferred || !incumbent_valid) {
			level_metadata_state_clear(&Level_metadata_live_route_state);
			Level_metadata_live_route_state.route_status =
			    deferred ? LEVEL_METADATA_ROUTE_PARTIAL
			             : LEVEL_METADATA_ROUTE_FAILED;
			snprintf(Level_metadata_live_route_state.route_problem,
			         sizeof(Level_metadata_live_route_state.route_problem),
			         "shared route planner: %s",
			         deferred     ? "live route calculation deferred"
			         : problem[0] ? problem
			                      : "unknown failure");
			memset(&Level_metadata_live_plan_summary, 0,
			       sizeof(Level_metadata_live_plan_summary));
			Level_metadata_live_plan_summary.first_pending_step = -1;
			Level_metadata_live_plan_summary
			    .first_pending_path_terminal_segment = -1;
			Level_metadata_live_plan_summary.partial_frontier_segment = -1;
			Level_metadata_live_route_state_valid = deferred;
			Level_metadata_live_plan_summary_valid = deferred;
			Level_metadata_live_route_provenance =
			    LEVEL_METADATA_ROUTE_PROVENANCE_NONE;
			memset(&Level_metadata_live_certificate, 0,
			       sizeof(Level_metadata_live_certificate));
			Level_metadata_live_certificate.status =
			    GUIDEBOT_ROUTE_CERTIFICATE_UNCHECKED;
			level_metadata_publish_live_route_decision();
		}
		if (!deferred)
			level_metadata_run_route_shadow(
			    view, endpoint_kind, route_target_seg);
#ifdef __ANDROID__
		refresh_elapsed_us =
		    (unsigned long long) (android_profile_monotonic_us() -
		                          rescan_started_us);
		live_stage_elapsed_us =
		    (unsigned long long) (android_profile_monotonic_us() -
		                          live_stage_started_us);
		Level_metadata_live_work_summary.last_tick_us =
		    live_stage_elapsed_us;
		Level_metadata_live_work_summary.last_refresh_us =
		    refresh_elapsed_us;
		Level_metadata_live_work_summary.route_ticks++;
		if (certifier_pending)
			Level_metadata_live_work_summary.deferred_ticks++;
		else
			Level_metadata_live_work_summary.completed_ticks++;
		if (live_stage_elapsed_us > 4000ULL) {
			Level_metadata_live_work_summary.tick_overruns++;
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_work_overrun stage=live_refresh elapsed_us=%llu "
			    "budget_us=2000 pending=%d",
			    live_stage_elapsed_us, certifier_pending);
		}
		if (live_stage_elapsed_us >
		    Level_metadata_live_work_summary.max_tick_us)
			Level_metadata_live_work_summary.max_tick_us =
			    live_stage_elapsed_us;
		if (refresh_elapsed_us >
		    Level_metadata_live_work_summary.max_refresh_us)
			Level_metadata_live_work_summary.max_refresh_us =
			    refresh_elapsed_us;
		if (refresh_elapsed_us > 4000ULL) {
			Level_metadata_live_work_summary.refresh_overruns++;
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_work_overrun stage=refresh elapsed_us=%llu "
			    "budget_us=4000 pending=%d",
			    refresh_elapsed_us, certifier_pending);
		}
#endif
	}
}

int level_metadata_try_load_pending_cache(void)
{
	level_metadata_state shared_route;
	route_planner_plan_summary summary;
	int improved;

	if ((Level_metadata_canonical_plan_summary_valid &&
	     Level_metadata_route_readiness == LEVEL_METADATA_READINESS_COMPLETE) ||
	    !Level_metadata_canonical_snapshot_valid)
		return Level_metadata_canonical_plan_summary_valid;
#ifdef __ANDROID__
	if (atomic_load(&Level_metadata_background_result) < 0) {
		Level_metadata_route_readiness = LEVEL_METADATA_READINESS_FAILED;
		Level_metadata_canonical_state.route_status = LEVEL_METADATA_ROUTE_FAILED;
		snprintf(Level_metadata_canonical_state.route_problem,
		         sizeof(Level_metadata_canonical_state.route_problem), "%s",
		         "background route analysis failed");
		return 0;
	}
#endif
	level_metadata_state_clear(&shared_route);
	memset(&summary, 0, sizeof(summary));
	summary.first_pending_step = -1;
	summary.first_pending_path_terminal_segment = -1;
	summary.partial_frontier_segment = -1;
	if (!level_metadata_analysis_cache_load(&shared_route, &summary)) {
#ifdef __ANDROID__
		if (atomic_load(&Level_metadata_background_result) > 0) {
			Level_metadata_analysis_cache_summary
			    .publication_adoption_attempts++;
			if (Level_metadata_analysis_cache_summary
			        .publication_adoption_attempts >=
			    LEVEL_METADATA_MAX_PUBLICATION_ADOPTION_ATTEMPTS) {
				Level_metadata_analysis_cache_summary
				    .publication_adoption_failures++;
				Level_metadata_route_readiness =
				    LEVEL_METADATA_READINESS_FAILED;
				Level_metadata_canonical_state.route_status =
				    LEVEL_METADATA_ROUTE_FAILED;
				snprintf(
				    Level_metadata_canonical_state.route_problem,
				    sizeof(Level_metadata_canonical_state.route_problem), "%s",
				    "published route metadata could not be adopted");
				debug_log(
				    DLOG_PROFILING,
				    "route_metadata cache adoption failed attempts=%u file=%s misses=%u rejections=%u io_errors=%u physfs=%s",
				    Level_metadata_analysis_cache_summary
				        .publication_adoption_attempts,
				    Level_metadata_analysis_cache_summary.filename,
				    Level_metadata_analysis_cache_summary.misses,
				    Level_metadata_analysis_cache_summary.rejections,
				    Level_metadata_analysis_cache_summary.io_errors,
				    PHYSFS_getLastError());
				return 0;
			}
		}
		if (atomic_load(&Level_metadata_background_result) > 0 &&
		    !Level_metadata_pending_cache_miss_logged) {
			debug_log(
			    DLOG_PROFILING,
			    "route_metadata cache adoption miss file=%s misses=%u rejections=%u io_errors=%u physfs=%s",
			    Level_metadata_analysis_cache_summary.filename,
			    Level_metadata_analysis_cache_summary.misses,
			    Level_metadata_analysis_cache_summary.rejections,
			    Level_metadata_analysis_cache_summary.io_errors,
			    PHYSFS_getLastError());
			Level_metadata_pending_cache_miss_logged = 1;
		}
#endif
		return 0;
	}
	improved =
	    !Level_metadata_canonical_plan_summary_valid ||
	    shared_route.route_status == LEVEL_METADATA_ROUTE_OK ||
	    shared_route.route_step_count >
	        Level_metadata_canonical_state.route_step_count;
	if (!improved)
		return 0;
	level_metadata_apply_planned_route(
	    &Level_metadata_canonical_state, &shared_route);
	Level_metadata_canonical_plan_summary = summary;
	Level_metadata_canonical_plan_summary_valid = 1;
	Level_metadata_route_readiness =
	    shared_route.route_status == LEVEL_METADATA_ROUTE_OK ? LEVEL_METADATA_READINESS_COMPLETE : summary.first_pending_step >= 0     ? LEVEL_METADATA_READINESS_NEXT_READY
	                                                                                           : summary.partial_frontier_segment >= 0 ? LEVEL_METADATA_READINESS_PARTIAL
	                                                                                                                                   : LEVEL_METADATA_READINESS_FAILED;
	Level_metadata_expensive_planning_allowed = 1;
	Level_metadata_route_revision++;
#ifdef __ANDROID__
	Level_metadata_pending_cache_miss_logged = 0;
	debug_log(DLOG_PROFILING,
	          "route_metadata cache adopted file=%s readiness=%s steps=%d",
	          Level_metadata_analysis_cache_summary.filename,
	          level_metadata_route_readiness_name(Level_metadata_route_readiness),
	          shared_route.route_step_count);
#endif
	return 1;
}

void level_metadata_note_background_result(int success)
{
#ifdef __ANDROID__
	atomic_store(&Level_metadata_background_result, success ? 1 : -1);
	debug_log(DLOG_GAME, "Route metadata background result=%s",
	          success ? "cache_published" : "failed");
#else
	(void) success;
#endif
}

int level_metadata_get_route_readiness(void)
{
	return Level_metadata_route_readiness;
}

const char *level_metadata_route_readiness_name(int readiness)
{
	switch (readiness) {
		case LEVEL_METADATA_READINESS_CALCULATING: return "calculating";
		case LEVEL_METADATA_READINESS_NEXT_READY: return "next_ready";
		case LEVEL_METADATA_READINESS_COMPLETE: return "complete";
		case LEVEL_METADATA_READINESS_PARTIAL: return "partial";
		case LEVEL_METADATA_READINESS_FAILED: return "failed";
		default: return "unknown";
	}
}

void level_metadata_rescan_current_level(void)
{
	level_metadata_rescan_current_level_internal(-1, -1, 0, NULL);
}

void level_metadata_rescan_current_level_from_object(int objnum)
{
	level_metadata_rescan_current_level_internal(objnum, -1, 0, NULL);
}

void level_metadata_rescan_route_from_object(int objnum)
{
	level_metadata_rescan_current_level_internal(objnum, -1, 1, NULL);
}

void level_metadata_rescan_route_to_segment_from_object(int objnum, int target_seg)
{
	level_metadata_rescan_current_level_internal(objnum, target_seg, 1, NULL);
}

int level_metadata_rescan_unexplored_route_from_object(
    int objnum,
    level_metadata_unexplored_route *result)
{
	if (result) {
		memset(result, 0, sizeof(*result));
		result->target_seg = -1;
		result->waypoint_seg = -1;
	}
	level_metadata_rescan_current_level_internal(objnum, -1, 1, result);
	return result && result->target_seg >= 0;
}

int level_metadata_get_route_start_objnum(void)
{
	return Level_metadata_route_start_objnum;
}

int level_metadata_get_route_start_seg(void)
{
	return Level_metadata_route_start_seg;
}

int level_metadata_get_visibility_cache_summary(
    level_metadata_visibility_cache_summary *summary)
{
	if (!summary)
		return 0;
	*summary = Level_metadata_visibility_summary;
	return 1;
}

unsigned int level_metadata_get_visibility_checkpoint_sequence(void)
{
	return Level_metadata_visibility_checkpoint_sequence;
}

unsigned int level_metadata_get_route_revision(void)
{
	return Level_metadata_route_revision;
}

int level_metadata_get_route_analysis_cache_summary(
    route_analysis_cache_summary *summary)
{
	unsigned long long samples[ROUTE_ANALYSIS_TIMING_SAMPLE_CAPACITY];
	unsigned int count;
	unsigned int index;

	if (!summary)
		return 0;
	*summary = Level_metadata_analysis_cache_summary;
	count = summary->live_reuse_sample_count;
	for (index = 0; index < count; ++index) {
		unsigned int insert = index;

		samples[index] = summary->live_reuse_samples[index];
		while (insert > 0 && samples[insert - 1] > samples[insert]) {
			unsigned long long temporary = samples[insert - 1];
			samples[insert - 1] = samples[insert];
			samples[insert] = temporary;
			insert--;
		}
	}
	if (count > 0) {
		unsigned int p95_rank = (count * 95 + 99) / 100;

		if (count & 1)
			summary->live_reuse_median_us = samples[count / 2];
		else {
			unsigned long long lower = samples[count / 2 - 1];
			unsigned long long upper = samples[count / 2];
			summary->live_reuse_median_us = lower + (upper - lower) / 2;
		}
		summary->live_reuse_p95_us = samples[p95_rank - 1];
	}
#ifdef __ANDROID__
	return 1;
#else
	return 0;
#endif
}

int level_metadata_get_live_work_summary(
    level_metadata_live_work_summary *summary)
{
	if (!summary)
		return 0;
	*summary = Level_metadata_live_work_summary;
	summary->pending = Level_metadata_live_route_work_pending;
	summary->reachability_cursor =
	    Level_metadata_route_certifier_workspace.reach_head;
	summary->firing_candidate_cursor =
	    Level_metadata_route_certifier_workspace.firing_search_segment;
	summary->firing_candidate_pass =
	    Level_metadata_route_certifier_workspace.firing_search_pass;
	summary->unexplored_candidate_cursor =
	    Level_metadata_route_certifier_workspace.unexplored_scan_segment;
	return 1;
}

int level_metadata_live_route_work_pending(void)
{
	return Level_metadata_live_route_work_pending;
}

void level_metadata_invalidate_live_route_work(void)
{
	Level_metadata_live_route_work_pending = 0;
	Level_metadata_live_work_summary.pending_event_mask = 0;
	guidebot_route_certifier_reset_job(
	    &Level_metadata_route_certifier_workspace);
}

void level_metadata_set_live_work_pending_event_mask(
    unsigned int event_mask)
{
	Level_metadata_live_work_summary.pending_event_mask = event_mask;
}

void secret_area_level_loaded(const char *filename)
{
#ifdef DXX_XL_RUNTIME
	xl_route_remember_timed_transport(NULL);
#endif
	PHYSFS_file *file;
	unsigned char buffer[4096];
	PHYSFS_sint64 remaining;
	unsigned long long hash = 1469598103934665603ULL;
	Secret_area_inventory_valid = 0;
	Secret_area_texture_complete = 0;
	Secret_area_level_identity = 0;
	Secret_area_native_d1_level_identity = 0;
	secret_area_state_clear(&Secret_area_state);
	snprintf(Secret_area_level_file, sizeof(Secret_area_level_file), "%s", filename ? filename : "");
	file = PHYSFSX_openReadBuffered(Secret_area_level_file);
	if (!file)
		return;
	remaining = PHYSFS_fileLength(file);
	if (remaining <= 0) {
		PHYSFS_close(file);
		return;
	}
	while (remaining > 0) {
		PHYSFS_uint32 count = remaining > (PHYSFS_sint64) sizeof(buffer) ? sizeof(buffer) : (PHYSFS_uint32) remaining;
		PHYSFS_uint32 i;
		if (PHYSFS_read(file, buffer, 1, count) != count) {
			PHYSFS_close(file);
			return;
		}
		for (i = 0; i < count; ++i)
			hash = (hash ^ buffer[i]) * 1099511628211ULL;
		remaining -= count;
	}
	PHYSFS_close(file);
	Secret_area_native_d1_level_identity = (hash ^ 1u) * 1099511628211ULL;
	if (!Secret_area_native_d1_level_identity)
		Secret_area_native_d1_level_identity = 1;
#ifdef DXX_BUILD_DESCENT_II
	hash = (hash ^ ((Current_mission && EMULATING_D1) ? 3u : 2u)) * 1099511628211ULL;
#else
	hash = (hash ^ 1u) * 1099511628211ULL;
#endif
	Secret_area_level_identity = hash ? hash : 1;
}

int secret_area_liquid_metadata_complete(void)
{
	return Secret_area_texture_complete;
}

static int secret_area_animation_flags(int texture)
{
	int i, effect = -1, flags = 0;
	if (texture < 0 || texture >= NumTextures || texture >= MAX_TEXTURES)
		return -1;
	if (Secret_area_texture_flags[texture] != -2)
		return Secret_area_texture_flags[texture];
	Secret_area_texture_flags[texture] = -1;
	if (Num_effects < 0 || Num_effects > MAX_EFFECTS)
		return -1;
	for (i = 0; i < Num_effects; ++i)
		if (Effects[i].changing_wall_texture == texture) {
			if (effect >= 0)
				return -1;
			effect = i;
		}
	if (effect >= 0) {
		const eclip *clip = &Effects[effect];
		if (clip->crit_clip != -1 || clip->dest_bm_num > 0 ||
		    clip->vc.num_frames <= 0 ||
		    clip->vc.num_frames > (int) (sizeof(clip->vc.frames) / sizeof(clip->vc.frames[0])))
			return -1;
		for (i = 0; i < clip->vc.num_frames; ++i) {
			int bitmap = clip->vc.frames[i].index;
			if (bitmap <= 0 || bitmap >= MAX_BITMAP_FILES || Secret_area_bitmap_flags[bitmap] < 0)
				return -1;
			flags |= Secret_area_bitmap_flags[bitmap];
		}
	} else {
		int bitmap = Textures[texture].index;
		if (TmapInfo[texture].eclip_num >= 0 || bitmap <= 0 || bitmap >= MAX_BITMAP_FILES)
			return -1;
		flags = Secret_area_bitmap_flags[bitmap];
	}
	Secret_area_texture_flags[texture] = flags;
	return flags;
}

static int secret_area_side_is_concealed_liquid(void *user, int seg, int side)
{
	int wall, base, overlay, flags, material;
	(void) user;
	wall = Segments[seg].sides[side].wall_num;
	if (!secret_area_wall_index_valid(wall) || Walls[wall].type != WALL_ILLUSION ||
	    (Walls[wall].flags & WALL_ILLUSION_OFF))
		return 0;
	base = Segments[seg].sides[side].tmap_num;
	overlay = Segments[seg].sides[side].tmap_num2 & 0x3fff;
	if (base < 0 || base >= NumTextures || base >= MAX_TEXTURES ||
	    overlay >= NumTextures || overlay >= MAX_TEXTURES)
		return 0;
	material = TmapInfo[base].flags;
	if (overlay)
		material |= TmapInfo[overlay].flags;
#ifdef DXX_BUILD_DESCENT_II
	if (!(material & (TMI_WATER | TMI_VOLATILE)))
#else
	if (!(material & TMI_VOLATILE))
#endif
		return 0;
	if (!Secret_area_texture_complete)
		return 0;
	flags = secret_area_animation_flags(overlay ? overlay : base);
	if (flags < 0)
		return 0;
	/* Ordinary overlay holes reveal the base; reject when that base may
	 * itself be transparent, even if doorway flag logic treats it as opaque */
	if (overlay && (flags & BM_FLAG_TRANSPARENT)) {
		int base_flags = secret_area_animation_flags(base);
		if (base_flags < 0 || (base_flags & BM_FLAG_TRANSPARENT))
			return 0;
	}
	return !(flags & (overlay ? BM_FLAG_SUPER_TRANSPARENT : BM_FLAG_TRANSPARENT));
}

static int secret_area_liquid_side_has_trigger(void *user, int seg, int side)
{
	(void) user;
	return Secret_area_trigger_side[seg][side];
}

static int secret_area_liquid_side_passable(void *user, int seg, int side)
{
	return secret_area_side_is_flyable(user, seg, side) &&
	       Level_metadata_side_clearance[seg][side] >= secret_area_player_radius();
}

#ifdef DXX_BUILD_DESCENT_II
/* A switch may reveal a separate reward pocket without being progression.
 * Accept only a sealed, physically connected leaf with one controlled entry */
static int secret_area_open_target_is_reward_leaf(int entry, int entry_side, const int *outside_distance, int segment_count)
{
	static unsigned char seen[SECRET_AREA_MAX_SEGMENTS];
	static int pending[SECRET_AREA_MAX_SEGMENTS];
	int head = 0, tail = 0, objnum, reward = 0;
	int child = Segments[entry].children[entry_side];
	int back = secret_area_reverse_side(NULL, entry, child);
	if (back < 0 || segment_count > SECRET_AREA_MAX_SEGMENTS)
		return 0;
	memset(seen, 0, sizeof(seen));
	seen[child] = 1;
	pending[tail++] = child;
	while (head < tail) {
		int seg = pending[head++], side;
		if (secret_area_segment_special(NULL, seg) != 0)
			return 0;
		for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			int next = Segments[seg].children[side], reverse;
			if (seg == child && side == back)
				continue;
			if (Secret_area_trigger_side[seg][side] || secret_area_side_has_exit_trigger(NULL, seg, side))
				return 0;
			if (next == -1)
				continue;
			if (next < 0 || next >= segment_count || outside_distance[next] >= 0 ||
			    !secret_area_liquid_side_passable(NULL, seg, side))
				return 0;
			reverse = secret_area_reverse_side(NULL, seg, next);
			if (reverse < 0 || Segments[next].children[reverse] != seg ||
			    !secret_area_liquid_side_passable(NULL, next, reverse))
				return 0;
			if (!seen[next]) {
				seen[next] = 1;
				pending[tail++] = next;
			}
		}
	}
	for (objnum = 0; objnum <= Highest_object_index; ++objnum) {
		const object *obj = &Objects[objnum];
		int id;
		if (obj->type == OBJ_NONE || (obj->flags & OF_SHOULD_BE_DEAD) ||
		    obj->segnum < 0 || obj->segnum >= segment_count || !seen[obj->segnum])
			continue;
		if (obj->type == OBJ_HOSTAGE || obj->type == OBJ_CNTRLCEN)
			return 0;
		if (obj->type == OBJ_POWERUP) {
			id = obj->id;
			if (id == POW_KEY_BLUE || id == POW_KEY_RED || id == POW_KEY_GOLD)
				return 0;
			reward = 1;
		}
		if (level_metadata_guaranteed_definition_key(objnum) >= 0)
			return 0;
		if (obj->contains_type == OBJ_POWERUP && obj->contains_count > 0) {
			id = obj->contains_id;
			if (id == POW_KEY_BLUE || id == POW_KEY_RED || id == POW_KEY_GOLD)
				return 0;
			reward = 1;
		}
	}
	return reward;
}
#endif

static int secret_area_optional_open_trigger(void *user, int seg, int side, const int *outside_distance, int segment_count)
{
#ifdef DXX_BUILD_DESCENT_II
	int wall = Segments[seg].sides[side].wall_num;
	int trigger_num, link, links;
	(void) user;
	/* Do not exempt a switch that is itself controlled by another trigger */
	if (Secret_area_trigger_side[seg][side] != 1 || !secret_area_wall_index_valid(wall))
		return 0;
	trigger_num = wall_trigger_index(Walls[wall].trigger);
	if (trigger_num < 0 || trigger_num >= Num_triggers || Triggers[trigger_num].type != TT_OPEN_WALL)
		return 0;
	links = secret_area_bounded_trigger_link_count(trigger_num);
	if (links != 1 || links != Triggers[trigger_num].num_links)
		return 0;
	for (link = 0; link < links; ++link) {
		int target = Triggers[trigger_num].seg[link];
		int target_side = Triggers[trigger_num].side[link];
		int child, reverse;
		if (target < 0 || target >= segment_count || target_side < 0 || target_side >= MAX_SIDES_PER_SEGMENT)
			return 0;
		child = Segments[target].children[target_side];
		if (getenv("DXX_SECRET_LIQUID_TRACE"))
			fprintf(stderr, "SECRET-LIQUID optional_switch source=%d/%d target=%d/%d child=%d distances=%d/%d\n", seg, side, target, target_side, child, outside_distance[target], child >= 0 && child < segment_count ? outside_distance[child] : -999);
		if (child < 0 || child >= segment_count || outside_distance[target] < 0 || outside_distance[child] >= 0)
			return 0;
		if (!secret_area_open_target_is_reward_leaf(target, target_side, outside_distance, segment_count))
			return 0;
		reverse = secret_area_reverse_side(NULL, target, child);
		if (reverse < 0 || Segments[child].children[reverse] != target ||
		    secret_area_side_has_exit_trigger(NULL, target, target_side) ||
		    secret_area_side_has_exit_trigger(NULL, child, reverse))
			return 0;
	}
	return 1;
#else
	(void) user;
	(void) seg;
	(void) side;
	(void) outside_distance;
	(void) segment_count;
	return 0;
#endif
}

static void secret_area_prepare_texture_facts(void)
{
	int i, seg, side;
	Secret_area_texture_complete = piggy_read_level_bitmap_flags(
	    Secret_area_level_file, Secret_area_bitmap_flags, MAX_BITMAP_FILES);
	for (i = 0; i < MAX_TEXTURES; ++i)
		Secret_area_texture_flags[i] = -2;
	/* Resolve every relevant frame before scanning so failure cannot depend on
	 * side traversal order. No liquid surfaces means no texture dependency */
	{
		int has_liquid = 0, complete = Secret_area_texture_complete;
		for (seg = 0; seg < Num_segments && seg < SECRET_AREA_MAX_SEGMENTS; ++seg)
			for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
				int wall = Segments[seg].sides[side].wall_num;
				int base = Segments[seg].sides[side].tmap_num;
				int overlay = Segments[seg].sides[side].tmap_num2 & 0x3fff;
				int material;
				if (!secret_area_wall_index_valid(wall) || Walls[wall].type != WALL_ILLUSION ||
				    (Walls[wall].flags & WALL_ILLUSION_OFF))
					continue;
				if (base < 0 || base >= NumTextures || base >= MAX_TEXTURES ||
				    overlay >= NumTextures || overlay >= MAX_TEXTURES) {
					has_liquid = 1;
					complete = 0;
					continue;
				}
				material = TmapInfo[base].flags | (overlay ? TmapInfo[overlay].flags : 0);
#ifdef DXX_BUILD_DESCENT_II
				if (!(material & (TMI_WATER | TMI_VOLATILE)))
#else
				if (!(material & TMI_VOLATILE))
#endif
					continue;
				has_liquid = 1;
				if (getenv("DXX_SECRET_LIQUID_TRACE"))
					fprintf(stderr, "SECRET-LIQUID seg=%d side=%d child=%d wall=%d base=%d overlay=%d flags=%d clearance=%d radius=%d fly=%d\n",
					        seg, side, Segments[seg].children[side], wall, base, overlay,
					        Secret_area_texture_complete ? secret_area_animation_flags(overlay ? overlay : base) : -1,
					        Level_metadata_side_clearance[seg][side], secret_area_player_radius(), secret_area_side_is_flyable(NULL, seg, side));
				if (!Secret_area_texture_complete || secret_area_animation_flags(overlay ? overlay : base) < 0 ||
				    (overlay && (secret_area_animation_flags(overlay) & BM_FLAG_TRANSPARENT) &&
				     secret_area_animation_flags(base) < 0))
					complete = 0;
			}
		Secret_area_texture_complete = !has_liquid || complete;
	}
	memset(Secret_area_trigger_side, 0, sizeof(Secret_area_trigger_side));
	for (seg = 0; seg < Num_segments && seg < SECRET_AREA_MAX_SEGMENTS; ++seg)
		for (side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			int wall = Segments[seg].sides[side].wall_num;
			if (secret_area_wall_index_valid(wall) && wall_trigger_index(Walls[wall].trigger) != -1) {
				Secret_area_trigger_side[seg][side] |= 1;
#ifdef DXX_BUILD_DESCENT_II
				if (getenv("DXX_SECRET_LIQUID_TRACE") && wall_trigger_index(Walls[wall].trigger) >= 0 && wall_trigger_index(Walls[wall].trigger) < Num_triggers)
					fprintf(stderr, "SECRET-LIQUID source=%d/%d trigger=%d type=%d\n", seg, side, wall_trigger_index(Walls[wall].trigger), Triggers[wall_trigger_index(Walls[wall].trigger)].type);
#endif
			}
		}
	for (i = 0; i < Num_triggers && i < MAX_TRIGGERS; ++i) {
		int link;
		for (link = 0; link < secret_area_bounded_trigger_link_count(i); ++link) {
			seg = Triggers[i].seg[link];
			side = Triggers[i].side[link];
#ifdef DXX_BUILD_DESCENT_II
			if (getenv("DXX_SECRET_LIQUID_TRACE"))
				fprintf(stderr, "SECRET-LIQUID target trigger=%d type=%d seg=%d side=%d\n", i, Triggers[i].type, seg, side);
#endif
			if (seg >= 0 && seg < Num_segments && seg < SECRET_AREA_MAX_SEGMENTS && side >= 0 && side < MAX_SIDES_PER_SEGMENT)
				Secret_area_trigger_side[seg][side] |= 2;
		}
	}
}

static void secret_area_scan_current_level(int allow_expensive_planning)
{
	secret_area_scan_view view;
	int start_segment;
#ifdef __ANDROID__
	const long long started_us = android_profile_monotonic_us();
	long long topology_finished_us;
	long long secret_scan_finished_us;
#endif

	secret_area_trace("start");
	Level_metadata_expensive_planning_allowed = allow_expensive_planning;
	Secret_area_reveal_unfound = 0;
	Level_metadata_objective_mode = LEVEL_METADATA_OBJECTIVES_OFF;
	Level_metadata_topology_valid = 0;
	secret_area_ensure_level_topology();
#ifdef __ANDROID__
	topology_finished_us = android_profile_monotonic_us();
#endif
	memset(&view, 0, sizeof(view));
	view.num_segments = Num_segments;
	view.num_walls = Num_walls;
	view.start_segment = secret_area_player_start(&start_segment, NULL) ? start_segment : Player_init[Player_num].segnum;
	view.max_generated = SECRET_AREA_MAX_GENERATED;
	view.wall_type_blastable = WALL_BLASTABLE;
	view.wall_type_door = WALL_DOOR;
	view.wall_type_illusion = WALL_ILLUSION;
	view.wall_type_open = WALL_OPEN;
	view.wall_flag_door_locked = WALL_DOOR_LOCKED;
	view.wall_flag_illusion_off = WALL_ILLUSION_OFF;
	view.wall_key_none = KEY_NONE;
	view.wall_key_blue = KEY_BLUE;
	view.wall_key_red = KEY_RED;
	view.wall_key_gold = KEY_GOLD;
	view.wall_clip_hidden = WCF_HIDDEN;
	view.obj_type_none = OBJ_NONE;
	view.obj_type_robot = OBJ_ROBOT;
	view.obj_type_hostage = OBJ_HOSTAGE;
	view.obj_type_powerup = OBJ_POWERUP;
	view.obj_type_control_center = OBJ_CNTRLCEN;
	view.obj_flag_should_be_dead = OF_SHOULD_BE_DEAD;
	view.powerup_key_blue = POW_KEY_BLUE;
	view.powerup_key_red = POW_KEY_RED;
	view.powerup_key_gold = POW_KEY_GOLD;
	view.segment_special_control_center = SEGMENT_IS_CONTROLCEN;
	view.segment_special_robotmaker = SEGMENT_IS_ROBOTMAKER;
	view.segment_child = secret_area_segment_child;
	view.reverse_side = secret_area_reverse_side;
	view.wall_num = secret_area_wall_num;
	view.wall_type = secret_area_wall_type;
	view.wall_flags = secret_area_wall_flags;
	view.wall_keys = secret_area_wall_keys;
	view.wall_clip_flags = secret_area_wall_clip_flags;
	view.segment_special = secret_area_segment_special;
	view.segment_center = secret_area_segment_center;
	view.object_count = secret_area_object_count;
	view.object_segment = secret_area_object_segment;
	view.object_type = secret_area_object_type;
	view.object_id = secret_area_object_id;
	view.object_flags = secret_area_object_flags;
	view.object_contains_type = secret_area_object_contains_type;
	view.object_contains_id = secret_area_object_contains_id;
	view.object_contains_count = secret_area_object_contains_count;
	view.powerup_name = secret_area_powerup_name;
	view.side_has_exit_trigger = secret_area_side_has_exit_trigger;
	view.triggered_side_opener_count = secret_area_triggered_side_opener_count;
	view.triggered_side_opener_segment = secret_area_triggered_side_opener_segment;
	view.triggered_side_opener_side = secret_area_triggered_side_opener_side;
	view.triggered_side_opener_wall_num = secret_area_triggered_side_opener_wall_num;
	level_metadata_report_progress("secret_areas", 0, 1);
	if (!Secret_area_inventory_valid) {
		secret_area_prepare_texture_facts();
		view.side_is_concealed_liquid = secret_area_side_is_concealed_liquid;
		view.side_has_trigger = secret_area_liquid_side_has_trigger;
		view.side_is_physically_passable = secret_area_liquid_side_passable;
		view.side_has_optional_open_trigger = secret_area_optional_open_trigger;
		secret_area_scan_level(&view, &Secret_area_state);
		Secret_area_inventory_valid = 1;
	}
	level_metadata_report_progress("secret_areas", 1, 1);
#ifdef __ANDROID__
	secret_scan_finished_us = android_profile_monotonic_us();
#endif
	level_metadata_rescan_current_level();
#ifdef DXX_BUILD_DESCENT_II
	prepare_optional_switches(view.start_segment);
	prepare_linked_panels();
	prepare_shutter_route();
	prepare_grille_flare();
#endif
#ifdef LEVEL_METADATA_REQUEST_TRANSITS
	Level_metadata_transits_prepared = Level_metadata_request_transits.num_segments != 0;
#endif
#ifdef __ANDROID__
	debug_log(
	    DLOG_PROFILING,
	    "route_metadata level=%d mode=%s readiness=%s elapsed_us=%lld "
	    "topology_us=%lld secret_scan_us=%lld metadata_us=%lld "
	    "cache_hits=%u cache_misses=%u fvi=%u visibility_entries=%d",
	    Current_level_num,
	    allow_expensive_planning ? "analyze" : "prepare",
	    level_metadata_route_readiness_name(Level_metadata_route_readiness),
	    android_profile_monotonic_us() - started_us,
	    topology_finished_us - started_us,
	    secret_scan_finished_us - topology_finished_us,
	    android_profile_monotonic_us() - secret_scan_finished_us,
	    Level_metadata_analysis_cache_summary.hits,
	    Level_metadata_analysis_cache_summary.misses,
	    Level_metadata_analysis_fvi_count,
	    Level_metadata_visibility_summary.entries);
#endif
	secret_area_trace("done");
}

void secret_area_rescan_current_level(void)
{
	secret_area_scan_current_level(1);
}

void secret_area_prepare_current_level(void)
{
#ifdef __ANDROID__
	android_route_metadata_invalidate_pending();
	atomic_store(&Level_metadata_background_result, 0);
	Level_metadata_pending_cache_miss_logged = 0;
	Level_metadata_analysis_cache_summary.publication_adoption_attempts = 0;
	Level_metadata_analysis_cache_summary.publication_adoption_failures = 0;
#endif
	secret_area_scan_current_level(0);
}

const secret_area_state *secret_area_get_state(void)
{
	return &Secret_area_state;
}

const level_metadata_state *level_metadata_get_state(void)
{
	return &Level_metadata_canonical_state;
}

const level_metadata_state *level_metadata_get_canonical_state(void)
{
	return &Level_metadata_canonical_state;
}

int level_metadata_get_canonical_route_plan_summary(
    route_planner_plan_summary *summary)
{
	if (!summary || !Level_metadata_canonical_plan_summary_valid)
		return 0;
	*summary = Level_metadata_canonical_plan_summary;
	return 1;
}

const level_metadata_state *level_metadata_get_live_route_state(void)
{
	return Level_metadata_live_route_state_valid ? &Level_metadata_live_route_state : NULL;
}

int level_metadata_get_live_route_plan_summary(
    route_planner_plan_summary *summary)
{
	if (!summary || !Level_metadata_live_plan_summary_valid)
		return 0;
	*summary = Level_metadata_live_plan_summary;
	return 1;
}

int level_metadata_get_live_route_decision(guidebot_route_decision *decision)
{
	if (!decision || !Level_metadata_published_route_decision_valid)
		return 0;
	*decision = Level_metadata_published_route_decision;
	return 1;
}

int level_metadata_get_live_route_provenance(void)
{
	return Level_metadata_live_route_provenance;
}

const char *level_metadata_route_provenance_name(int provenance)
{
	switch (provenance) {
		case LEVEL_METADATA_ROUTE_PROVENANCE_CERTIFIER:
			return "certifier";
		case LEVEL_METADATA_ROUTE_PROVENANCE_FULL_PLANNER:
			return "full_planner";
		case LEVEL_METADATA_ROUTE_PROVENANCE_COMPILED_SELECTOR:
			return "compiled_selector";
		default:
			return "none";
	}
}

void level_metadata_set_route_shadow_enabled(int enabled)
{
	level_metadata_route_shadow_reset();
	Level_metadata_route_shadow_summary.enabled = enabled != 0;
}

int level_metadata_get_route_shadow_summary(
    guidebot_route_shadow_summary *summary)
{
	if (!summary)
		return 0;
	*summary = Level_metadata_route_shadow_summary;
	return 1;
}

int level_metadata_get_canonical_route_snapshot(
    route_snapshot_summary *summary)
{
	if (!summary || !Level_metadata_canonical_snapshot_valid)
		return 0;
	*summary = Level_metadata_canonical_snapshot;
	return 1;
}

int level_metadata_get_live_route_snapshot(route_snapshot_summary *summary)
{
	if (!summary || !Level_metadata_live_snapshot_valid)
		return 0;
	*summary = Level_metadata_live_snapshot;
	return 1;
}

int level_metadata_route_audit_domain(
    int start_objnum, int domain, unsigned int *work_units)
{
	const route_snapshot_summary *baseline =
	    Level_metadata_live_snapshot_valid
	        ? &Level_metadata_live_snapshot
	    : Level_metadata_canonical_snapshot_valid
	        ? &Level_metadata_canonical_snapshot
	        : NULL;
	level_metadata_scan_view *view;
	unsigned long long current_hash;
	unsigned long long baseline_hash;

	if (work_units)
		*work_units = 0;
	if (!baseline)
		return -1;
	switch (domain) {
		case ROUTE_SNAPSHOT_DOMAIN_START:
			baseline_hash = baseline->start_hash;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_PROGRESSION:
			baseline_hash = baseline->progression_hash;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_NAVIGATION:
			if (!Level_metadata_navigation_access_audit_hash_valid)
				return -1;
			baseline_hash =
			    Level_metadata_navigation_access_audit_hash;
			domain = ROUTE_SNAPSHOT_DOMAIN_NAVIGATION_ACCESS;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_TRIGGERS:
			baseline_hash = baseline->trigger_hash;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_OBJECTS:
			baseline_hash = baseline->object_hash;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_AUTOMAP:
			baseline_hash = baseline->automap_hash;
			break;
		case ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS:
			if (!Level_metadata_progression_object_audit_hash_valid)
				return -1;
			baseline_hash =
			    Level_metadata_progression_object_audit_hash;
			break;
		default: return -1;
	}
	view = level_metadata_refresh_scan_view(start_objnum);
	if (!route_snapshot_build_domain_hash(
	        view, domain, &current_hash, work_units))
		return -1;
	return current_hash != baseline_hash;
}

int level_metadata_validate_live_route_certificate(
    int start_objnum, unsigned int *work_units)
{
	level_metadata_scan_view *view;
	const level_metadata_route_step *step;
	int index;

	if (work_units)
		*work_units = 0;
	if (!Level_metadata_live_route_state_valid ||
	    !Level_metadata_live_plan_summary_valid ||
	    Level_metadata_live_certificate.status !=
	        GUIDEBOT_ROUTE_CERTIFICATE_VALID)
		return -1;
	index = Level_metadata_live_plan_summary.first_pending_step;
	if (index < 0 ||
	    index >= Level_metadata_live_route_state.route_step_count)
		return 1;
	view = level_metadata_refresh_scan_view(start_objnum);
	step = &Level_metadata_live_route_state.route_steps[index];
	if (work_units)
		*work_units = step->opened_link_count > 0
		                  ? (unsigned int) step->opened_link_count
		                  : 1;
	if (!level_metadata_route_step_required_by_world_state(view, step))
		return 0;
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT ||
	    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE) {
		if (!guidebot_route_gate_robot_available(view, step))
			return 0;
	} else if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE) {
		if (!level_metadata_counted_gate_step_pending(view, step))
			return 0;
	} else if (step->kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	           step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING &&
	           (step->trigger_num < 0 || step->trigger_num >= view->num_triggers ||
	            (view->trigger_flags &&
	             (view->trigger_flags(view->user, step->trigger_num) &
	              view->trigger_flag_disabled) != 0)))
		return 0;
	if (Level_metadata_live_certificate.source_object >= 0 &&
	    view->object_count && view->object_flags &&
	    (Level_metadata_live_certificate.source_object >=
	         view->object_count(view->user) ||
	     (view->object_flags(
	          view->user, Level_metadata_live_certificate.source_object) &
	      view->obj_flag_should_be_dead) != 0))
		return 0;
	return 1;
}

int level_metadata_prepare_guidebot_path_view(int start_objnum)
{
	return level_metadata_refresh_scan_view(start_objnum) != NULL;
}

const level_metadata_scan_view *level_metadata_route_view_current(int start_objnum)
{
	return level_metadata_refresh_scan_view(start_objnum);
}

int level_metadata_prepare_route_step_current(int start_objnum, level_metadata_route_step *step)
{
	guidebot_route_certifier_summary summary = { 0 };
	if (!step || !level_metadata_refresh_scan_view(start_objnum))
		return 0;
	return guidebot_route_prepare_compiled_step_current(&Level_metadata_scan_view, step, &summary);
}

int level_metadata_get_timed_transport_current(int hidden, int wall, level_metadata_route_step *step)
{
#ifdef DXX_XL_RUNTIME
	if (!step || !ConsoleObject || !xl_route_has_timed_transport() || !secret_area_current_key_mask())
		return 0;
	const int actor = Level_metadata_game_context.start_objnum;
	const int pilot = Players[Player_num].objnum;
	// A detour must never rebuild the level's clearance graph for a different hull.
	if (Level_metadata_clearance_radius != secret_area_player_radius() ||
	    secret_area_navigator_radius(actor) > Level_metadata_clearance_radius)
		return 0;
	const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
	const level_metadata_state *plan = xl_route_timed_transport_after_key(&Level_metadata_canonical_state, view, hidden, wall);
	level_metadata_route_step next;
	const int found = plan && guidebot_route_find_progress_past_hidden_door(view, plan, hidden, 1, &Level_metadata_route_frontier_workspace, &next, NULL, NULL) &&
	                  !next.requires_phoenix && !next.requires_guided_missile && !next.requires_vulcan &&
	                  (next.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	                   (next.activation_pos_valid && next.aim_pos_valid &&
	                    secret_area_live_switch_hit(next.seg, next.activation_pos, next.wall_num, next.aim_pos, NULL)));
	if (actor != pilot)
		level_metadata_refresh_scan_view(actor);
	if (found)
		*step = next;
	return found;
#else
	(void) hidden;
	(void) wall;
	(void) step;
	return 0;
#endif
}

#if defined(DXX_XL_RUNTIME) && defined(LEVEL_METADATA_REQUEST_TRANSITS)
/* Companion requests invalidate this table on changes to passage state.
 * Zero is unknown. One is a checked entrance with no usable exits. */
static unsigned int secret_area_request_exits(void *user, int segment, int entry)
{
	const guidebot_transit_cache *cache = &Level_metadata_request_transits;
	if (segment >= 0 && segment < cache->num_segments && entry >= 0 && entry < MAX_SIDES_PER_SEGMENT) {
		const unsigned int saved = cache->exits[segment][entry];
		if (saved)
			return saved - 1;
	}
	return secret_area_segment_transit_mask(user, segment, entry);
}
#endif

#ifdef DXX_XL_RUNTIME
static const level_metadata_scan_view *secret_area_request_view(
    const level_metadata_scan_view *view, level_metadata_scan_view *request)
{
#ifdef LEVEL_METADATA_REQUEST_TRANSITS
	if (view && view->segment_transit_mask == secret_area_segment_transit_mask &&
	    view->num_segments > 0 && view->num_segments == Level_metadata_request_transits.num_segments &&
	    view->passage_radius > 0 && view->passage_radius == Level_metadata_request_transits.radius) {
		*request = *view;
		request->segment_transit_mask = secret_area_request_exits;
		return request;
	}
#else
	(void) request;
#endif
	return view;
}
#endif

int level_metadata_get_xl_continuation_current(level_metadata_route_step *step)
{
#ifdef DXX_XL_RUNTIME
	if (!step || !ConsoleObject || !xl_route_continuation_available())
		return 0;
	const int previous_start = Level_metadata_game_context.start_objnum;
	const int pilot = Players[Player_num].objnum;
	const int failed_start = Level_metadata_canonical_state.route_status == LEVEL_METADATA_ROUTE_FAILED &&
	                                 Level_metadata_canonical_state.route_step_count == 1 &&
	                                 Level_metadata_canonical_state.route_steps[0].kind == LEVEL_METADATA_ROUTE_START
	                             ? Level_metadata_canonical_state.route_steps[0].seg
	                             : -1;
	const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
	int counted_prefix = 0;
	if (view && Level_metadata_canonical_state.route_status == LEVEL_METADATA_ROUTE_PARTIAL) {
		for (int index = 1; index < Level_metadata_canonical_state.route_step_count; ++index) {
			const level_metadata_route_step *saved = &Level_metadata_canonical_state.route_steps[index];
			if (level_metadata_route_step_required_by_world_state(view, saved)) {
				counted_prefix = 0;
				break;
			}
			if (saved->trigger_num >= 0 &&
			    (saved->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT ||
			     saved->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE))
				counted_prefix = 1;
		}
	}
	level_metadata_scan_view request;
	view = secret_area_request_view(view, &request);
	const int selected = xl_route_continuation_step_current(view, failed_start, counted_prefix, step);
	if (previous_start != pilot)
		level_metadata_refresh_scan_view(previous_start);
	return selected;
#else
	(void) step;
	return 0;
#endif
}

#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
static int level_metadata_panel_shot_from_pose(level_metadata_route_step *step, const wall *panel,
                                               int id, int room, const vms_vector *pose,
                                               const vms_vector *target_point, const vms_vector *approach,
                                               secret_area_open_walls *opening, unsigned char *observed)
{
	object ship = *ConsoleObject;
	ship.pos = *pose;
	ship.segnum = room;
	vms_vector aim, direction;
	aim = *target_point;
	const fix distance = vm_vec_normalized_dir(&direction, &aim, &ship.pos);
	const int64_t range = (int64_t) Weapon_info[id].speed[Difficulty_level] * Weapon_info[id].lifetime / F1_0;
	if (!distance || distance >= range || find_point_seg(&ship.pos, room) != room ||
	    route_object_intersects_blocking_wall(&ship))
		return 0;
	fvi_query q = { 0 };
	fvi_info hit = { 0 };
	q.thisobjnum = Players[Player_num].objnum;
	q.p0 = (vms_vector *) approach;
	q.p1 = &ship.pos;
	q.startseg = room;
	q.rad = ship.size;
	if (!level_metadata_analysis_consume_fvi() || find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != room)
		return 0;
	vm_vector_2_matrix(&ship.orient, &direction, NULL, NULL);
	vms_matrix inverse;
	vm_copy_transpose_matrix(&inverse, &ship.orient);
	for (int gun = 0; gun < 2; ++gun) {
		vms_vector point = Player_ship->gun_points[gun], offset, muzzle, end;
		if (xl_level_extensions_active())
			xl_model_gun_point(&ship, gun, &point);
		vm_vec_rotate(&offset, &point, &inverse);
		vm_vec_add(&muzzle, &ship.pos, &offset);
		q.p0 = &ship.pos;
		q.p1 = &muzzle;
		q.startseg = room;
		q.rad = 0x10;
		q.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS | (observed ? FQ_GET_SEGLIST : 0);
		if (opening) {
			q.flags |= FQ_PASSABLE_WALL_CALLBACK;
			q.wall_is_passable = secret_area_listed_wall_passable;
			q.wall_is_passable_user = opening;
		}
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		const int launch = find_vector_intersection(&q, &hit);
		secret_area_watch_shot_path(launch, &hit, observed);
		if (launch != HIT_NONE || hit.hit_seg < 0)
			continue;
		q.startseg = hit.hit_seg;
		q.p0 = &muzzle;
		vm_vec_scale_add(&end, &muzzle, &direction, vm_vec_dist(&muzzle, &aim) + i2f(12));
		q.p1 = &end;
		q.rad = level_metadata_get_weapon_projectile_radius(id);
		q.flags |= FQ_TRANSPOINT;
		if (!level_metadata_analysis_consume_fvi())
			return 0;
		const int fate = find_vector_intersection(&q, &hit);
		secret_area_watch_shot_path(fate, &hit, observed);
		if (fate != HIT_WALL || hit.hit_side_seg != panel->segnum || hit.hit_side != panel->sidenum ||
		    vm_vec_dist(&muzzle, &hit.hit_pnt) >= range)
			continue;
		const unsigned overlay = (unsigned short) Segments[panel->segnum].sides[panel->sidenum].tmap_num2;
		fix u, v;
		find_hitpoint_uv(&u, &v, NULL, &hit.hit_pnt, &Segments[panel->segnum], panel->sidenum, 0);
		if (xl_level_extensions_active() ? xl_texture_pixel_transparency(overlay & 0x3fff, overlay >> 14, u, v) : !collide_effect_pixel_opaque(overlay, u, v))
			continue;
		if (!step)
			return 1;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
		step->seg = step->path_terminal_segment = room;
		step->path_segment_count = 1;
		step->side = panel->sidenum;
		step->switch_guidance_candidate_count = 0;
		step->activation_pos_valid = step->aim_pos_valid = step->label_pos_valid = 1;
		const int position[3] = { ship.pos.x, ship.pos.y, ship.pos.z };
		const int target[3] = { aim.x, aim.y, aim.z };
		memcpy(step->activation_pos, position, sizeof(position));
		memcpy(step->aim_pos, target, sizeof(target));
		memcpy(step->label_pos, target, sizeof(target));
		step->switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
		snprintf(step->label, sizeof(step->label), "Shoot switch trigger %d", step->trigger_num);
		return 1;
	}
	return 0;
}

static vms_vector secret_area_panel_offset(const int corners[4], int edge, const vms_vector *center)
{
	vms_vector mid, offset, point;
	vm_vec_avg(&mid, &Vertices[corners[edge]], &Vertices[corners[(edge + 1) % 4]]);
	vm_vec_sub(&offset, &mid, center);
	vm_vec_scale_add(&point, center, &offset, F1_0 / 4);
	return point;
}

/* One aim per live work item. Keep the full-hull sweep separate and
 * watch both the sight line and the actual emitter paths. */
int level_metadata_live_panel_hit(int room, const int position[3], int source, int trial, int aim[3], unsigned char *observed)
{
	const int edge = trial >= GUIDEBOT_SWITCH_EDGE_FIRST;
	if (!edge && !xl_level_extensions_active())
		return -1;
	if (!observed || !position || !aim || !Player_ship || !ConsoleObject || (Game_mode & GM_MULTI) ||
	    room < 0 || room >= Num_segments || !secret_area_wall_index_valid(source) ||
	    trial < -1 || trial > GUIDEBOT_SWITCH_EDGE_LAST || Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	const int level = Players[Player_num].laser_level;
	const int id = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || id < 0 || id >= N_weapon_types)
		return 0;
	const wall *panel = &Walls[source];
	if (trial >= 0) {
		if (!secret_area_side_center(NULL, panel->segnum, panel->sidenum, aim))
			return 0;
		if (edge || (trial > 0 && trial <= 4)) {
			int corners[4];
			if (get_side_verts(corners, panel->segnum, panel->sidenum) != 4)
				return 0;
			const vms_vector center = { aim[0], aim[1], aim[2] };
			vms_vector point;
			if (edge) {
				const int index = trial - GUIDEBOT_SWITCH_EDGE_FIRST;
				vms_vector midpoint;
				vm_vec_avg(&midpoint, &Vertices[corners[index]], &Vertices[corners[(index + 1) % 4]]);
				vm_vec_avg(&point, &center, &midpoint);
			} else
				point = secret_area_panel_offset(corners, trial - 1, &center);
			aim[0] = point.x;
			aim[1] = point.y;
			aim[2] = point.z;
		}
	}
	const vms_vector from = { position[0], position[1], position[2] };
	vms_vector target = { aim[0], aim[1], aim[2] };
	if (!secret_area_live_switch_hit(room, position, source, aim, observed))
		return 0;
	if (!edge && trial > 4) {
		/* Keep sight of the opaque center. Offset the reticle laterally
		 * for one port, then require an actual hit from the new heading. */
		if (panel->segnum != room)
			return 0;
		object ship = *ConsoleObject;
		ship.segnum = room;
		ship.pos = from;
		vms_vector direction, offset;
		if (vm_vec_normalized_dir(&direction, &target, &from) <= ship.size)
			return 0;
		vm_vector_2_matrix(&ship.orient, &direction, NULL, NULL);
		vms_matrix inverse;
		vm_copy_transpose_matrix(&inverse, &ship.orient);
		const int gun = trial - 5;
		vms_vector point = Player_ship->gun_points[gun];
		xl_model_gun_point(&ship, gun, &point);
		point.z = 0;
		vm_vec_rotate(&offset, &point, &inverse);
		vm_vec_sub(&target, &target, &offset);
		aim[0] = target.x;
		aim[1] = target.y;
		aim[2] = target.z;
	}
	return level_metadata_panel_shot_from_pose(NULL, panel, id, room, &from, &target, &from, NULL, observed);
}

/* A center ray can pass a grate while both gun ports hit it. Keep the
 * verified stance and try one nearby aim point toward each edge. */
static int secret_area_adjust_panel_aim(void *user, int room, const int position[3], int wall_num, int aim[3])
{
	(void) user;
	// At most five positions, with one center ray, a sweep and two
	// rays per gun. Leave a completed plan intact near the limit.
	if (Level_metadata_analysis_fvi_count >= Level_metadata_analysis_fvi_limit ||
	    Level_metadata_analysis_fvi_limit - Level_metadata_analysis_fvi_count < 30 ||
	    !Player_ship || !ConsoleObject || Difficulty_level < 0 || Difficulty_level >= NDL ||
	    !secret_area_live_switch_hit(room, position, wall_num, aim, NULL))
		return 0;
	const int level = Players[Player_num].laser_level;
	const int id = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || id < 0 || id >= N_weapon_types)
		return 0;
	const wall *panel = &Walls[wall_num];
	const vms_vector from = { position[0], position[1], position[2] };
	const vms_vector initial = { aim[0], aim[1], aim[2] };
	if (level_metadata_panel_shot_from_pose(NULL, panel, id, room, &from, &initial, &from, NULL, NULL))
		return 0;
	int corners[4];
	if (get_side_verts(corners, panel->segnum, panel->sidenum) != 4)
		return 0;
	for (int edge = 0; edge < 4; ++edge) {
		const vms_vector point = secret_area_panel_offset(corners, edge, &initial);
		const int target[3] = { point.x, point.y, point.z };
		if (secret_area_live_switch_hit(room, position, wall_num, target, NULL) &&
		    level_metadata_panel_shot_from_pose(NULL, panel, id, room, &from, &point, &from, NULL, NULL)) {
			memcpy(aim, target, sizeof(target));
			return 1;
		}
	}
	return 0;
}

static int level_metadata_find_panel_stance(level_metadata_route_step *step, const wall *panel,
                                            int weapon, int room, const vms_vector *center,
                                            const vms_vector *target, const vms_vector *approach,
                                            secret_area_open_walls *opening)
{
	for (int side = -1; side < MAX_SIDES_PER_SEGMENT; ++side) {
		vms_vector pose = *center;
		if (side >= 0) {
			vms_vector face;
			compute_center_point_on_side(&face, &Segments[room], side);
			vm_vec_avg(&pose, center, &face);
		}
		if (level_metadata_panel_shot_from_pose(step, panel, weapon, room, &pose, target, approach, opening, NULL))
			return 1;
	}
	return 0;
}

/* A switch in a dead end can be visible to the planner through an
 * unlocked automatic door while the player still needs to open that door.
 * Check a real firing position with just that pair of doors open. */
/* An unlock switch may be behind its own transparent gate and a second,
 * ordinary door. Keep the gate solid for the hull and trace both shots
 * through its texture. Only the ordinary door may open between shots. */
static int level_metadata_screened_switch(level_metadata_route_step *step, unsigned char *observed, int *shutter)
{
	if (!Current_mission || !Buddy_allowed_to_talk || !ConsoleObject || !Player_ship ||
	    (Game_mode & GM_MULTI) || EMULATING_D1 || Difficulty_level < 0 || Difficulty_level >= NDL)
		return 0;
	const int barrier = guidebot_route_switch_gate(&Level_metadata_scan_view, step);
	if (barrier < 0 || Walls[barrier].state != WALL_DOOR_CLOSED)
		return 0;
	const wall *panel = &Walls[step->wall_num];
	const int gate = Walls[barrier].segnum, side = Walls[barrier].sidenum;
	if (!(WALL_IS_DOORWAY(&Segments[gate], side) & WID_RENDPAST_FLAG))
		return 0;
	const int inside = Segments[gate].children[side], chamber = panel->segnum;
	const int facing = secret_area_reverse_side(NULL, chamber, inside);
	const int back = secret_area_reverse_side(NULL, inside, chamber);
	int walls[] = { secret_area_wall_num(NULL, inside, facing), secret_area_wall_num(NULL, chamber, back) };
	for (int i = 0; i < 2; ++i) {
		if (walls[i] < 0 || walls[i] == barrier || walls[i] == step->wall_num) return 0;
		const wall *door = &Walls[walls[i]];
		if (door->segnum != (i ? chamber : inside) || door->sidenum != (i ? back : facing) ||
		    door->type != WALL_DOOR || door->keys != KEY_NONE || (door->flags & WALL_DOOR_LOCKED) ||
		    wall_trigger_index(door->trigger) >= 0)
			return 0;
	}
	if (observed) {
		observed[barrier] = observed[step->wall_num] = 1;
		observed[walls[0]] = observed[walls[1]] = 1;
		*shutter = walls[0];
	}
	if (Walls[walls[0]].state == WALL_DOOR_CLOSING || Walls[walls[1]].state == WALL_DOOR_CLOSING) {
		if (!observed) return 0;
		/* Hold the request while the doorway changes. The gate is
		 * only a reachability check, never a published firing pose. */
		step->seg = gate;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING;
		return 1;
	}
	const int closed = !(WALL_IS_DOORWAY(&Segments[inside], facing) & WID_FLY_FLAG);
	const int opening_now = closed && Walls[walls[0]].state == WALL_DOOR_OPENING;
	if (closed && !opening_now && Walls[walls[0]].state != WALL_DOOR_CLOSED)
		return 0;
	const int level = Players[Player_num].laser_level;
	const int id = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || level > MAX_SUPER_LASER_LEVEL || id < 0 || id >= N_weapon_types ||
	    Players[Player_num].energy < (1 + (closed && !opening_now)) * (int64_t) Weapon_info[id].energy_usage)
		return 0;
	secret_area_open_walls opening = { walls, 2 };
	vms_vector target;
	compute_center_point_on_side(&target, &Segments[chamber], panel->sidenum);
	/* A thin cell at the grate may not fit the player's hull. Check from
	 * the adjoining corridor, including the approach to the firing pose. */
	for (int n = 0; n < MAX_SIDES_PER_SEGMENT; ++n) {
		const int room = Segments[gate].children[n];
		if (room == inside || room == chamber || room < 0 || room >= Num_segments)
			continue;
		const int toward = secret_area_reverse_side(NULL, gate, room);
		if (toward < 0 || !route_planner_segment_physically_reachable_view(&Level_metadata_scan_view, room) ||
		    !level_metadata_player_can_approach_current(room))
			continue;
		vms_vector center, face, delta;
		compute_segment_center(&center, &Segments[room]);
		compute_center_point_on_side(&face, &Segments[room], toward);
		vm_vec_sub(&delta, &face, &center);
		for (int offset = 0; offset < 8; ++offset) {
			vms_vector pose;
			vm_vec_scale_add(&pose, &center, &delta, offset * (F1_0 / 8));
			level_metadata_route_step candidate = *step;
			if (!level_metadata_panel_shot_from_pose(&candidate, panel, id, room, &pose, &target,
			                                         &center, closed ? &opening : NULL, observed))
				continue;
			if (closed) {
				int aim[3];
				if (!level_metadata_door_shot_aim_from_position(room, candidate.activation_pos, walls[0], aim) ||
				    (!secret_area_emitter_through(room, candidate.activation_pos, walls[0], aim, observed, id, 0, NULL, NULL, 0, 1) &&
				     !secret_area_emitter_through(room, candidate.activation_pos, walls[0], aim, observed, id, 1, NULL, NULL, 0, 1)))
					continue;
				candidate.activation_kind = opening_now ? LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING : LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
				candidate.wall_num = walls[0];
				candidate.side = facing;
				memcpy(candidate.aim_pos, aim, sizeof(aim));
				memcpy(candidate.label_pos, aim, sizeof(aim));
				snprintf(candidate.label, sizeof(candidate.label), "%s", opening_now ? "Wait for the door behind the grate" : "Shoot the door through the grate");
			}
			*step = candidate;
			return 1;
		}
	}
	return 0;
}

int level_metadata_pair_laser(void)
{
	return available_grille_laser(2);
}

/* The exit planner also checks this shot. For a requested destination
 * the search must still prove access to the pose, watch both door
 * faces, and repeat the check before publishing the first action. */
int level_metadata_screened_pair(int gate, int source, int *door, int *room, int position[3], int aim[3], unsigned char *observed, int *laser)
{
	if (!observed || !door || !room || !position || !aim || !laser || xl_level_extensions_active() ||
	    !secret_area_wall_index_valid(gate) || !secret_area_wall_index_valid(source) ||
	    Walls[gate].keys != KEY_NONE || (Walls[gate].flags & WALL_BUDDY_PROOF) ||
	    !optional_switch_link(source, gate, TT_UNLOCK_DOOR))
		return 0;
	level_metadata_route_step step = { 0 };
	step.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER;
	step.wall_num = source;
	step.trigger_num = secret_area_wall_trigger(NULL, source);
	if (guidebot_route_switch_gate(&Level_metadata_scan_view, &step) != gate ||
	    !level_metadata_screened_switch(&step, observed, door))
		return 0;
	*room = step.seg;
	if (step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING)
		return GUIDEBOT_LINK_OPENING;
	const int closed = step.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	*laser = available_grille_laser(closed ? 2 : 1);
	if (*laser <= 0)
		return 0;
	memcpy(position, step.activation_pos, sizeof(step.activation_pos));
	memcpy(aim, step.aim_pos, sizeof(step.aim_pos));
	return closed ? GUIDEBOT_SHUTTER_CLOSED : GUIDEBOT_SHUTTER_OPEN;
}

static int level_metadata_panel_entrance_step(level_metadata_route_step *step)
{
	if (!Current_mission || !ConsoleObject || !Player_ship || EMULATING_D1 || (Game_mode & GM_MULTI) ||
	    (!Buddy_allowed_to_talk && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER) ||
	    step->kind != LEVEL_METADATA_ROUTE_TRIGGER || step->requires_vulcan || step->requires_guided_missile || step->requires_phoenix ||
	    (step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	     step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER) ||
	    !secret_area_wall_is_shootable_trigger(NULL, step->wall_num))
		return 0;
	/* A closed door beside the switch does not block a shot from a
	 * different room. Keep the issued stance when the hull and ray fit. */
	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    step->activation_pos_valid && step->seg >= 0 && step->seg < Num_segments &&
	    level_metadata_player_can_approach_current(step->seg) &&
	    secret_area_wall_shootable_from_live_pose(NULL, step->seg, step->activation_pos, step->wall_num))
		return 0;
	const wall *panel = &Walls[step->wall_num];
	const int chamber = panel->segnum;
	if (wall_trigger_index(panel->trigger) != step->trigger_num || ConsoleObject->segnum == chamber)
		return 0;
	int side = -1;
	for (int n = 0; n < MAX_SIDES_PER_SEGMENT; ++n) {
		if (Segments[chamber].children[n] < 0) continue;
		if (side >= 0) return 0;
		side = n;
	}
	if (side < 0 || side == panel->sidenum) return 0;
	const int outer = Segments[chamber].children[side];
	if (outer < 0 || outer >= Num_segments) return 0;
	const int reverse = find_connect_side(&Segments[chamber], &Segments[outer]);
	if (reverse < 0) return 0;
	const int walls[] = { Segments[chamber].sides[side].wall_num, Segments[outer].sides[reverse].wall_num };
	int triggered = 0;
	for (int k = 0; k < 2; ++k) {
		if (!secret_area_wall_index_valid(walls[k])) return 0;
		const wall *door = &Walls[walls[k]];
		if (door->type != WALL_DOOR || door->keys != KEY_NONE ||
		    wall_trigger_index(door->trigger) >= 0) return 0;
		if (door->flags & WALL_DOOR_LOCKED) {
			if ((door->flags & WALL_DOOR_AUTO) ||
			    (door->state != WALL_DOOR_OPENING && door->state != WALL_DOOR_OPEN))
				return 0;
			triggered = 1;
		}
	}
	if (Difficulty_level < 0 || Difficulty_level >= NDL) return 0;
	const int level = Players[Player_num].laser_level;
	const int id = level <= MAX_LASER_LEVEL ? LASER_ID_L1 + level : SUPER_LASER_ID + level - MAX_LASER_LEVEL - 1;
	if (level < 0 || level > MAX_SUPER_LASER_LEVEL || id < 0 || id >= N_weapon_types ||
	    Players[Player_num].energy < Weapon_info[id].energy_usage)
		return 0;
	vms_vector center, target;
	compute_segment_center(&center, &Segments[outer]);
	compute_center_point_on_side(&target, &Segments[chamber], panel->sidenum);
	const int closed = !(WALL_IS_DOORWAY(&Segments[outer], reverse) & WID_FLY_FLAG);
	secret_area_open_walls opening = { walls, 2 };
	level_metadata_route_step candidate = *step;
	/* Once the entrance is open, the pilot may already have a clear shot
	 * from a nearer room. Verify the hull and the physical gun port there. */
	const int current = ConsoleObject->segnum;
	if (!closed && current >= 0 && current < Num_segments) {
		vms_vector origin;
		compute_segment_center(&origin, &Segments[current]);
		const int64_t range = (int64_t) Weapon_info[id].speed[Difficulty_level] * Weapon_info[id].lifetime / F1_0;
		if (vm_vec_dist_quick(&origin, &target) < range + i2f(64) &&
		    level_metadata_find_panel_stance(&candidate, panel, id, current, &origin, &target, &ConsoleObject->pos, NULL)) {
			*step = candidate;
			return 1;
		}
	}
	int confirmed = level_metadata_find_panel_stance(
	    &candidate, panel, id, outer, &center, &target, &center, closed ? &opening : NULL);
	if (!confirmed && triggered && !closed &&
	    level_metadata_player_can_approach_current(chamber)) {
		vms_vector inside;
		compute_segment_center(&inside, &Segments[chamber]);
		confirmed = level_metadata_panel_shot_from_pose(&candidate, panel, id,
		                                                chamber, &inside, &target, &inside, NULL, NULL);
	}
	if (!confirmed) return 0;
	if (!level_metadata_player_can_approach_current(outer)) return 0;
	if (closed) {
		int aim[3];
		if (!level_metadata_door_shot_aim_from_position(outer, candidate.activation_pos, walls[1], aim))
			return 0;
		candidate.activation_kind = triggered ? LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING : LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
		candidate.wall_num = walls[1];
		candidate.side = reverse;
		memcpy(candidate.aim_pos, aim, sizeof(aim));
		memcpy(candidate.label_pos, aim, sizeof(aim));
		snprintf(candidate.label, sizeof(candidate.label), triggered ? "Wait for the door, then shoot switch %d" : "Open the marked door to reach switch %d", step->trigger_num);
	}
	*step = candidate;
	return 1;
}

static int level_metadata_closed_trigger_door_shot(
    level_metadata_route_step *step, int *target_segment)
{
	const int wall = step->wall_num, room = step->seg, side = step->side;
	if (step->kind != LEVEL_METADATA_ROUTE_TRIGGER ||
	    (step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER &&
	     step->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER) ||
	    !secret_area_wall_index_valid(wall) || room < 0 || room >= Num_segments ||
	    side < 0 || side >= MAX_SIDES_PER_SEGMENT || Walls[wall].segnum != room ||
	    Walls[wall].sidenum != side || Walls[wall].type != WALL_DOOR ||
	    Walls[wall].state != WALL_DOOR_CLOSED || Walls[wall].keys != KEY_NONE ||
	    (Walls[wall].flags & WALL_DOOR_LOCKED) ||
	    wall_trigger_index(Walls[wall].trigger) != step->trigger_num)
		return 0;

	object probe = { 0 };
	vms_vector surface, direction, end;
	probe.segnum = room;
	probe.size = secret_area_player_radius();
	compute_segment_center(&probe.pos, &Segments[room]);
	compute_center_point_on_side(&surface, &Segments[room], side);
	vm_vec_sub(&direction, &surface, &probe.pos);
	if (vm_vec_normalize_quick(&direction) && !route_object_intersects_blocking_wall(&probe)) {
		fvi_query touch = { 0 };
		fvi_info hit = { 0 };
		vm_vec_scale_add(&end, &surface, &direction, probe.size);
		touch.p0 = &probe.pos;
		touch.p1 = &end;
		touch.startseg = room;
		touch.rad = probe.size;
		touch.thisobjnum = Players[Player_num].objnum;
		if (find_vector_intersection(&touch, &hit) == HIT_WALL &&
		    hit.hit_side_seg == room && hit.hit_side == side)
			return 0;
	}

	const int previous = Level_metadata_game_context.start_objnum;
	const int player = Players[Player_num].objnum;
	const level_metadata_scan_view *view = level_metadata_refresh_scan_view(player);
	int selected = 0;
	for (int adjacent = 0; view && adjacent < MAX_SIDES_PER_SEGMENT; ++adjacent) {
		const int source = Segments[room].children[adjacent];
		if (adjacent == side || source < 0 || source >= Num_segments ||
		    !(WALL_IS_DOORWAY(&Segments[room], adjacent) & WID_FLY_FLAG))
			continue;
		vms_vector position;
		int from[3], aim[3];
		compute_segment_center(&position, &Segments[source]);
		from[0] = position.x;
		from[1] = position.y;
		from[2] = position.z;
		if (!level_metadata_door_shot_aim_from_position(source, from, wall, aim))
			continue;
		vms_vector point = { aim[0], aim[1], aim[2] };
		vm_vec_sub(&direction, &point, &position);
		if (!vm_vec_normalize_quick(&direction))
			continue;
		vm_vec_scale_add(&end, &point, &direction, F1_0);
		fvi_query ray = { 0 };
		fvi_info hit = { 0 };
		ray.p0 = &position;
		ray.p1 = &end;
		ray.startseg = source;
		ray.rad = level_metadata_get_weapon_projectile_radius(LASER_ID);
		ray.thisobjnum = player;
		ray.flags = FQ_TRANSPOINT | FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
		if (find_vector_intersection(&ray, &hit) != HIT_WALL ||
		    hit.hit_side_seg != room || hit.hit_side != side ||
		    !route_planner_segment_physically_reachable_view(view, source))
			continue;
		step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
		step->seg = source;
		step->path_terminal_segment = source;
		step->activation_pos_valid = step->aim_pos_valid = 1;
		memcpy(step->activation_pos, from, sizeof(from));
		memcpy(step->aim_pos, aim, sizeof(aim));
		snprintf(step->label, sizeof(step->label), "Shoot door before crossing");
		if (target_segment)
			*target_segment = source;
		selected = 1;
		break;
	}
	if (previous != player)
		level_metadata_refresh_scan_view(previous);
	return selected;
}
#endif

/* The escort's live transport continuation is already fully certified.
 * Keep its public firing pose and guidance on that same step. */
static int Companion_transport_actor = -1, Companion_transport_index;
static unsigned long long Companion_transport_level;
static level_metadata_route_step Companion_transport_step;

void level_metadata_set_companion_transport_step(int actor, const level_metadata_route_step *step, int index)
{
	Companion_transport_actor = step ? actor : -1;
	if (step) {
		Companion_transport_level = Secret_area_level_identity;
		Companion_transport_index = index;
		Companion_transport_step = *step;
	}
}

#ifdef DXX_BUILD_DESCENT_II
/* The player can sometimes damage a sealed reactor by striking a grate with a missile.
 * Only offer a pickup if its own weapon can damage this reactor from a ship-sized stance. */
static fix level_metadata_wall_blast(const object *ship, const object *core, int slot, const vms_vector *aim, int roll, int budgeted)
{
	const int weapon = Secondary_weapon_to_weapon_info[slot];
	const weapon_info *info = &Weapon_info[weapon];
	const fix radius = info->damage_radius, strength = info->strength[Difficulty_level];
	vms_vector direction;
	const fix distance = vm_vec_normalized_dir(&direction, aim, &ship->pos);
	if (!distance || radius <= 0 || strength <= 0 ||
	    (int64_t) distance > (int64_t) info->speed[Difficulty_level] * info->lifetime / F1_0)
		return 0;
	vms_matrix orient, inverse;
	vm_vector_2_matrix(&orient, &direction, NULL, NULL);
	for (int i = 0; i < roll; ++i) {
		const vms_vector right = orient.rvec;
		orient.rvec = orient.uvec;
		orient.uvec = right;
		vm_vec_negate(&orient.uvec);
	}
	vm_copy_transpose_matrix(&inverse, &orient);
	const int first = Secondary_weapon_to_gun_num[slot];
	fix least = strength;
	for (int gun = first; gun <= first + (first == 4); ++gun) {
		vms_vector offset, muzzle, end;
		vm_vec_rotate(&offset, &Player_ship->gun_points[gun], &inverse);
		vm_vec_add(&muzzle, &ship->pos, &offset);
		fvi_query ray = { 0 };
		fvi_info hit = { 0 };
		ray.p0 = (vms_vector *) &ship->pos;
		ray.p1 = &muzzle;
		ray.startseg = ship->segnum;
		ray.thisobjnum = Players[Player_num].objnum;
		if ((budgeted && !level_metadata_analysis_consume_fvi()) ||
		    find_vector_intersection(&ray, &hit) != HIT_NONE || hit.hit_seg < 0)
			return 0;
		vm_vec_scale_add(&end, &muzzle, &direction, distance + core->size);
		ray.p0 = &muzzle;
		ray.p1 = &end;
		ray.startseg = hit.hit_seg;
		ray.rad = level_metadata_get_weapon_projectile_radius(weapon);
		ray.flags = FQ_TRANSPOINT;
		if ((budgeted && !level_metadata_analysis_consume_fvi()) ||
		    find_vector_intersection(&ray, &hit) != HIT_WALL || hit.hit_seg < 0)
			return 0;
		vms_vector center;
		vm_vec_scale_add(&center, &hit.hit_pnt, &direction, -F1_0 / 8);
		const fix dist = vm_vec_dist_quick(&center, &core->pos);
		if (dist >= radius || vm_vec_dist_quick(&center, &ship->pos) <= radius)
			return 0;
		ray.p0 = &center;
		ray.p1 = (vms_vector *) &core->pos;
		ray.startseg = find_point_seg(&center, hit.hit_seg);
		ray.rad = 0x10;
		ray.flags = FQ_TRANSWALL;
		if (ray.startseg < 0 || (budgeted && !level_metadata_analysis_consume_fvi()) ||
		    find_vector_intersection(&ray, &hit) != HIT_NONE)
			return 0;
		const fix damage = strength - fixmuldiv(dist, strength, radius);
		if (damage < least)
			least = damage;
	}
	return least;
}

/* A stock proximity bomb stays at the rear emitter. Check the player's
 * full hull, the emitter, and the same transparent-wall blast ray as the
 * native explosion. Face away from the reactor so the player can withdraw. */
static fix level_metadata_reactor_drop(int room, const object *core, vms_vector *stance, vms_vector *aim, int budgeted)
{
	const weapon_info *info = &Weapon_info[PROXIMITY_ID];
	const fix radius = info->damage_radius, strength = info->strength[Difficulty_level];
	if (!Player_ship || radius <= 0 || strength <= 0 || info->speed[Difficulty_level] != 0)
		return 0;
	object ship = *ConsoleObject;
	ship.segnum = room;
	vms_vector center;
	compute_segment_center(&center, &Segments[room]);
	fix best = 0;
	for (int face = 0; face < MAX_SIDES_PER_SEGMENT; ++face) {
		vms_vector edge, offset;
		compute_center_point_on_side(&edge, &Segments[room], face);
		vm_vec_sub(&offset, &edge, &center);
		if (vm_vec_dist_quick(&edge, &core->pos) > radius + i2f(16) &&
		    vm_vec_dist_quick(&center, &core->pos) > radius + i2f(16))
			continue;
		for (int fraction = 0; fraction < 20; ++fraction) {
			vm_vec_scale_add(&ship.pos, &center, &offset, fraction * F1_0 / 20);
			if (find_point_seg(&ship.pos, room) != room || route_object_intersects_blocking_wall(&ship))
				continue;
			vms_vector forward, back, drop;
			if (!vm_vec_normalized_dir(&forward, &ship.pos, &core->pos))
				continue;
			vms_matrix orientation, inverse;
			vm_vector_2_matrix(&orientation, &forward, NULL, NULL);
			vm_copy_transpose_matrix(&inverse, &orientation);
			vm_vec_rotate(&back, &Player_ship->gun_points[Secondary_weapon_to_gun_num[PROXIMITY_INDEX]], &inverse);
			vm_vec_add(&drop, &ship.pos, &back);
			const fix distance = vm_vec_dist_quick(&drop, &core->pos) + i2f(3);
			if (distance >= radius)
				continue;
			fvi_query ray = { 0 };
			fvi_info hit = { 0 };
			ray.p0 = &ship.pos;
			ray.p1 = &drop;
			ray.startseg = room;
			ray.thisobjnum = Players[Player_num].objnum;
			ray.rad = 0x10;
			if ((budgeted && !level_metadata_analysis_consume_fvi()) ||
			    find_vector_intersection(&ray, &hit) != HIT_NONE || hit.hit_seg < 0)
				continue;
			ray.p0 = &drop;
			ray.p1 = (vms_vector *) &core->pos;
			ray.startseg = hit.hit_seg;
			ray.flags = FQ_TRANSWALL;
			if ((budgeted && !level_metadata_analysis_consume_fvi()) ||
			    find_vector_intersection(&ray, &hit) != HIT_NONE)
				continue;
			const fix damage = strength - fixmuldiv(distance, strength, radius);
			if (!stance)
				return damage;
			if (damage > best) {
				best = damage;
				*stance = ship.pos;
				vm_vec_scale_add(aim, stance, &forward, i2f(80));
			}
		}
	}
	return best;
}

static fix level_metadata_reactor_missile_damage(int room, const object *core, int slot, vms_vector *stance, vms_vector *target_aim, int budgeted)
{
	if (slot == PROXIMITY_INDEX)
		return level_metadata_reactor_drop(room, core, stance, target_aim, budgeted);
	object ship = *ConsoleObject;
	vms_vector center;
	compute_segment_center(&center, &Segments[room]);
	ship.segnum = room;
	const int weapon = Secondary_weapon_to_weapon_info[slot];
	const fix radius = Weapon_info[weapon].damage_radius;
	if (vm_vec_dist_quick(&center, &core->pos) > radius + i2f(96))
		return 0;
	fix best = 0;
	for (int face = -1; face < MAX_SIDES_PER_SEGMENT; ++face) {
		ship.pos = center;
		if (face >= 0) {
			vms_vector target, delta;
			compute_center_point_on_side(&target, &Segments[room], face);
			vm_vec_sub(&delta, &target, &center);
			vm_vec_scale_add2(&ship.pos, &delta, F1_0 / 5);
		}
		if (find_point_seg(&ship.pos, room) != room || route_object_intersects_blocking_wall(&ship))
			continue;
		for (int axis = -1; axis < 6; ++axis) {
			vms_vector aim = core->pos;
			const fix off = (axis & 1) ? -core->size / 2 : core->size / 2;
			if (axis >= 0 && axis < 2) aim.x += off;
			if (axis >= 2 && axis < 4) aim.y += off;
			if (axis >= 4) aim.z += off;
			const fix damage = level_metadata_wall_blast(&ship, core, slot, &aim, 0, budgeted);
			if (damage <= best)
				continue;
			if (!stance)
				return damage;
			best = damage;
			*stance = ship.pos;
			*target_aim = aim;
		}
	}
	return best;
}

static int level_metadata_native_reactor_pack(void *user, int index, level_metadata_reactor_pack *pack)
{
	(void) user;
	if (!pack || !Current_mission || EMULATING_D1 || !ConsoleObject || !Player_ship ||
	    (Game_mode & GM_MULTI) || index < 0 || index > Highest_object_index)
		return 0;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return 0;
#endif
	const object *item = &Objects[index];
	if (item->type != OBJ_POWERUP || item->flags & OF_SHOULD_BE_DEAD)
		return 0;
	/* These slots start empty on a new stock ship. A live plan with
	 * previously acquired ammunition is handled by the inventory planner. */
	const int slots[] = { SMISSILE1_INDEX, GUIDED_INDEX, SMISSILE4_INDEX, PROXIMITY_INDEX };
	for (unsigned i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i) {
		const int slot = slots[i], single = Secondary_weapon_to_powerup[slot];
		const int proximity = slot == PROXIMITY_INDEX;
		if (item->id != single && (proximity || item->id != single + 1))
			continue;
		if (Players[Player_num].secondary_ammo[slot])
			return 0;
		pack->slot = slot;
		pack->rounds = proximity || item->id != single ? 4 : 1;
		pack->capacity = Secondary_ammo_max[slot];
		pack->blast_radius = proximity ? Weapon_info[PROXIMITY_ID].damage_radius : 0;
		pack->name = secret_area_powerup_name(NULL, single);
		return pack->name && pack->rounds <= pack->capacity;
	}
	return 0;
}

static int level_metadata_native_reactor_shot(void *user, int owner, int room, int slot, level_metadata_reactor_shot *shot)
{
	(void) user;
	if (!shot || !ConsoleObject || !Player_ship || owner < 0 || owner > Highest_object_index ||
	    Objects[owner].type != OBJ_CNTRLCEN || Objects[owner].shields < 0 ||
	    room < 0 || room >= Num_segments || slot < 0 || slot >= MAX_SECONDARY_WEAPONS)
		return 0;
	const object *core = &Objects[owner];
	vms_vector stance, aim;
	fix damage = level_metadata_reactor_missile_damage(room, core, slot, &stance, &aim, 1);
	if (damage <= 0)
		return 0;
	if (slot != PROXIMITY_INDEX) {
		object ship = *ConsoleObject;
		ship.segnum = room;
		ship.pos = stance;
		for (int roll = 1; roll < 4 && damage > 0; ++roll) {
			const fix other = level_metadata_wall_blast(&ship, core, slot, &aim, roll, 1);
			if (damage > other)
				damage = other;
		}
	}
	if (damage <= 0)
		return 0;
	shot->damage = damage;
	shot->core_shields = core->shields;
	shot->stance[0] = stance.x;
	shot->stance[1] = stance.y;
	shot->stance[2] = stance.z;
	shot->aim[0] = aim.x;
	shot->aim[1] = aim.y;
	shot->aim[2] = aim.z;
	return 1;
}

static int level_metadata_reactor_supply(const level_metadata_scan_view *view, level_metadata_route_step *step)
{
	static double physical[SECRET_AREA_MAX_SEGMENTS], manual[SECRET_AREA_MAX_SEGMENTS];
	const int owner = route_planner_reactor_supply_access(view, physical, manual, SECRET_AREA_MAX_SEGMENTS, -1);
	if (owner < 0 || owner > Highest_object_index || Objects[owner].type != OBJ_CNTRLCEN || Objects[owner].shields < 0)
		return 0;
	const object *core = &Objects[owner];
	const int slots[] = { CONCUSSION_INDEX, SMISSILE1_INDEX, GUIDED_INDEX, SMISSILE4_INDEX, PROXIMITY_INDEX };
	const player *pilot = &Players[Player_num];
	int best = -1, best_physical = 0;
	double distance = 0;
	int64_t carried = 0;
	for (unsigned i = 0; i < sizeof(slots) / sizeof(slots[0]); ++i) {
		const int slot = slots[i], single = Secondary_weapon_to_powerup[slot];
		int closest = -1, firing_room = -1, searched_return = 0;
		double closest_cost = 0;
		const int cap = Secondary_ammo_max[slot] * (pilot->flags & PLAYER_FLAGS_AMMO_RACK ? 2 : 1);
		for (int j = 0; j <= Highest_object_index && pilot->secondary_ammo[slot] < cap; ++j) {
			const object *item = &Objects[j];
			if (item->type != OBJ_POWERUP || item->flags & OF_SHOULD_BE_DEAD ||
			    (item->id != single && (slot == PROXIMITY_INDEX || item->id != single + 1)) || item->segnum < 0 ||
			    item->segnum >= Num_segments || manual[item->segnum] < 0 ||
			    cap - pilot->secondary_ammo[slot] < (slot != PROXIMITY_INDEX && item->id == single ? 1 : 4))
				continue;
			const int direct = physical[item->segnum] >= 0;
			const int previous = closest < 0 ? -1 : Objects[closest].segnum;
			double trip = direct ? physical[item->segnum] : manual[item->segnum];
			/* A last full pack ends this supply trip. Include the return to a
			 * usable firing room before sending the player past other live packs. */
			const int space = cap - pilot->secondary_ammo[slot];
			if (direct && (slot == PROXIMITY_INDEX || item->id == single + 1) && space >= 4 && space < 8) {
				if (!searched_return) {
					for (int room = 0; room < Num_segments; ++room)
						if (physical[room] >= 0 && level_metadata_reactor_missile_damage(room, core, slot, NULL, NULL, 0)) {
							firing_room = room;
							break;
						}
					searched_return = 1;
				}
				if (firing_room >= 0) {
					const double back = route_planner_missile_return_distance(view, j, firing_room);
					if (back < 0)
						continue;
					trip += back;
				}
			}
			if (previous < 0 || direct > (physical[previous] >= 0) ||
			    (direct == (physical[previous] >= 0) && trip < closest_cost)) {
				closest = j;
				closest_cost = trip;
			}
		}
		if (closest < 0 && !pilot->secondary_ammo[slot])
			continue;
		fix damage = 0;
		for (int room = 0; room < Num_segments && !damage; ++room)
			if (manual[room] >= 0)
				damage = level_metadata_reactor_missile_damage(room, core, slot, NULL, NULL, 0);
		carried += (int64_t) damage * pilot->secondary_ammo[slot];
		if (!damage || closest < 0)
			continue;
		const int direct = physical[Objects[closest].segnum] >= 0;
		if (best < 0 || direct > best_physical ||
		    (direct == best_physical && closest_cost < distance)) {
			best_physical = direct;
			best = closest;
			distance = closest_cost;
		}
	}
	{
		int chosen_slot = -1, chosen_room = -1;
		vms_vector stance, aim;
		/* While standing at a firing position, keep the marker on the reactor until
		 * those missiles are spent. Away from the reactor, first fill the useful packs. */
		for (unsigned i = 0; i < sizeof(slots) / sizeof(slots[0]) && chosen_slot < 0; ++i) {
			const int slot = slots[i];
			if (!pilot->secondary_ammo[slot])
				continue;
			fix best_damage = 0;
			for (int room = 0; room < Num_segments; ++room) {
				if (physical[room] < 0 || (best >= 0 && carried < core->shields && room != ConsoleObject->segnum))
					continue;
				vms_vector candidate, target;
				const fix damage = level_metadata_reactor_missile_damage(room, core, slot, &candidate, &target, 0);
				if (damage <= best_damage)
					continue;
				best_damage = damage;
				chosen_room = room;
				chosen_slot = slot;
				stance = candidate;
				aim = target;
			}
		}
		if (chosen_slot >= 0) {
			memset(step, 0, sizeof(*step));
			step->kind = LEVEL_METADATA_ROUTE_REACTOR;
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_FIRE_REACTOR_MISSILE;
			step->key_carrier_objnum = owner;
			step->side = step->wall_num = step->trigger_num = step->key_index = -1;
			step->seg = core->segnum;
			step->path_terminal_segment = chosen_room;
			step->activation_pos_valid = step->aim_pos_valid = 1;
			step->activation_pos[0] = stance.x;
			step->activation_pos[1] = stance.y;
			step->activation_pos[2] = stance.z;
			step->aim_pos[0] = aim.x;
			step->aim_pos[1] = aim.y;
			step->aim_pos[2] = aim.z;
			if (chosen_slot == PROXIMITY_INDEX)
				snprintf(step->label, sizeof(step->label), "Drop a proximity bomb at the grate and withdraw");
			else
				snprintf(step->label, sizeof(step->label), "Fire %s at the reactor grate",
				         secret_area_powerup_name(NULL, Secondary_weapon_to_powerup[chosen_slot]));
			return 1;
		}
	}
	if (best < 0 || carried >= core->shields)
		return 0;
	const object *item = &Objects[best];
	memset(step, 0, sizeof(*step));
	if (!best_physical) {
		const int wall = route_planner_reactor_supply_access(view, physical, manual, SECRET_AREA_MAX_SEGMENTS, item->segnum);
		if (wall < 0 || wall >= Num_walls)
			return 0;
		const int room = Walls[wall].segnum, side = Walls[wall].sidenum;
		if (room < 0 || room >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
		    physical[room] < 0 || Segments[room].sides[side].wall_num != wall ||
		    Walls[wall].type != WALL_DOOR || Walls[wall].state != WALL_DOOR_CLOSED ||
		    Walls[wall].keys != KEY_NONE || (Walls[wall].flags & WALL_DOOR_LOCKED))
			return 0;
		step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
		step->key_carrier_objnum = step->key_index = step->trigger_num = -1;
		step->seg = step->path_terminal_segment = room;
		step->side = side;
		step->wall_num = wall;
		step->opened_link_count = 1;
		step->opened_link_seg[0] = room;
		step->opened_link_side[0] = side;
		step->opened_link_wall[0] = wall;
		vms_vector face;
		compute_center_point_on_side(&face, &Segments[room], side);
		step->aim_pos_valid = 1;
		step->aim_pos[0] = face.x;
		step->aim_pos[1] = face.y;
		step->aim_pos[2] = face.z;
		snprintf(step->label, sizeof(step->label), "Open door to %s", secret_area_powerup_name(NULL, item->id));
		return 1;
	}
	step->kind = LEVEL_METADATA_ROUTE_POWERUP;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
	step->key_carrier_objnum = best;
	step->side = step->wall_num = step->trigger_num = step->key_index = -1;
	step->path_terminal_segment = step->seg = item->segnum;
	step->activation_pos_valid = step->aim_pos_valid = 1;
	step->activation_pos[0] = item->pos.x;
	step->activation_pos[1] = item->pos.y;
	step->activation_pos[2] = item->pos.z;
	memcpy(step->aim_pos, step->activation_pos, sizeof(step->aim_pos));
	snprintf(step->label, sizeof(step->label), "Collect %s", secret_area_powerup_name(NULL, item->id));
	return 1;
}

static int level_metadata_reactor_supply_current(int start_objnum, level_metadata_route_step *step)
{
	static int cached, found, room, difficulty;
	static ushort ammo[MAX_SECONDARY_WEAPONS];
	static unsigned long long level;
	static route_snapshot_summary world;
	static level_metadata_route_step pickup;
	const player *pilot = &Players[Player_num];
	if (!Player_ship || !ConsoleObject || !Current_mission || EMULATING_D1 ||
	    (Game_mode & GM_MULTI) || Control_center_destroyed || !Level_metadata_live_snapshot_valid)
		return 0;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return 0;
#endif
	const route_snapshot_summary *now = &Level_metadata_live_snapshot;
	if (!cached || level != Secret_area_level_identity || room != ConsoleObject->segnum ||
	    difficulty != Difficulty_level || memcmp(ammo, pilot->secondary_ammo, sizeof(ammo)) ||
	    world.navigation_hash != now->navigation_hash || world.trigger_hash != now->trigger_hash ||
	    world.progression_hash != now->progression_hash || world.object_hash != now->object_hash ||
	    (found && pickup.kind == LEVEL_METADATA_ROUTE_POWERUP && (Objects[pickup.key_carrier_objnum].type != OBJ_POWERUP || Objects[pickup.key_carrier_objnum].flags & OF_SHOULD_BE_DEAD))) {
		const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot->objnum);
		found = view && level_metadata_reactor_supply(view, &pickup);
		if (start_objnum != pilot->objnum)
			level_metadata_refresh_scan_view(start_objnum);
		level = Secret_area_level_identity;
		difficulty = Difficulty_level;
		room = ConsoleObject->segnum;
		memcpy(ammo, pilot->secondary_ammo, sizeof(ammo));
		world = *now;
		cached = 1;
	}
	if (found)
		*step = pickup;
	return found;
}
#endif

#ifdef DXX_BUILD_DESCENT_II
static int level_metadata_countdown_exit_current(int start_objnum, level_metadata_route_step *step)
{
	static int cached, room, found;
	static unsigned long long level;
	static route_snapshot_summary world;
	static level_metadata_route_step escape;
	if (!Control_center_destroyed || Countdown_timer <= 0 || !ConsoleObject || !Current_mission ||
	    EMULATING_D1 || (Game_mode & GM_MULTI) || !Level_metadata_live_snapshot_valid)
		return 0;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return 0;
#endif
	const route_snapshot_summary *now = &Level_metadata_live_snapshot;
	if (!cached || level != Secret_area_level_identity || room != ConsoleObject->segnum ||
	    world.navigation_hash != now->navigation_hash || world.trigger_hash != now->trigger_hash ||
	    world.progression_hash != now->progression_hash || world.topology_hash != now->topology_hash ||
	    (found && escape.kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
	     Walls[escape.wall_num].state != WALL_DOOR_CLOSED)) {
		const int pilot = Players[Player_num].objnum;
		const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
		found = view && route_planner_countdown_exit(view, &escape);
		if (start_objnum != pilot)
			level_metadata_refresh_scan_view(start_objnum);
		world = *now;
		level = Secret_area_level_identity;
		room = ConsoleObject->segnum;
		cached = 1;
	}
	if (found)
		*step = escape;
	return found;
}
#endif

#ifdef DXX_BUILD_DESCENT_II
static int level_metadata_phoenix_exit_continuation(int start_objnum, level_metadata_route_step *step)
{
	static int cached, found, room, key_mask, equipped, powered;
	static route_snapshot_summary world;
	static level_metadata_route_step crossing;
	const int pilot = Players[Player_num].objnum;
	if (!Level_metadata_live_snapshot_valid || !ConsoleObject || !Current_mission || EMULATING_D1 ||
	    (Game_mode & GM_MULTI))
		return 0;
#ifdef DXX_XL_RUNTIME
	if (xl_level_extensions_active())
		return 0;
#endif
	const route_snapshot_summary *now = &Level_metadata_live_snapshot;
	const int owns_gun = !!(Players[Player_num].primary_weapon_flags & HAS_FLAG(PHOENIX_INDEX));
	const int gun = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	const int has_energy = gun < N_weapon_types && Players[Player_num].energy >= Weapon_info[gun].energy_usage;
	if (!cached || equipped != owns_gun || powered != has_energy || room != ConsoleObject->segnum || key_mask != now->key_mask ||
	    world.topology_hash != now->topology_hash || world.navigation_hash != now->navigation_hash ||
	    world.trigger_hash != now->trigger_hash || world.progression_hash != now->progression_hash ||
	    world.object_hash != now->object_hash) {
		const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
		found = view && route_planner_phoenix_exit_continuation(view, &crossing);
		if (start_objnum != pilot)
			level_metadata_refresh_scan_view(start_objnum);
		room = ConsoleObject->segnum;
		key_mask = now->key_mask;
		world = *now;
		cached = 1;
		equipped = owns_gun;
		powered = has_energy;
	}
	if (found)
		*step = crossing;
	return found;
}

static int level_metadata_phoenix_key_continuation(int start_objnum, level_metadata_route_step *step)
{
	static int cached, found, room, key_mask, equipped, powered;
	static route_snapshot_summary world;
	static level_metadata_route_step crossing;
	const int pilot = Players[Player_num].objnum;
	if (!Level_metadata_live_snapshot_valid || !ConsoleObject || !Players[Player_num].flags ||
	    !(Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD)))
		return 0;
	const route_snapshot_summary *now = &Level_metadata_live_snapshot;
	const int owns_gun = !!(Players[Player_num].primary_weapon_flags & HAS_FLAG(PHOENIX_INDEX));
	const int gun = Primary_weapon_to_weapon_info[PHOENIX_INDEX];
	const int has_energy = gun < N_weapon_types && Players[Player_num].energy >= Weapon_info[gun].energy_usage;
	if (!cached || equipped != owns_gun || powered != has_energy || room != ConsoleObject->segnum || key_mask != now->key_mask ||
	    world.topology_hash != now->topology_hash || world.navigation_hash != now->navigation_hash ||
	    world.trigger_hash != now->trigger_hash || world.progression_hash != now->progression_hash ||
	    world.object_hash != now->object_hash) {
		const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
		found = view && route_planner_phoenix_key_continuation(view, &crossing);
		if (start_objnum != pilot)
			level_metadata_refresh_scan_view(start_objnum);
		room = ConsoleObject->segnum;
		key_mask = now->key_mask;
		world = *now;
		cached = 1;
		equipped = owns_gun;
		powered = has_energy;
	}
	if (found)
		*step = crossing;
	return found;
}

static int level_metadata_paid_reactor_continuation(int start_objnum, level_metadata_route_step *step, int exit_segment, int exit_side)
{
	static int cached, found, room, key_mask, previous_exit, previous_side;
	static route_snapshot_summary world;
	static level_metadata_route_step crossing;
	const int pilot = Players[Player_num].objnum;
	if (!Level_metadata_live_snapshot_valid || !ConsoleObject || !Players[Player_num].flags ||
	    (Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD)) != (KEY_BLUE | KEY_RED | KEY_GOLD))
		return 0;
	const route_snapshot_summary *now = &Level_metadata_live_snapshot;
	if (!cached || previous_exit != exit_segment || previous_side != exit_side || room != ConsoleObject->segnum || key_mask != now->key_mask ||
	    world.topology_hash != now->topology_hash || world.navigation_hash != now->navigation_hash ||
	    world.trigger_hash != now->trigger_hash || world.progression_hash != now->progression_hash ||
	    world.object_hash != now->object_hash) {
		const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
		found = view && route_planner_paid_reactor_continuation(view, &crossing, exit_segment, exit_side);
		if (start_objnum != pilot)
			level_metadata_refresh_scan_view(start_objnum);
		room = ConsoleObject->segnum;
		key_mask = now->key_mask;
		previous_exit = exit_segment;
		previous_side = exit_side;
		world = *now;
		cached = 1;
	}
	if (found)
		*step = crossing;
	return found;
}
#endif

int level_metadata_get_exit_route_step_current(
    int start_objnum, level_metadata_route_step *step, int *step_index, int *target_segment)
{
	return level_metadata_get_exit_route_step_current_with_detour(
	    start_objnum, step, step_index, target_segment, NULL);
}

int level_metadata_get_exit_route_step_current_with_detour(
    int start_objnum,
    level_metadata_route_step *step,
    int *step_index,
    int *target_segment,
    int *beyond_remote_door)
{
	if (beyond_remote_door) *beyond_remote_door = 0;
	if (step && start_objnum >= 0 && start_objnum == Companion_transport_actor &&
	    Companion_transport_level == Secret_area_level_identity) {
		*step = Companion_transport_step;
		if (step_index) *step_index = Companion_transport_index;
		if (target_segment) *target_segment = step->path_terminal_segment >= 0 ? step->path_terminal_segment : step->seg;
		return 1;
	}
	int index = -1;
	if (!step || !level_metadata_refresh_scan_view(start_objnum))
		return 0;
#ifdef DXX_BUILD_DESCENT_II
	/* The cold sequence accounts for finite supplies. In play, use actual
	 * pickups, selection, remaining ammunition and the live reactor state. */
	if (Level_metadata_live_route_state_valid) {
		for (int i = 0; i < Level_metadata_live_route_state.route_step_count; ++i) {
			if (Level_metadata_live_route_state.route_steps[i].activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_FIRE_REACTOR_MISSILE)
				continue;
			if (level_metadata_countdown_exit_current(start_objnum, step) ||
			    level_metadata_reactor_supply_current(start_objnum, step)) {
				if (step_index) *step_index = -1;
				if (target_segment) *target_segment = step->path_terminal_segment;
				return 1;
			}
			return 0;
		}
	}
#endif
#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
	if (level_metadata_phoenix_exit_continuation(start_objnum, step)) {
		if (step_index)
			*step_index = -1;
		if (target_segment)
			*target_segment = step->path_terminal_segment;
		return 1;
	}
#endif
	if (Level_metadata_live_route_state_valid &&
	    guidebot_route_select_exit_step_current_state(
	        &Level_metadata_scan_view, &Level_metadata_live_route_state,
	        Level_metadata_live_plan_summary_valid ? &Level_metadata_live_plan_summary : NULL,
	        step, &index, target_segment)) {
#ifdef DXX_XL_RUNTIME
		const int xl_level = xl_level_extensions_active();
#ifdef DXX_BUILD_DESCENT_II
		if (xl_level && step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
		    level_metadata_get_timed_transport_current(index, step->wall_num, step)) {
			if (step_index) *step_index = -1;
			if (target_segment) *target_segment = step->path_terminal_segment;
			return 1;
		}
		if (xl_level && step->kind == LEVEL_METADATA_ROUTE_TRIGGER && ConsoleObject) {
			const int pilot = Players[Player_num].objnum;
			const int exit_open = xl_route_open_passage_exit(level_metadata_refresh_scan_view(pilot), step);
			if (start_objnum != pilot)
				level_metadata_refresh_scan_view(start_objnum);
			if (exit_open) {
				if (step_index) *step_index = -1;
				if (target_segment) *target_segment = step->path_terminal_segment;
				return 1;
			}
		}
		if (xl_level ? level_metadata_panel_entrance_step(step) : level_metadata_screened_switch(step, NULL, NULL)) {
			if (target_segment) *target_segment = step->seg;
			if (step_index) *step_index = index;
			return 1;
		}
		if (!xl_level && Current_mission && !EMULATING_D1 && ConsoleObject &&
		    level_metadata_closed_trigger_door_shot(step, target_segment)) {
			if (step_index)
				*step_index = index;
			return 1;
		}
#endif
#ifdef DXX_BUILD_DESCENT_II
		if (xl_level && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT) {
			level_metadata_scan_view request;
			const level_metadata_scan_view *view = secret_area_request_view(&Level_metadata_scan_view, &request);
			if (!route_planner_segment_physically_reachable_view(view, step->seg) &&
			    xl_route_current_sector_objective(view, step)) {
				index = -1;
				if (target_segment)
					*target_segment = step->path_terminal_segment;
			}
		}
#endif
		if (step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR && step->side < 0 && ConsoleObject) {
			const int pilot = Players[Player_num].objnum;
			const level_metadata_scan_view *view = level_metadata_refresh_scan_view(pilot);
			const int advance = guidebot_route_progress_beyond_remote_door(view, &Level_metadata_live_route_state,
			                                                               index, &Level_metadata_route_frontier_workspace, step);
			if (start_objnum != pilot)
				level_metadata_refresh_scan_view(start_objnum);
			if (advance) {
				if (beyond_remote_door) *beyond_remote_door = 1;
				index += advance;
				if (target_segment)
					*target_segment = step->path_terminal_segment;
			}
		}
		if (step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR && ConsoleObject &&
		    (xl_level || (Current_mission && !EMULATING_D1 &&
		                  (Players[Player_num].flags & (KEY_BLUE | KEY_RED | KEY_GOLD))))) {
			const int pilot = Players[Player_num].objnum;
			const level_metadata_scan_view *pilot_view = level_metadata_refresh_scan_view(pilot);
			guidebot_route_find_progress_past_hidden_door(
			    pilot_view, &Level_metadata_live_route_state, index, !xl_level,
			    &Level_metadata_route_frontier_workspace, step, &index, target_segment);
			if (start_objnum != pilot)
				level_metadata_refresh_scan_view(start_objnum);
		}
#endif
#ifdef DXX_BUILD_DESCENT_II
		if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT &&
		    !Control_center_destroyed &&
		    level_metadata_paid_reactor_continuation(start_objnum, step, step->seg, step->side)) {
			// A cached terminal step may become current as the reactor door opens.
			// Publish the reachable prerequisite for this same ordinary exit.
			index = -1;
			if (target_segment)
				*target_segment = step->seg;
		}
#endif
		if (step->requires_phoenix) {
			if (!guidebot_route_phoenix_ready(&Level_metadata_scan_view, step))
				return 0;
#ifdef DXX_BUILD_DESCENT_II
			if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
			    !secret_area_phoenix_switch_hit(step, NULL))
				return 0;
#endif
		}
		if (step_index)
			*step_index = index;
		return 1;
	}
#if defined(DXX_BUILD_DESCENT_II) && defined(DXX_XL_RUNTIME)
	if (xl_level_extensions_active() && xl_route_current_sector_objective(&Level_metadata_scan_view, step)) {
		if (step_index)
			*step_index = -1;
		if (target_segment)
			*target_segment = step->path_terminal_segment;
		return 1;
	}
#endif
	if (!level_metadata_get_xl_continuation_current(step)
#ifdef DXX_BUILD_DESCENT_II
	    && !level_metadata_countdown_exit_current(start_objnum, step) && !level_metadata_reactor_supply_current(start_objnum, step) && !level_metadata_phoenix_key_continuation(start_objnum, step) && !level_metadata_paid_reactor_continuation(start_objnum, step, -1, -1)
#endif
	)
		return 0;
	if (step_index)
		*step_index = -1;
	if (target_segment)
		*target_segment = step->path_terminal_segment;
	return 1;
}

int level_metadata_guidebot_segment_excludes_hull(int segment)
{
	return Level_metadata_topology_valid && segment >= 0 &&
	       segment < Level_metadata_topology_num_segments && Level_metadata_no_hull_position[segment];
}

/* The direct lookup and its path builder can use cached hull limits
 * without taking on the indexed search's door and trigger policies. */
int level_metadata_guidebot_side_excludes_hull(int segment, int side)
{
	return Level_metadata_topology_valid && segment >= 0 && segment < Level_metadata_topology_num_segments &&
	       side >= 0 && side < MAX_SIDES_PER_SEGMENT &&
	       (secret_area_side_is_narrow_portal(NULL, segment, side) ||
	        level_metadata_guidebot_segment_excludes_hull(Segments[segment].children[side]));
}

int level_metadata_guidebot_side_open_current(int segment, int side)
{
	return Level_metadata_scan_view_initialized && guidebot_route_side_passable_current(
	                                                   &Level_metadata_scan_view, segment, side);
}

int level_metadata_guidebot_side_passable_current(int segment, int side)
{
	return level_metadata_guidebot_side_open_current(segment, side) &&
	       !level_metadata_guidebot_segment_excludes_hull(Segments[segment].children[side]);
}

#ifdef LEVEL_METADATA_REQUEST_TRANSITS
/* A remote approach has already scanned narrow entrances. Reuse that
 * entrance's directional exits when selecting the companion's room path. */
int level_metadata_guidebot_turn_current(int segment, int previous, int side)
{
	const guidebot_transit_cache *cache = &Level_metadata_request_transits;
	if (previous < 0 || cache->num_segments != Num_segments || cache->radius <= 0)
		return 1;
	const int forward = find_connect_side(&Segments[segment], &Segments[previous]);
	const int entry = find_connect_side(&Segments[previous], &Segments[segment]);
	if (forward < 0 || entry < 0)
		return 0;
	const int clearance = Level_metadata_side_clearance[previous][forward];
	const unsigned int exits = cache->exits[segment][entry];
	return clearance <= 0 || clearance >= cache->radius || !exits || ((exits - 1) & (1u << side));
}
#endif

int level_metadata_guidebot_segment_has_player_openable_door_current(
    int segment)
{
	if (!Level_metadata_scan_view_initialized)
		return 0;
	return guidebot_route_segment_has_player_openable_door(
	    &Level_metadata_scan_view, segment);
}

int level_metadata_guidebot_transfer_current(int start, int landing, int source, int child)
{
	/* Only inspect the two floods completed for the current physical frontier.
	 * A usable ordinary route takes precedence over an optional transfer. */
	const guidebot_route_certifier_workspace *w = &Level_metadata_route_frontier_workspace;
	if (!Level_metadata_scan_view_initialized || start < 0 || start >= Num_segments ||
	    landing < 0 || landing >= Num_segments || w->strategic_distance[start] >= 0 ||
	    w->strategic_distance[landing] < 0)
		return 0;
	if (source < 0 || source >= Num_segments || child < 0 || child >= Num_segments ||
	    w->physical_distance[source] < 0 || w->physical_distance[child] != w->physical_distance[source] + 1)
		return -1;
	return 1;
}

int level_metadata_guidebot_frontier_has_player_openable_door_current(int frontier, int destination)
{
	if (!Level_metadata_scan_view_initialized)
		return 0;
	return guidebot_route_frontier_has_player_openable_door(
	    &Level_metadata_scan_view, frontier, destination, &Level_metadata_route_frontier_workspace);
}

int level_metadata_player_can_approach_current(int destination)
{
	const int previous_start = Level_metadata_game_context.start_objnum;
	const int player = Players[Player_num].objnum;
	const level_metadata_scan_view *view = level_metadata_refresh_scan_view(player);
#ifdef DXX_XL_RUNTIME
	level_metadata_scan_view request;
	if (xl_level_extensions_active())
		view = secret_area_request_view(view, &request);
#endif
	const int reached = route_planner_segment_physically_reachable_view(view, destination);
	if (previous_start != player)
		level_metadata_refresh_scan_view(previous_start);
	return reached;
}

int level_metadata_guidebot_route_frontier_current(
    int start_segment,
    int goal_segment,
    int max_depth,
    int avoid_from,
    int avoid_to,
    int avoid_from2,
    int avoid_to2)
{
	if (!Level_metadata_scan_view_initialized)
		return -1;
	return guidebot_route_best_physical_frontier(
	    &Level_metadata_scan_view, start_segment, goal_segment, max_depth,
	    avoid_from, avoid_to, avoid_from2, avoid_to2,
	    &Level_metadata_route_frontier_workspace);
}

int level_metadata_guidebot_route_deferred_countdown_frontier_current(
    int start_segment,
    int goal_segment,
    int max_depth,
    int avoid_from,
    int avoid_to,
    int avoid_from2,
    int avoid_to2)
{
	if (!Level_metadata_scan_view_initialized)
		return -1;
	return guidebot_route_best_deferred_countdown_frontier(
	    &Level_metadata_scan_view, start_segment, goal_segment, max_depth,
	    avoid_from, avoid_to, avoid_from2, avoid_to2,
	    &Level_metadata_route_frontier_workspace);
}

int secret_area_note_segment_entered(int segnum)
{
	int display_index = secret_area_mark_segment_entered(&Secret_area_state, segnum);
	if (display_index > 0)
		HUD_init_message(HM_DEFAULT, "found secret %d (total: %d/%d)", display_index, secret_area_found_count(&Secret_area_state), secret_area_total(&Secret_area_state));
	return display_index;
}

void secret_area_restore_saved_found(int saved_total, const unsigned char *found, int found_capacity, const unsigned char *visited, int visited_count)
{
	/* Legacy positional bits cannot identify regions after scanner changes */
	(void) saved_total;
	(void) found;
	(void) found_capacity;
	secret_area_restore_found_from_automap(visited, visited_count);
}

void secret_area_restore_found_from_automap(const unsigned char *visited, int visited_count)
{
#ifdef LEVEL_METADATA_REQUEST_TRANSITS
	/* Restoring a save can replace walls without individual events. */
	level_metadata_request_transits()->num_segments = 0;
#ifdef DXX_XL_RUNTIME
	Level_metadata_snapshot_turns.num_segments = 0;
#endif
#endif
	secret_area_restore_found_from_visited(&Secret_area_state, visited, visited_count);
}

static PHYSFS_sint64 secret_area_runtime_write(
    rewind_file *fp, const void *data, PHYSFS_uint32 size, PHYSFS_uint32 count)
{
#if REWIND_FILE_USES_WRAPPER
	return rewind_file_write(fp, data, size, count);
#else
	return PHYSFS_write(fp, data, size, count);
#endif
}

static PHYSFS_sint64 secret_area_runtime_read(
    rewind_file *fp, void *data, PHYSFS_uint32 size, PHYSFS_uint32 count)
{
#if REWIND_FILE_USES_WRAPPER
	return rewind_file_read(fp, data, size, count);
#else
	return PHYSFS_read(fp, data, size, count);
#endif
}

static int secret_area_runtime_read_sxe32(rewind_file *fp, int swap)
{
#if REWIND_FILE_USES_WRAPPER
	return rewind_file_read_sxe32(fp, swap);
#else
	return PHYSFSX_readSXE32(fp, swap);
#endif
}

void secret_area_write_runtime_state(rewind_file *fp)
{
	unsigned char data[SECRET_AREA_IDENTITY_SAVE_SIZE];
	secret_area_encode_saved_state(&Secret_area_state, Secret_area_level_identity, data);
	secret_area_runtime_write(fp, data, 1, sizeof(data));
}

int secret_area_validate_runtime_state(rewind_file *fp)
{
	unsigned char data[SECRET_AREA_IDENTITY_SAVE_SIZE];
	secret_area_saved_state saved;
	return secret_area_runtime_read(fp, data, 1, sizeof(data)) == sizeof(data) &&
	       secret_area_decode_saved_state(data, sizeof(data), &saved);
}

#ifdef DXX_BUILD_DESCENT_II
int secret_area_adapt_native_d1_saved_state(secret_area_saved_state *saved)
{
	/* Translate only after proving that the original level bytes match */
	if (!saved || !Current_mission || !EMULATING_D1 ||
	    !Secret_area_native_d1_level_identity ||
	    saved->level_identity != Secret_area_native_d1_level_identity)
		return 0;
	saved->level_identity = Secret_area_level_identity;
	return 1;
}
#endif

void secret_area_restore_saved_state(const secret_area_saved_state *saved)
{
	const int count = saved->level_identity == Secret_area_level_identity ? saved->count : 0;
	secret_area_restore_identities(&Secret_area_state, count, saved->identities, saved->found);
}

void secret_area_read_runtime_state(rewind_file *fp, int swap, int has_identities)
{
	unsigned char found[SECRET_AREA_MAX_GENERATED] = { 0 };
	int saved_total;
	if (has_identities) {
		unsigned char data[SECRET_AREA_IDENTITY_SAVE_SIZE];
		secret_area_saved_state saved;
		if (secret_area_runtime_read(fp, data, 1, sizeof(data)) != sizeof(data) ||
		    !secret_area_decode_saved_state(data, sizeof(data), &saved))
			return;
		/* Identity records are explicitly little-endian, independent of swap */
		secret_area_restore_saved_state(&saved);
		return;
	}
	saved_total = secret_area_runtime_read_sxe32(fp, swap);

	secret_area_runtime_read(fp, found, sizeof(found[0]),
	                         SECRET_AREA_MAX_GENERATED);
	secret_area_restore_saved_found(saved_total, found,
	                                SECRET_AREA_MAX_GENERATED, Automap_visited,
	                                Highest_segment_index + 1);
}

int secret_area_get_reveal_unfound(void)
{
	return Secret_area_reveal_unfound;
}

void secret_area_set_reveal_unfound(int reveal)
{
	Secret_area_reveal_unfound = reveal ? 1 : 0;
}

int level_metadata_get_objective_mode(void)
{
	return Level_metadata_objective_mode;
}

const char *level_metadata_objective_mode_name(int mode)
{
	switch (mode) {
		case LEVEL_METADATA_OBJECTIVES_ALL: return "all";
		case LEVEL_METADATA_OBJECTIVES_REMAINING: return "remaining";
		case LEVEL_METADATA_OBJECTIVES_NEXT: return "next";
		default: return "off";
	}
}

void level_metadata_set_objective_mode(int mode)
{
	if (mode < LEVEL_METADATA_OBJECTIVES_OFF ||
	    mode >= LEVEL_METADATA_OBJECTIVES_MODE_COUNT)
		mode = LEVEL_METADATA_OBJECTIVES_OFF;
	Level_metadata_objective_mode = mode;
}

void level_metadata_cycle_objective_mode(void)
{
	level_metadata_set_objective_mode(
	    (Level_metadata_objective_mode + 1) %
	    LEVEL_METADATA_OBJECTIVES_MODE_COUNT);
}

#ifdef DXX_BUILD_DESCENT_II
void level_metadata_capture_snapshot(guidebot_metadata_snapshot *snapshot)
{
#define METADATA_STRUCT(type, name, serializer) memcpy(&snapshot->name, &Level_metadata_##name, sizeof(snapshot->name));
#define METADATA_VALUE(type, name, kind)        memcpy(&snapshot->name, &Level_metadata_##name, sizeof(snapshot->name));
#include "guidebot_metadata_save_members.h"
#undef METADATA_STRUCT
#undef METADATA_VALUE
}

size_t level_metadata_launch_payload_size(void)
{
	guidebot_save_stream measure = { 0 };
	measure.ok = 1;
	measure.writing = 2;
	gb_save_launch(&measure, &Level_metadata_canonical_state.launch);
	gb_save_launch(&measure, &Level_metadata_live_route_state.launch);
	gb_save_launch(&measure, &Level_metadata_live_candidate_state.launch);
	return measure.bytes;
}

int level_metadata_has_guided_launch(void)
{
	return Level_metadata_canonical_state.launch.step || Level_metadata_live_route_state.launch.step ||
	       Level_metadata_live_candidate_state.launch.step;
}

int level_metadata_has_landing_departures(void)
{
	return Level_metadata_canonical_state.landing_departure_count ||
	       Level_metadata_live_route_state.landing_departure_count ||
	       Level_metadata_live_candidate_state.landing_departure_count;
}

size_t level_metadata_landing_payload_size(void)
{
	guidebot_save_stream measure = { 0 };
	measure.ok = 1;
	measure.writing = 2;
	gb_save_landing_header(&measure);
	gb_save_landing_tables(&measure, &Level_metadata_canonical_state, &Level_metadata_live_route_state,
	                       &Level_metadata_live_candidate_state);
	return measure.bytes;
}

void level_metadata_save_runtime(guidebot_save_stream *s)
{
#ifdef __ANDROID__
	if (state_checkpoint_defer_metadata(s)) return;
#endif
	gb_save_landing_header(s);
#define METADATA_STRUCT(type, name, serializer) serializer(s, &Level_metadata_##name);
#define METADATA_VALUE(type, name, kind)        GB_FIELD(s, Level_metadata_##name, kind);
#include "guidebot_metadata_save_members.h"
#undef METADATA_STRUCT
#undef METADATA_VALUE
	gb_save_landing_tables(s, &Level_metadata_canonical_state, &Level_metadata_live_route_state,
	                       &Level_metadata_live_candidate_state);
}
#ifdef __ANDROID__
#include "android_metadata_snapshot_probe_impl.h"
#endif
#endif
