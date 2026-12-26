#include <stdio.h>		// for printf()
#include <stdlib.h>		// for rand() and qsort()
#include <string.h>		// for memset()

#include "window.h"
#include "inferno.h"
#include "console.h"
#include "fix.h"
#include "vecmat.h"
#include "gr.h"
#include "3d.h"
#include "palette.h"
#include "timer.h"

#include "object.h"
#include "d1_in_d2/d1_in_d2.h"
#include "dxxerror.h"
#include "ai.h"
#include "robot.h"
#include "fvi.h"
#include "physics.h"
#include "wall.h"
#include "player.h"
#include "fireball.h"
#include "game.h"
#include "powerup.h"
#include "cntrlcen.h"
#include "gauges.h"
#include "key.h"
#include "fuelcen.h"
#include "sounds.h"
#include "screens.h"
#include "text.h"
#include "gamefont.h"
#include "newmenu.h"
#include "playsave.h"
#include "gameseq.h"
#include "automap.h"
#include "laser.h"
#include "escort.h"
#include "thief_network_policy.h"
#include "escort_exit_policy.h"
#include "escort_goal_policy.h"
#include "escort_owner_policy.h"
#include "secretarea.h"
#ifdef DXX_XL_RUNTIME
#include "preview.h"
#include "repair.h"
#include "route_planner_c.h"
#include "route_transport.h"
#endif
#include "collide.h"
#include "maths.h"
#include "switch.h"
#include "input_demo_hooks.h"
#include "input_demo_recorder.h"
#include "input_demo_replay.h"

#ifdef NETWORK
#include "multi.h"
#include "multibot.h"
#endif

#ifdef __ANDROID__
#include <android/log.h>
#include "android_log.h"
#include "android_profile.h"
#include "android_menu_scale.h"
#include "coop/coop_powerup_duplication.h"
#include "endlevel.h"
#define ESCORT_DIAG(fmt, ...) __android_log_print(ANDROID_LOG_INFO, "DXX-ESCORT", fmt, ##__VA_ARGS__)
#define ANDROID_JOY_BUTTON_A 0
#define ANDROID_JOY_BUTTON_B 1
#define ANDROID_DPAD_UP_BUTTON 22
#define ANDROID_DPAD_DOWN_BUTTON 23
#define ANDROID_DPAD_LEFT_BUTTON 24
#define ANDROID_DPAD_RIGHT_BUTTON 25
#elif defined(DXX_GUIDEBOT_ROUTE_PLANNER)
static const int Escort_route_debug_log_enabled[1] = { 0 };
#define debug_log_enabled Escort_route_debug_log_enabled
#define DLOG_GAME 0
#define DLOG_GUIDEBOT 0
#define debug_log(...) ((void)0)
#define ESCORT_DIAG(...) ((void)0)
#else
#define ESCORT_DIAG(fmt, ...) ((void)0)
#endif

#ifdef EDITOR
#include "editor/editor.h"
#endif

#include "guidebot_route_internal.h"
#include "guidebot_goal_message.h"
#include "guidebot_goal_search.h"
#include "route_collision.h"
#include "guidebot_path_recovery.h"
#include "guidebot_save_io.h"
#include "guidebot_route_state.h"
#include "guidebot_info_overlay.h"

extern fix64 Buddy_last_seen_player, Buddy_last_player_path_created;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
escort_route_goal Escort_route_goal;
escort_unexplored_route_target Escort_unexplored_route_target;
static int Escort_hostage_object = -1;
static int Escort_hostage_signature = -1;
static fix64 Escort_hostage_next_plan;

static guidebot_goal_search Escort_request_search;
static int Escort_request_status = -1;
static int Escort_request_restore_pending;
static fix64 Escort_request_slice_time;
static int Escort_request_dirty;
static int Escort_station_closing = -1;
static unsigned int Escort_request_search_count;
static struct {
	escort_route_goal goal;
	int state, buddy_signature, optional;
} Escort_recess;
enum { ESCORT_RECESS_PENDING = 1, ESCORT_RECESS_READY };

/* Only an indirect object request needs this index. One candidate per
 * segment suffices because every candidate there has the same access. */
static struct {
	int goal, next, count;
	int selected, signature, preferred;
	unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	unsigned short carriers[LEVEL_METADATA_MAX_OBJECTS];
	unsigned short phoenix_sources[GUIDEBOT_GUIDED_DOORS];
	unsigned int phoenix_source_count;
	unsigned short smart_sources[GUIDEBOT_GUIDED_DOORS];
	unsigned int smart_source_count;
	int phoenix_owner, phoenix_signature;
	int carrier_count, last_carrier, watch_amount, watch_direct, has_loose, has_carrier;
	int has_repair, definition_carriers, extended, guided_source, guided_next, reactor_selected;
	int from_player;
	vms_vector rescue_position;
} Escort_objects;

int Escort_route_target_mode = ESCORT_ROUTE_TARGET_END_OF_LEVEL;
int Escort_route_target_mode_restore_pending;
static int Escort_route_metadata_dirty = 1;
static int Escort_route_cache_improvement_pending;
static unsigned int Escort_route_seen_revision;
static unsigned int Escort_route_metadata_rescan_count;
static unsigned int Escort_route_guidance_full_search_count;
unsigned int Escort_route_ignored_nonowner_key_change_count;
unsigned int Escort_route_boss_move_invalidation_count;
static unsigned int Escort_route_wall_generation;
static unsigned int Escort_route_trigger_generation;
unsigned int Escort_route_object_generation;
static unsigned int Escort_route_reactor_generation;
static unsigned int Escort_route_automap_generation;
static unsigned int Escort_route_pending_event_mask;
static unsigned int Escort_route_pending_audit_mask;
static unsigned int Escort_route_deferred_live_event_mask;
static unsigned int Escort_route_event_notification_count;
static unsigned int Escort_route_notification_coalesced_count;
static unsigned int Escort_route_redundant_dirty_domain_count;
static unsigned int Escort_route_event_coalesced_rescan_count;
static unsigned int Escort_route_publish_latency_sample_count;
static unsigned int Escort_route_publish_latency_last_ticks;
static unsigned int Escort_route_publish_latency_max_ticks;
static fix64 Escort_route_first_dirty_notification_time;
static int Escort_route_dirty_notification_time_valid;
static unsigned int Escort_route_ignored_nonowner_event_count;
static unsigned int Escort_route_audit_check_count;
static unsigned int Escort_route_audit_discovery_count;
static unsigned int Escort_route_audit_only_discovery_count;
static unsigned int Escort_route_audit_work_total;
static unsigned int Escort_route_audit_work_max;
static unsigned int Escort_route_audit_deferred_count;
static unsigned int Escort_route_certificate_check_count;
static unsigned int Escort_route_certificate_failure_count;
static unsigned int Escort_route_certificate_work_total;
static unsigned int Escort_route_certificate_work_max;
static unsigned int Escort_route_path_retained_count;
static unsigned int Escort_route_path_replaced_count;
static unsigned int Escort_route_invalid_path_stopped_count;
static unsigned int Escort_route_audit_domain_cursor;
static fix64 Escort_route_audit_next_time;
static fix64 Escort_route_last_audit_rescan_time;
static int Escort_route_last_audit_rescan_time_valid;
static fix64 Escort_route_completion_check_time;
static level_metadata_route_step Escort_transport_finish[3];
static int Escort_transport_stage = -1, Escort_transport_wall = -1;
static fix64 Escort_transport_checked;
static int Escort_transport_first_index;

/* A nonnegative wall is a verified contact for this command only. */
enum { ESCORT_PROJECT_PENDING = -3, ESCORT_WARP_ONLY = -2 };
static struct {
	int wall, trigger, landing, signature, blocked;
} Escort_transfer = { -1 };

static int escort_transfer_command(void)
{
	return Escort_special_goal == ESCORT_GOAL_ENERGYCEN || escort_route_is_object_request(Escort_special_goal);
}

static int escort_transfer_destination(void)
{
	if (!Escort_route_goal.active)
		return 0;
	if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN)
		return Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER;
	if (escort_route_is_marker_request(Escort_special_goal))
		return Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_MARKER;
	/* Only follow a witnessed crossing for an indexed object. A fresh
	 * pickup request or an intermediate switch has no such entrance. */
	if (Escort_transfer.wall < 0 || Escort_objects.goal != Escort_special_goal)
		return 0;
	switch (Escort_route_goal.objective_kind) {
		case ESCORT_ROUTE_OBJECTIVE_HOSTAGE:
		case ESCORT_ROUTE_OBJECTIVE_ENERGY_PICKUP:
		case ESCORT_ROUTE_OBJECTIVE_SHIELD:
		case ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER:
		case ESCORT_ROUTE_OBJECTIVE_REPAIR_CENTER:
			return 1;
		default:
			return 0;
	}
}

int escort_route_rejoining(void)
{
	return Escort_transfer.wall != -1 && escort_transfer_destination();
}

static const char *Escort_route_last_replan_reason = "level_start";
static fix64 Escort_route_cache_poll_time;
/* Only the bounded remaining wait affects the next cache-poll decision */
static fix64 escort_route_cache_poll_wait(fix64 now)
{
	if (now < Escort_route_cache_poll_time && Escort_route_cache_poll_time - now < 2 * F1_0)
		return Escort_route_cache_poll_time - now;
	return 0;
}
static int Escort_route_logged_readiness = -1;
static int Escort_route_goal_request_pending;
static fix64 Escort_nav_trace_next_time;
static vms_vector Escort_nav_trace_last_pos;
static int Escort_nav_trace_last_signature = -1;
static int Escort_nav_trace_last_goal = ESCORT_GOAL_UNSPECIFIED;
static int Escort_nav_trace_last_path_index = -1;
static int Escort_nav_trace_stall_samples;
static vms_vector Escort_nav_liveness_anchor;
static int Escort_nav_liveness_signature = -1;
static fix64 Escort_nav_liveness_last_progress_time;
static unsigned char Escort_route_activated_triggers[MAX_TRIGGERS];
int Escort_route_avoid_from_seg = -1;
int Escort_route_avoid_seg = -1;
int Escort_route_avoid_from_seg2 = -1;
int Escort_route_avoid_seg2 = -1;
int Escort_route_avoid_trigger = -1;
int Escort_route_avoid_wall = -1;
static fix64 Escort_route_progress_next_time;
static int Escort_route_progress_signature = -1;
static int Escort_route_progress_seg = -1;
static int Escort_route_progress_path_index = -1;
static int Escort_route_progress_target_seg = -1;
static int Escort_route_progress_stall_samples;
static unsigned int Escort_route_stall_recovery_count;
#ifdef INTROSPECT_ON
static int Escort_route_notifications_suppressed;
static int Escort_route_certificate_checks_suppressed;
static escort_path_parity_result Escort_path_parity_result;
static point_seg Escort_path_parity_ordinary[MAX_SEGMENTS * 2];
static point_seg Escort_path_parity_route[MAX_SEGMENTS * 2];
static int Escort_path_parity_saved_path_lengths[MAX_OBJECTS];
#endif

static escort_path_recalc_limiter Escort_route_path_recalc_limiter;
static int Escort_route_path_recalc_pending;
static fix64 Escort_route_path_recalc_requested_time;
static fix64 Escort_route_path_recalc_due_time;
static unsigned int Escort_route_path_recalc_suppressed_count;
static int Escort_route_path_recalc_goal_kind = -1;
static int Escort_route_path_recalc_goal_seg = -1;
static int Escort_route_path_recalc_goal_trigger = -1;
static int Escort_route_path_recalc_goal_wall = -1;

void escort_route_save_runtime(guidebot_save_stream *s)
{
#define ROUTE_FIELD(type, name, source, kind) GB_FIELD(s, source, kind);
#define ROUTE_LIMIT(type, name, source, kind, low, high) GB_LIMIT(s, source, kind, low, high);
#define ROUTE_ARRAY(type, name, source, capacity, kind) GB_ARRAY(s, source, kind);
#define ROUTE_TEXT(name, source, capacity) GB_TEXT(s, source);
#define ROUTE_TRIGGER_BYTES(name, source) \
    { \
        const size_t count = s->trigger_capacity ? s->trigger_capacity : sizeof(source); \
        if (count > sizeof(source)) { s->ok = 0; return; } \
        guidebot_save_field(s, source, 1, count, GB_BYTES); \
        if (!s->writing && s->apply && s->ok) memset(source + count, 0, sizeof(source) - count); \
    }
#define ROUTE_HOST_CLOCK(type, name, source, kind) \
    { \
        const int64_t epoch = s->epoch; \
        s->epoch = timer_query(); \
        GB_FIELD(s, source, kind); \
        if (!s->writing && s->apply && s->ok && source <= s->epoch) source = 0; \
        s->epoch = epoch; \
    }
#include "guidebot_route_state_members.h"
#undef ROUTE_FIELD
#undef ROUTE_LIMIT
#undef ROUTE_HOST_CLOCK
#undef ROUTE_ARRAY
#undef ROUTE_TEXT
#undef ROUTE_TRIGGER_BYTES
	if (!s->writing && s->apply && s->ok && Escort_transfer.wall != -1) {
		Escort_transfer.wall = -1;
		escort_route_invalidate_request();
	}
}

static void escort_route_path_recalc_cancel_pending(void)
{
	Escort_route_path_recalc_pending = 0;
	Escort_route_path_recalc_requested_time = 0;
	Escort_route_path_recalc_due_time = 0;
	Escort_route_path_recalc_suppressed_count = 0;
}

static void escort_route_path_recalc_reset(void)
{
	escort_path_recalc_limiter_reset(&Escort_route_path_recalc_limiter);
	escort_route_path_recalc_cancel_pending();
}

static void escort_route_path_recalc_sync_goal(void)
{
	if (!Escort_route_goal.active) {
		escort_route_path_recalc_cancel_pending();
		Escort_route_path_recalc_goal_kind = -1;
		Escort_route_path_recalc_goal_seg = -1;
		Escort_route_path_recalc_goal_trigger = -1;
		Escort_route_path_recalc_goal_wall = -1;
		return;
	}
	if (Escort_route_path_recalc_goal_kind == Escort_route_goal.objective_kind &&
	    Escort_route_path_recalc_goal_seg == Escort_route_goal.target_seg &&
	    Escort_route_path_recalc_goal_trigger == Escort_route_goal.objective_trigger &&
	    Escort_route_path_recalc_goal_wall == Escort_route_goal.objective_wall)
		return;
	escort_route_path_recalc_cancel_pending();
	Escort_route_path_recalc_goal_kind = Escort_route_goal.objective_kind;
	Escort_route_path_recalc_goal_seg = Escort_route_goal.target_seg;
	Escort_route_path_recalc_goal_trigger = Escort_route_goal.objective_trigger;
	Escort_route_path_recalc_goal_wall = Escort_route_goal.objective_wall;
}

int escort_route_path_recalc_begin(const char *reason)
{
	long long next_allowed;
	fix64 delay;

	if (!guidebot_routing_is_enhanced())
		return 1;
	escort_route_path_recalc_sync_goal();
	if (!Escort_route_goal.active)
		return 1;
	if (escort_path_recalc_limiter_allow(&Escort_route_path_recalc_limiter,
	                                     GameTime64, F1_0, &next_allowed)) {
		if (Escort_route_path_recalc_pending) {
			delay = GameTime64 - Escort_route_path_recalc_requested_time;
			if (delay < 0)
				delay = 0;
			debug_log(DLOG_GUIDEBOT,
			          "path_recalc delayed_rerun executed reason=%s delay_ms=%lld suppressed=%u",
			          reason, (long long) (delay * 1000 / F1_0),
			          Escort_route_path_recalc_suppressed_count);
			Escort_route_path_recalc_pending = 0;
			Escort_route_path_recalc_suppressed_count = 0;
		}
		return 1;
	}
	if (!Escort_route_path_recalc_pending) {
		Escort_route_path_recalc_pending = 1;
		Escort_route_path_recalc_requested_time = GameTime64;
		Escort_route_path_recalc_due_time = (fix64) next_allowed;
		debug_log(DLOG_GUIDEBOT,
		          "path_recalc delayed_rerun scheduled reason=%s limit=%d delay_ms=%lld",
		          reason, ESCORT_PATH_RECALC_LIMIT_PER_SECOND,
		          (long long) ((Escort_route_path_recalc_due_time - GameTime64) *
		                       1000 / F1_0));
	}
	Escort_route_path_recalc_suppressed_count++;
	return 0;
}

void escort_route_reset_navigation(void)
{
	level_metadata_request_transits()->num_segments = 0;
	Escort_transport_stage = Escort_transport_wall = -1;
	Escort_transport_checked = 0;
	guidebot_route_reset_recovery_edges();
	level_metadata_invalidate_live_route_work();
	escort_route_clear_goal();
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	escort_route_path_recalc_reset();
	escort_route_path_recalc_sync_goal();
	Escort_route_pending_event_mask = 0;
	Escort_route_pending_audit_mask = 0;
	Escort_route_deferred_live_event_mask = 0;
	Escort_route_cache_improvement_pending = 0;
	Escort_route_metadata_dirty = 1;
	Escort_route_cache_poll_time = 0;
	Escort_route_completion_check_time = 0;
	Escort_route_progress_next_time = 0;
	Escort_route_progress_signature = -1;
	Escort_route_progress_stall_samples = 0;
	Escort_route_avoid_from_seg = Escort_route_avoid_seg = -1;
	Escort_route_avoid_from_seg2 = Escort_route_avoid_seg2 = -1;
	Escort_route_avoid_trigger = Escort_route_avoid_wall = -1;
}

void escort_route_init_level(void)
{
	level_metadata_start_request_transits();
	guidebot_route_reset_recovery_edges();
	escort_route_path_recalc_reset();
	Escort_route_path_recalc_goal_kind = -1;
	Escort_route_path_recalc_goal_seg = -1;
	Escort_route_path_recalc_goal_trigger = -1;
	Escort_route_path_recalc_goal_wall = -1;
	Escort_route_cache_poll_time = 0;
	Escort_route_seen_revision = level_metadata_get_route_revision();
	escort_route_clear_goal();
	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	Escort_route_metadata_rescan_count = 0;
	Escort_route_guidance_full_search_count = 0;
	Escort_route_avoid_from_seg = -1;
	Escort_route_avoid_seg = -1;
	Escort_route_avoid_from_seg2 = -1;
	Escort_route_avoid_seg2 = -1;
	Escort_route_avoid_trigger = -1;
	Escort_route_avoid_wall = -1;
	Escort_route_progress_next_time = 0;
	Escort_route_progress_signature = -1;
	Escort_route_progress_seg = -1;
	Escort_route_progress_path_index = -1;
	Escort_route_progress_target_seg = -1;
	Escort_route_progress_stall_samples = 0;
	Escort_route_stall_recovery_count = 0;
	Escort_route_ignored_nonowner_key_change_count = 0;
	Escort_route_boss_move_invalidation_count = 0;
	Escort_route_wall_generation = 0;
	Escort_route_trigger_generation = 0;
	Escort_route_object_generation = 0;
	Escort_route_reactor_generation = 0;
	Escort_route_automap_generation = 0;
	Escort_route_pending_event_mask = 0;
	Escort_route_pending_audit_mask = 0;
	Escort_route_deferred_live_event_mask = 0;
	Escort_route_event_notification_count = 0;
	Escort_route_notification_coalesced_count = 0;
	Escort_route_redundant_dirty_domain_count = 0;
	Escort_route_event_coalesced_rescan_count = 0;
	Escort_route_publish_latency_sample_count = 0;
	Escort_route_publish_latency_last_ticks = 0;
	Escort_route_publish_latency_max_ticks = 0;
	Escort_route_first_dirty_notification_time = 0;
	Escort_route_dirty_notification_time_valid = 0;
	Escort_route_ignored_nonowner_event_count = 0;
	Escort_route_audit_check_count = 0;
	Escort_route_audit_discovery_count = 0;
	Escort_route_audit_only_discovery_count = 0;
	Escort_route_audit_work_total = 0;
	Escort_route_audit_work_max = 0;
	Escort_route_audit_deferred_count = 0;
	Escort_route_certificate_check_count = 0;
	Escort_route_certificate_failure_count = 0;
	Escort_route_certificate_work_total = 0;
	Escort_route_certificate_work_max = 0;
	Escort_route_path_retained_count = 0;
	Escort_route_path_replaced_count = 0;
	Escort_route_invalid_path_stopped_count = 0;
	Escort_route_audit_domain_cursor = 0;
	Escort_route_audit_next_time = 0;
	Escort_route_last_audit_rescan_time = 0;
	Escort_route_last_audit_rescan_time_valid = 0;
	Escort_route_completion_check_time = 0;
	escort_route_reset_activated_triggers();
#ifdef INTROSPECT_ON
	Escort_route_notifications_suppressed = 0;
	Escort_route_certificate_checks_suppressed = 0;
#endif
	escort_route_note_replan("level_start");
	Escort_route_target_mode_restore_pending = 0;
}

static void escort_route_monitor_path_progress(object *objp, ai_local *ailp,
                                               ai_static *aip)
{
	int doorway = -1;
	int openable = -1;
	int side = -1;
	int target_seg;
	int wall_num = -1;
	fix target_distance;

	if (!Escort_route_goal.active || ailp->mode != AIM_GOTO_OBJECT ||
	    aip->hide_index < 0 || aip->cur_path_index < 0 ||
	    aip->cur_path_index >= aip->path_length) {
		Escort_route_progress_signature = -1;
		Escort_route_progress_stall_samples = 0;
		return;
	}
	if (GameTime64 < Escort_route_progress_next_time &&
	    Escort_route_progress_next_time - GameTime64 < F1_0 * 2)
		return;
	Escort_route_progress_next_time = GameTime64 + F1_0;
	target_seg = Point_segs[aip->hide_index + aip->cur_path_index].segnum;
	target_distance = vm_vec_dist_quick(
	    &objp->pos, &Point_segs[aip->hide_index + aip->cur_path_index].point);
	if (target_seg != objp->segnum &&
	    Escort_route_progress_signature == objp->signature &&
	    Escort_route_progress_seg == objp->segnum &&
	    Escort_route_progress_target_seg == target_seg)
		Escort_route_progress_stall_samples++;
	else
		Escort_route_progress_stall_samples = 0;
	Escort_route_progress_signature = objp->signature;
	Escort_route_progress_seg = objp->segnum;
	Escort_route_progress_path_index = aip->cur_path_index;
	Escort_route_progress_target_seg = target_seg;
	if (Escort_route_progress_stall_samples < 7)
		return;

	if (Escort_route_avoid_seg < 0) {
		Escort_route_avoid_from_seg = objp->segnum;
		Escort_route_avoid_seg = target_seg;
	} else if (objp->segnum != Escort_route_avoid_from_seg ||
	           target_seg != Escort_route_avoid_seg) {
		Escort_route_avoid_from_seg2 = objp->segnum;
		Escort_route_avoid_seg2 = target_seg;
	}
	Escort_route_avoid_trigger = Escort_route_goal.objective_trigger;
	Escort_route_avoid_wall = Escort_route_goal.objective_wall;
	Escort_route_progress_stall_samples = 0;
	Escort_route_stall_recovery_count++;
	if (target_seg >= 0 && target_seg <= Highest_segment_index) {
		side = find_connect_side(&Segments[target_seg], &Segments[objp->segnum]);
		if (side >= 0) {
			wall_num = Segments[objp->segnum].sides[side].wall_num;
			doorway = WALL_IS_DOORWAY(&Segments[objp->segnum], side);
			openable = ai_door_is_openable(objp, &Segments[objp->segnum], side);
		}
	}
	debug_log(DLOG_GUIDEBOT,
	          "recovery stalled_edge obj=%d seg=%d avoid_edge=%d>%d avoid_edge2=%d>%d goal_seg=%d "
	          "path_index=%d target_dist=%d side=%d wall=%d doorway=0x%x openable=%d "
	          "wall_type=%d wall_state=%d wall_flags=0x%x wall_trigger=%d size=%d count=%u",
	          (int) (objp - Objects), objp->segnum,
	          Escort_route_avoid_from_seg, Escort_route_avoid_seg,
	          Escort_route_avoid_from_seg2, Escort_route_avoid_seg2,
	          Escort_route_goal.target_seg, aip->cur_path_index, target_distance,
	          side, wall_num, doorway, openable,
	          wall_num >= 0 && wall_num < Num_walls ? Walls[wall_num].type : -1,
	          wall_num >= 0 && wall_num < Num_walls ? Walls[wall_num].state : -1,
	          wall_num >= 0 && wall_num < Num_walls ? Walls[wall_num].flags : 0,
	          wall_num >= 0 && wall_num < Num_walls ? wall_trigger_index(Walls[wall_num].controlling_trigger) : -1,
	          objp->size,
	          Escort_route_stall_recovery_count);
	if (!escort_route_path_recalc_begin("stalled_edge"))
		return;
	Escort_last_path_created = GameTime64;
	escort_create_path_to_goal(objp);
}

void escort_route_frame(object *objp, fix dist_to_player, int player_visibility)
{
	ai_static *aip = &objp->ctype.ai_info;
	ai_local *ailp = &Ai_local_info[objp - Objects];
	escort_update_navigation_liveness(objp, ailp);
	if (!guidebot_routing_is_enhanced()) {
		/* Classic needs the same diagnostic visibility without running the planner */
		escort_trace_navigation(objp, ailp, aip, dist_to_player, player_visibility);
		return;
	}
	escort_route_monitor_path_progress(objp, ailp, aip);
	escort_trace_navigation(objp, ailp, aip, dist_to_player, player_visibility);
	escort_route_path_recalc_sync_goal();
	if (Escort_route_path_recalc_pending && ailp->mode == AIM_GOTO_OBJECT &&
	    GameTime64 >= Escort_route_path_recalc_due_time) {
		if (!escort_goal_is_pathable(Escort_goal_object))
			Escort_goal_object = escort_set_goal_object();
		if (escort_goal_is_pathable(Escort_goal_object) &&
		    escort_route_path_recalc_begin("delayed_rerun")) {
			ailp->mode = AIM_GOTO_OBJECT;
			escort_create_path_to_goal(objp);
		}
	}
}

int escort_route_follows_objective(const object *objp)
{
	return guidebot_routing_is_enhanced() && objp && objp->type == OBJ_ROBOT && Robot_info[objp->id].companion &&
	       Escort_route_goal.active && Ai_local_info[objp - Objects].mode == AIM_GOTO_OBJECT;
}

void escort_unexplored_route_target_clear(escort_unexplored_route_target *target)
{
	if (!target)
		return;
	memset(target, 0, sizeof(*target));
	target->target_seg = -1;
	target->waypoint_seg = -1;
}

void escort_trace_path(const char *reason, object *objp, ai_local *ailp,
                              ai_static *aip, int goal_seg)
{
#ifdef __ANDROID__
	if (strstr(reason, "fallback") || strstr(reason, "fail"))
		guidebot_info_event(reason, 1);
#endif
	char segments[512];
	int i;
	int offset = 0;

	if (!debug_log_enabled[DLOG_GUIDEBOT])
		return;
	segments[0] = 0;
	if (aip->hide_index >= 0)
		for (i = 0; i < aip->path_length && i < 32; ++i) {
			const int written = snprintf(
			    segments + offset, sizeof(segments) - offset,
			    "%s%d", i ? "," : "", Point_segs[aip->hide_index + i].segnum);
			if (written < 0 || written >= (int) sizeof(segments) - offset)
				break;
			offset += written;
		}
	debug_log(DLOG_GUIDEBOT,
	          "path reason=%s obj=%d seg=%d goal=%d special=%d goal_index=%d "
	          "route_active=%d route_target=%d mode=%d len=%d index=%d dir=%d "
	          "hide=%d segments=[%s]%s",
	          reason, (int) (objp - Objects), objp->segnum, goal_seg,
	          Escort_special_goal, Escort_goal_index, Escort_route_goal.active,
	          Escort_route_goal.target_seg, ailp->mode, aip->path_length,
	          aip->cur_path_index, aip->PATH_DIR, aip->hide_index, segments,
	          aip->path_length > 32 ? " truncated" : "");
}

void escort_trace_navigation(object *objp, ai_local *ailp, ai_static *aip,
                                    fix dist_to_player, int player_visibility)
{
	int path_point_index = -1;
	int path_seg = -1;
	fix target_distance = -1;
	fix movement = -1;
	fix velocity;
	fix rotvel;

	if (!debug_log_enabled[DLOG_GUIDEBOT])
		return;
	if (Escort_special_goal == -1 && !Escort_route_goal.active &&
	    ailp->mode != AIM_GOTO_OBJECT && ailp->mode != AIM_GOTO_PLAYER)
		return;
	if (GameTime64 < Escort_nav_trace_next_time &&
	    Escort_nav_trace_next_time - GameTime64 < F1_0 * 2)
		return;
	Escort_nav_trace_next_time = GameTime64 + F1_0;

	if (aip->hide_index >= 0 && aip->cur_path_index >= 0 &&
	    aip->cur_path_index < aip->path_length) {
		path_point_index = aip->hide_index + aip->cur_path_index;
		path_seg = Point_segs[path_point_index].segnum;
		target_distance = vm_vec_dist_quick(
		    &objp->pos, &Point_segs[path_point_index].point);
	}
	if (Escort_nav_trace_last_signature == objp->signature)
		movement = vm_vec_dist_quick(&objp->pos, &Escort_nav_trace_last_pos);
	velocity = vm_vec_mag_quick(&objp->mtype.phys_info.velocity);
	rotvel = vm_vec_mag_quick(&objp->mtype.phys_info.rotvel);

	if (Escort_nav_trace_last_signature == objp->signature &&
	    Escort_nav_trace_last_goal == Escort_goal_object &&
	    Escort_nav_trace_last_path_index == aip->cur_path_index &&
	    movement >= 0 && movement < F1_0 / 2 &&
	    ailp->mode == AIM_GOTO_OBJECT)
		Escort_nav_trace_stall_samples++;
	else
		Escort_nav_trace_stall_samples = 0;

	debug_log(DLOG_GUIDEBOT,
	          "nav t=%lld obj=%d seg=%d pos=(%d,%d,%d) move=%d vel=%d rotvel=%d "
	          "mode=%d goal=%d special=%d goal_index=%d route_active=%d "
	          "route_target=%d path_len=%d path_index=%d path_dir=%d path_seg=%d "
	          "target_dist=%d retries=%d consecutive_retries=%d player_dist=%d "
	          "visible=%d stall_samples=%d",
	          (long long) GameTime64, (int) (objp - Objects), objp->segnum,
	          objp->pos.x, objp->pos.y, objp->pos.z, movement, velocity, rotvel,
	          ailp->mode, Escort_goal_object, Escort_special_goal,
	          Escort_goal_index, Escort_route_goal.active,
	          Escort_route_goal.target_seg, aip->path_length,
	          aip->cur_path_index, aip->PATH_DIR, path_seg, target_distance,
	          ailp->retry_count, ailp->consecutive_retries, dist_to_player,
	          player_visibility, Escort_nav_trace_stall_samples);
	if (Escort_nav_trace_stall_samples == 3 ||
	    (Escort_nav_trace_stall_samples > 3 &&
	     Escort_nav_trace_stall_samples % 5 == 0))
		debug_log(DLOG_GUIDEBOT,
		          "suspected_spin obj=%d seg=%d goal=%d special=%d path_len=%d "
		          "path_index=%d path_seg=%d target_dist=%d move=%d vel=%d "
		          "rotvel=%d samples=%d",
		          (int) (objp - Objects), objp->segnum, Escort_goal_object,
		          Escort_special_goal, aip->path_length, aip->cur_path_index,
		          path_seg, target_distance, movement, velocity, rotvel,
		          Escort_nav_trace_stall_samples);

	Escort_nav_trace_last_pos = objp->pos;
	Escort_nav_trace_last_signature = objp->signature;
	Escort_nav_trace_last_goal = Escort_goal_object;
	Escort_nav_trace_last_path_index = aip->cur_path_index;
}

void escort_update_navigation_liveness(object *objp, ai_local *ailp)
{
	if (!objp || !ailp)
		return;
	if (Escort_nav_liveness_signature != objp->signature ||
	    (ailp->mode != AIM_GOTO_OBJECT && ailp->mode != AIM_GOTO_PLAYER)) {
		Escort_nav_liveness_anchor = objp->pos;
		Escort_nav_liveness_signature = objp->signature;
		Escort_nav_liveness_last_progress_time = GameTime64;
		return;
	}
	if (vm_vec_dist_quick(&objp->pos, &Escort_nav_liveness_anchor) >= F1_0 / 2) {
		Escort_nav_liveness_anchor = objp->pos;
		Escort_nav_liveness_last_progress_time = GameTime64;
	}
}

fix64 escort_get_navigation_liveness_age(void)
{
	fix64 age;

	if (Escort_nav_liveness_signature < 0)
		return 0;
	age = GameTime64 - Escort_nav_liveness_last_progress_time;
	return age > 0 ? age : 0;
}

void escort_trace_navigation_reset(const char *reason, object *objp,
                                   ai_local *ailp, ai_static *aip)
{
	if (!debug_log_enabled[DLOG_GUIDEBOT])
		return;
	debug_log(DLOG_GUIDEBOT,
	          "navigation_reset reason=%s obj=%d seg=%d player_seg=%d "
	          "mode=%d goal=%d special=%d goal_index=%d route_active=%d "
	          "route_target=%d path_len=%d path_index=%d path_dir=%d hide=%d "
	          "since_seen=%lld since_player_path=%lld retries=%d "
	          "consecutive_retries=%d",
	          reason, (int) (objp - Objects), objp->segnum,
	          ConsoleObject ? ConsoleObject->segnum : -1, ailp->mode,
	          Escort_goal_object, Escort_special_goal, Escort_goal_index,
	          Escort_route_goal.active, Escort_route_goal.target_seg,
	          aip->path_length, aip->cur_path_index, aip->PATH_DIR,
	          aip->hide_index,
	          (long long) (GameTime64 - Buddy_last_seen_player),
	          (long long) (GameTime64 - Buddy_last_player_path_created),
	          ailp->retry_count, ailp->consecutive_retries);
}

void escort_route_set_target_mode(int target_mode)
{
	if (!guidebot_routing_is_enhanced())
		target_mode = ESCORT_ROUTE_TARGET_END_OF_LEVEL;
	if (Escort_route_target_mode != target_mode) {
		level_metadata_set_companion_transport_step(-1, NULL, -1);
		Escort_transport_stage = -1;
		Escort_transfer.wall = -1;
		level_metadata_invalidate_live_route_work();
	}
	Escort_route_target_mode = target_mode;
	if (target_mode != ESCORT_ROUTE_TARGET_UNEXPLORED)
		escort_unexplored_route_target_clear(&Escort_unexplored_route_target);
}

void escort_route_note_replan(const char *reason)
{
	if (!guidebot_routing_is_enhanced())
		return;
#ifdef __ANDROID__
	guidebot_info_event(reason, reason && (strstr(reason, "stall") || strstr(reason, "fail") || strstr(reason, "invalid")));
#endif
	Escort_hostage_next_plan = 0;
	Escort_route_metadata_dirty = 1;
	Escort_route_last_replan_reason = reason && reason[0] ? reason : "unknown";
}

void escort_route_consume_pending_events(void)
{
	if (!Escort_route_pending_event_mask)
		return;
	Escort_route_pending_event_mask = 0;
	Escort_route_pending_audit_mask = 0;
}

unsigned int escort_route_next_event_generation(unsigned int generation)
{
	generation++;
	return generation ? generation : 1;
}

unsigned int escort_route_count_event_domains(unsigned int event_mask)
{
	unsigned int count = 0;

	while (event_mask) {
		count += event_mask & 1u;
		event_mask >>= 1;
	}
	return count;
}

void escort_route_enqueue_event_mask(
    unsigned int event_mask,
    int notification,
    int audit)
{
	const unsigned int redundant_mask =
	    (Escort_route_pending_event_mask |
	     Escort_route_deferred_live_event_mask) &
	    event_mask;

	if (!event_mask)
		return;
	/* A resumable certification job reads the current world through its live
	 * view callbacks.  Restarting that job for every wall/trigger notification
	 * can prevent it from ever reaching publication, especially while a door is
	 * opening and reports several related state changes.  Finish the bounded
	 * job, then coalesce everything that arrived meanwhile into one follow-up
	 * pass.  The certifier rechecks completed actions before publishing, so this
	 * does not preserve a switch objective that changed during the scan. */
	if (level_metadata_live_route_work_pending()) {
		if (notification && redundant_mask)
			Escort_route_notification_coalesced_count++;
		Escort_route_redundant_dirty_domain_count +=
		    escort_route_count_event_domains(redundant_mask);
		if (notification && !Escort_route_dirty_notification_time_valid) {
			Escort_route_first_dirty_notification_time = GameTime64;
			Escort_route_dirty_notification_time_valid = 1;
		}
		if (!(Escort_route_deferred_live_event_mask & event_mask))
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_work_delayed_rerun scheduled pending=0x%x deferred=0x%x",
			    event_mask,
			    Escort_route_deferred_live_event_mask | event_mask);
		Escort_route_deferred_live_event_mask |= event_mask;
		return;
	}
	level_metadata_invalidate_live_route_work();
	if (notification && redundant_mask)
		Escort_route_notification_coalesced_count++;
	if (notification && !Escort_route_dirty_notification_time_valid) {
		Escort_route_first_dirty_notification_time = GameTime64;
		Escort_route_dirty_notification_time_valid = 1;
	}
	Escort_route_redundant_dirty_domain_count +=
	    escort_route_count_event_domains(redundant_mask);
	if (audit) {
		Escort_route_pending_audit_mask |= event_mask;
		if (!redundant_mask)
			Escort_route_audit_only_discovery_count++;
	}
	Escort_route_pending_event_mask |= event_mask;
	level_metadata_set_live_work_pending_event_mask(
	    Escort_route_pending_event_mask);
	Escort_route_metadata_dirty = 1;
}

static void escort_route_schedule_deferred_live_events(void)
{
	unsigned int deferred_events;

	if (level_metadata_live_route_work_pending() ||
	    !Escort_route_deferred_live_event_mask)
		return;
	deferred_events = Escort_route_deferred_live_event_mask;
	Escort_route_pending_event_mask |= deferred_events;
	Escort_route_deferred_live_event_mask = 0;
	level_metadata_invalidate_live_route_work();
	level_metadata_set_live_work_pending_event_mask(
	    Escort_route_pending_event_mask);
	Escort_route_metadata_dirty = 1;
	debug_log(
	    DLOG_GUIDEBOT,
	    "route_work_delayed_rerun executed pending=0x%x",
	    deferred_events);
}

int escort_route_has_local_authority(void)
{
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num)
		return 0;
#endif
	return 1;
}

void escort_route_record_event(
    unsigned int event_mask,
    unsigned int *generation,
    int matches_objective)
{
	if (!guidebot_routing_is_enhanced())
		return;
	int local_authority;

#ifdef INTROSPECT_ON
	if (Escort_route_notifications_suppressed)
		return;
#endif
	if (generation)
		*generation = escort_route_next_event_generation(*generation);
	Escort_route_event_notification_count++;
	local_authority = escort_route_has_local_authority();
	if (!local_authority)
		Escort_route_ignored_nonowner_event_count++;
	if (!escort_route_event_should_dirty(
	        local_authority,
	        Escort_route_goal.active ||
	            (Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED &&
	             Escort_unexplored_route_target.active),
	        Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED,
	        event_mask,
	        matches_objective))
		return;
	escort_route_enqueue_event_mask(event_mask, 1, 0);
}

unsigned int escort_route_audit_event_mask(int domain)
{
	switch (domain) {
		case ROUTE_SNAPSHOT_DOMAIN_PROGRESSION:
			return ESCORT_ROUTE_EVENT_OBJECT |
			       ESCORT_ROUTE_EVENT_REACTOR;
		case ROUTE_SNAPSHOT_DOMAIN_NAVIGATION:
			return ESCORT_ROUTE_EVENT_WALL;
		case ROUTE_SNAPSHOT_DOMAIN_TRIGGERS:
			return ESCORT_ROUTE_EVENT_TRIGGER;
		case ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS:
			return ESCORT_ROUTE_EVENT_OBJECT;
		case ROUTE_SNAPSHOT_DOMAIN_AUTOMAP:
			return ESCORT_ROUTE_EVENT_AUTOMAP;
		default: return 0;
	}
}

unsigned int escort_route_certificate_event_mask(void)
{
	switch (Escort_route_goal.objective_kind) {
		case LEVEL_METADATA_ROUTE_TRIGGER:
			return ESCORT_ROUTE_EVENT_TRIGGER |
			       ESCORT_ROUTE_EVENT_WALL;
		case LEVEL_METADATA_ROUTE_HIDDEN_DOOR:
		case LEVEL_METADATA_ROUTE_BLASTABLE_WALL:
			return ESCORT_ROUTE_EVENT_WALL;
		case LEVEL_METADATA_ROUTE_KEY:
		case LEVEL_METADATA_ROUTE_BOSS:
			return ESCORT_ROUTE_EVENT_OBJECT;
		case LEVEL_METADATA_ROUTE_REACTOR:
			return ESCORT_ROUTE_EVENT_OBJECT |
			       ESCORT_ROUTE_EVENT_REACTOR;
		case LEVEL_METADATA_ROUTE_EXIT:
			return ESCORT_ROUTE_EVENT_REACTOR |
			       ESCORT_ROUTE_EVENT_WALL;
		default: return ESCORT_ROUTE_EVENT_WALL;
	}
}

void escort_route_run_staggered_audit(void)
{
	static const unsigned char domains[] = {
		ROUTE_SNAPSHOT_DOMAIN_PROGRESSION,
		ROUTE_SNAPSHOT_DOMAIN_NAVIGATION,
		ROUTE_SNAPSHOT_DOMAIN_TRIGGERS,
		ROUTE_SNAPSHOT_DOMAIN_PROGRESSION_OBJECTS,
		ROUTE_SNAPSHOT_DOMAIN_AUTOMAP
	};
	unsigned int work_units = 0;
	unsigned int event_mask;
	int domain;
	int changed;

	if (GameTime64 < Escort_route_audit_next_time &&
	    Escort_route_audit_next_time - GameTime64 < F1_0 * 2)
		return;
	Escort_route_audit_next_time = GameTime64 + F1_0 / 4;
	domain = domains[Escort_route_audit_domain_cursor %
	                 (sizeof(domains) / sizeof(domains[0]))];
	Escort_route_audit_domain_cursor++;
	if (domain == ROUTE_SNAPSHOT_DOMAIN_AUTOMAP &&
	    Escort_route_target_mode != ESCORT_ROUTE_TARGET_UNEXPLORED)
		return;
	changed = level_metadata_route_audit_domain(
	    Buddy_objnum, domain, &work_units);
	if (changed < 0)
		return;
	Escort_route_audit_check_count++;
	Escort_route_audit_work_total += work_units;
	if (work_units > Escort_route_audit_work_max)
		Escort_route_audit_work_max = work_units;
	if (!changed)
		return;
	event_mask = escort_route_audit_event_mask(domain);
	escort_route_enqueue_event_mask(event_mask, 0, 1);
	Escort_route_audit_discovery_count++;
}

void escort_route_sync_target_mode(void)
{
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player == Player_num)
		multi_send_escort_owner(Escort_owner_player);
#endif
}

static int escort_valid_wall(int wall_num)
{
	return wall_num >= 0 && wall_num < Num_walls;
}

static void escort_route_goal_initialize(escort_route_goal *goal)
{
	memset(goal, 0, sizeof(*goal));
	goal->target_seg = -1;
	goal->objective_kind = -1;
	goal->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_NONE;
	goal->objective_seg = -1;
	goal->objective_side = -1;
	goal->objective_wall = -1;
	goal->objective_trigger = -1;
	goal->objective_object = -1;
	goal->objective_key_index = -1;
	goal->guidance_mode = ESCORT_ROUTE_GUIDANCE_NONE;
	goal->guidance_seg = -1;
	goal->frontier_player_openable_door = 0;
}

static void escort_route_consume_cache_improvement(void)
{
	if (Escort_route_cache_improvement_pending) {
		Escort_route_cache_improvement_pending = 0;
		Escort_route_metadata_dirty = 1;
		Escort_route_last_replan_reason = "cache_ready";
	}
}

void escort_route_clear_goal(void)
{
	Escort_request_restore_pending = 0;
	Escort_recess.state = 0;
	guidebot_recess_path_cancel();
	Escort_transfer.wall = -1;
	level_metadata_set_companion_transport_step(-1, NULL, -1);
	Escort_hostage_object = -1;
	Escort_hostage_signature = -1;
	Escort_hostage_next_plan = 0;
	guidebot_cancel_goal_search(&Escort_request_search);
	Escort_request_status = -1;
	Escort_request_dirty = 0;
	Escort_station_closing = -1;
	Escort_objects.extended = 0;
	Escort_objects.goal = 0;
	Escort_objects.from_player = 0;
	Escort_objects.guided_source = Escort_objects.guided_next = -1;
	Escort_objects.reactor_selected = 0;
	Escort_objects.has_repair = 0;
	Escort_objects.definition_carriers = 0;
	Escort_objects.preferred = 0;
	Escort_objects.next = Escort_objects.selected = -1;
	Escort_objects.phoenix_owner = -1;
	escort_route_consume_cache_improvement();
	Escort_route_goal_request_pending = 0;
	escort_route_goal_initialize(&Escort_route_goal);
}

void escort_route_restore_object_request(void)
{
	if (!guidebot_routing_is_enhanced() || !Escort_route_goal.active ||
	    !escort_route_is_object_request(Escort_special_goal) || !escort_route_has_local_authority())
		return;
	const int activation = Escort_route_goal.activation_kind;
	const int remote_door = activation == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR &&
	                        Escort_route_goal.objective_wall >= 0 &&
	                        Escort_route_goal.target_seg != Escort_route_goal.objective_seg;
	if (!Escort_route_goal.requires_guided_missile && !remote_door &&
	    activation != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP)
		return;
	/* The save carries the command and its waypoint path. The live object
	 * index and firing poses for these weapon prerequisites must be rebuilt. */
	escort_route_clear_goal();
	Escort_request_restore_pending = 1;
}

const char *escort_route_goal_label(void)
{
	return Escort_route_goal.label[0] ? Escort_route_goal.label : "route objective";
}

static int escort_route_goal_is_contact(void)
{
	return Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
		   Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER;
}

int escort_route_has_player_contact(void)
{
	return Escort_route_goal.active && Escort_route_goal.player_approach_available && escort_route_goal_is_contact();
}

static int escort_seeking_station(void)
{
	return Escort_special_goal == ESCORT_GOAL_ENERGYCEN ||
	       (Escort_special_goal == ESCORT_GOAL_SHIELD && Escort_objects.has_repair &&
	        ((Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_objects.selected < 0) ||
	         (Escort_objects.next >= Escort_objects.count && !Escort_objects.has_loose && !Escort_objects.carrier_count)));
}

/* A marker can require the same live door checks and prepared
 * switch approaches as a station. The marker number still selects
 * the destination through the object index. */
int escort_fixed_destination(void)
{
	return escort_seeking_station() ||
	       (escort_route_is_marker_request(Escort_special_goal) && Escort_objects.goal == Escort_special_goal);
}

const struct guided_missile_route *escort_get_guided_return_path(void)
{
	return Escort_route_goal.active && Escort_route_goal.requires_guided_missile ?
	       level_metadata_guided_return_path(Escort_route_goal.objective_wall) : NULL;
}

const char *escort_get_route_goal_instruction(void)
{
	if (escort_route_rejoining() && Escort_transfer.wall != ESCORT_PROJECT_PENDING)
		return Escort_transfer.blocked ? "use Warp to Me so I can guide you" : "move clear of the landing so I can follow";
	if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_TRIGGER &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR)
		return escort_route_goal_label();
	if (Escort_route_goal.requires_vulcan && ConsoleObject &&
	    ConsoleObject->segnum == Escort_route_goal.objective_seg)
		return "shoot the blastable wall with Vulcan";
	if (Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_OBJECT_REMOVAL ||
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING)
		return escort_route_goal_label();
	if (Escort_route_goal.guidance_mode == ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT &&
	    Escort_route_goal.frontier_player_openable_door)
		return "follow me, then open the door";
	if (Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER &&
	    ConsoleObject && Escort_route_goal.guidance_seg == ConsoleObject->segnum)
		return "I can't find a clear approach to the marked switch";
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT &&
	    Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_EXIT &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_NONE &&
	    escort_valid_wall(Escort_route_goal.objective_wall) &&
	    (Walls[Escort_route_goal.objective_wall].flags & WALL_DOOR_LOCKED))
		return escort_route_goal_label();
	if (Escort_route_goal.wait_for_phoenix_reflector)
		return "wait for the door to close, then fire the Phoenix through the marked grate";
	if (Escort_route_goal.requires_phoenix)
		return "fire the Phoenix through the marked grate";
	if (Escort_route_goal.requires_smart_missile)
		return "follow me, then fire a Smart missile through the marked grate";
	if (escort_get_guided_return_path())
		return "follow the automap route with a guided missile";
	if (Escort_route_goal.requires_guided_missile)
		return "shoot using guided missile";
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    Escort_request_search.remote.flare_switch && Escort_request_search.remote.flare_switch == Escort_route_goal.objective_wall + 1)
		return "follow me, then fire a flare at the marked switch";
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    Escort_request_search.remote.laser_switch && Escort_request_search.remote.laser_switch == Escort_route_goal.objective_wall + 1)
		return "follow me, then fire lasers through the grate at the marked switch";
	if (Escort_route_goal.switch_shot_unconfirmed)
		return "follow me toward the marked switch. I haven't found a clear shot.";
	if (Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_UNEXPLORED)
		return "unexplored";
	if (Escort_route_goal.guidance_mode == ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT &&
	    Escort_route_goal.player_approach_available) {
		if (escort_route_has_player_contact())
			return "fly through the marked opening";
		if (Escort_route_goal.switch_firing_position_available && ConsoleObject &&
		    ConsoleObject->segnum != Escort_route_goal.target_seg)
			return "fly to the marked firing position and shoot the switch";
		return "shoot the marked switch";
	}
	if (Escort_route_goal.guidance_mode ==
	        ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT &&
	    !Escort_route_goal.frontier_player_openable_door)
		return "can't reach it yet; follow me as close as possible";
	switch (Escort_route_goal.activation_kind) {
		case LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE:
			return "watch the marked doorway and fire on the robot when it opens";
		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT:
			if (Escort_route_goal.objective_trigger >= 0)
				return "destroy the marked robot to help open the passage";
			return "destroy the robot to open the passage";
		case LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE:
			return "rescue the marked hostage to help open the passage";
		case LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH:
			return "follow me, find and shoot the marked switch";
		case LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER:
			return "follow me, then fly through the marked opening";
		case LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER:
			return "follow me, then pass through the marked trigger";
		case LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT:
			return "follow me, then fly through the marked teleporter";
		case LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR:
            if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_route_goal.door_requires_shot &&
                Escort_request_search.remote.flare_switch && Escort_request_search.remote.flare_switch == Escort_route_goal.objective_wall + 1)
                return "follow me, then fire a flare at the marked door";
			if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_route_goal.door_requires_shot &&
			    (Escort_request_search.door_laser > 0 || (Escort_request_search.remote.laser_switch &&
			     Escort_request_search.remote.laser_switch == Escort_route_goal.objective_wall + 1)))
				return "follow me, then shoot the marked door with lasers";
			if (Escort_route_goal.guidance_mode == ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA)
				return "follow me, then shoot the marked door";
			return "follow me, then open the marked hidden door";
		case LEVEL_METADATA_ROUTE_ACTIVATION_FIRE_REACTOR_MISSILE:
			return escort_route_goal_label();
		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR:
			if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN)
				return "destroy the reactor to open the route";
			if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT && Escort_route_goal.target_seg >= 0 &&
			    Escort_route_goal.target_seg != Escort_route_goal.objective_seg)
				return "follow me, then shoot the reactor";
			return "destroy the reactor";
		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS:
			return "destroy the boss";
		case LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT:
			return "enter the exit";
		case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL:
			if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_request_search.guided_selected &&
			    Escort_request_search.remote.grille_laser > 0)
				return "follow me, then shoot the blastable wall with lasers";
			return Escort_route_goal.requires_vulcan ? "shoot the blastable wall with Vulcan" : "shoot the blastable wall";
		default:
			return escort_route_goal_label();
	}
}

int escort_route_select_next_goal(escort_route_goal *candidate, int *selected_index);
void escort_route_refresh_metadata(void);
void escort_route_monitor_completion(void);
int escort_valid_segment(int segnum);
static int escort_route_goal_semantic_equal(
	const escort_route_goal *left,
	const escort_route_goal *right);

int escort_get_route_goal_active(void)
{
	return Escort_route_goal.active;
}

int escort_get_route_goal_seg(void)
{
	return Escort_route_goal.active ? Escort_route_goal.target_seg : -1;
}

int escort_get_route_goal_side(void)
{
	if (!Escort_route_goal.active ||
	    Escort_route_goal.target_seg != Escort_route_goal.objective_seg)
		return -1;
	return Escort_route_goal.objective_side;
}

int escort_get_route_goal_wall(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_wall : -1;
}

int escort_get_route_goal_trigger(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_trigger : -1;
}

int escort_get_route_goal_objective_kind(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_kind : -1;
}

int escort_get_route_goal_activation_kind(void)
{
	return Escort_route_goal.active ? Escort_route_goal.activation_kind : LEVEL_METADATA_ROUTE_ACTIVATION_NONE;
}

int escort_get_route_goal_objective_seg(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_seg : -1;
}

int escort_get_route_goal_objective_side(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_side : -1;
}

int escort_get_route_goal_objective_wall(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_wall : -1;
}

int escort_get_route_goal_objective_trigger(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_trigger : -1;
}

int escort_get_route_goal_objective_object(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_object : -1;
}

int escort_get_route_goal_objective_key_index(void)
{
	return Escort_route_goal.active ? Escort_route_goal.objective_key_index : -1;
}

int escort_get_route_goal_guidance_mode(void)
{
	return Escort_route_goal.active ? Escort_route_goal.guidance_mode : ESCORT_ROUTE_GUIDANCE_NONE;
}

int escort_get_route_goal_guidance_seg(void)
{
	/* The escort can stop short of a firing stance the ship can reach. */
	if (escort_route_rejoining() || escort_route_has_player_contact() ||
	    (Escort_route_goal.active && Escort_route_goal.player_approach_available &&
	     Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	     Escort_route_goal.switch_firing_position_available && !Escort_route_goal.switch_shot_unconfirmed))
		return Escort_route_goal.target_seg;
	return Escort_route_goal.active ? Escort_route_goal.guidance_seg : -1;
}

int escort_get_route_goal_guidance_side(void)
{
	if (escort_route_has_player_contact())
		return Escort_route_goal.objective_side;
	if (!Escort_route_goal.active ||
	    Escort_route_goal.guidance_seg != Escort_route_goal.objective_seg)
		return -1;
	return Escort_route_goal.objective_side;
}

int escort_get_route_goal_frontier_player_openable_door(void)
{
	return Escort_route_goal.active ?
	           Escort_route_goal.frontier_player_openable_door :
	           0;
}

int escort_get_route_goal_path_endpoint_seg(void)
{
	ai_static *aip;

	if (!Escort_route_goal.active || !escort_is_companion_object(Buddy_objnum))
		return -1;
	aip = &Objects[Buddy_objnum].ctype.ai_info;
	if (aip->hide_index < 0 || aip->path_length <= 0 ||
	    aip->hide_index + aip->path_length > MAX_POINT_SEGS)
		return -1;
	return Point_segs[aip->hide_index + aip->path_length - 1].segnum;
}

#ifdef INTROSPECT_ON
static int escort_path_points_match(const point_seg *ordinary, int ordinary_length,
	const point_seg *route, int route_length, int *first_mismatch)
{
	int i;

	*first_mismatch = -1;
	if (ordinary_length != route_length) {
		*first_mismatch = ordinary_length < route_length ? ordinary_length : route_length;
		return 0;
	}
	for (i = 0; i < ordinary_length; ++i) {
		if (ordinary[i].segnum == route[i].segnum &&
		    ordinary[i].point.x == route[i].point.x &&
		    ordinary[i].point.y == route[i].point.y &&
		    ordinary[i].point.z == route[i].point.z)
			continue;
		*first_mismatch = i;
		return 0;
	}
	return 1;
}

static void escort_path_parity_capture_robot_paths(void)
{
	int i;

	for (i = 0; i <= Highest_object_index; ++i)
		Escort_path_parity_saved_path_lengths[i] =
		    Objects[i].type == OBJ_ROBOT && Objects[i].control_type == CT_AI ?
		        Objects[i].ctype.ai_info.path_length : -1;
}

static void escort_path_parity_restore_robot_paths(void)
{
	int i;

	for (i = 0; i <= Highest_object_index; ++i)
		if (Escort_path_parity_saved_path_lengths[i] >= 0 &&
		    Objects[i].type == OBJ_ROBOT && Objects[i].control_type == CT_AI)
			Objects[i].ctype.ai_info.path_length =
			    Escort_path_parity_saved_path_lengths[i];
}

int escort_debug_compare_route_path(void)
{
	object *objp;
	ai_static *aip;
	ai_local *ailp;
	ai_static saved_aip;
	ai_local saved_ailp;
	escort_route_goal saved_route_goal;
	unsigned int rng_before, rng_calls_before;
	unsigned int rng_restored;
	unsigned int ordinary_rng_calls_after, route_rng_calls_after;
	short ordinary_length = 0, route_length = 0;
	int ordinary_mode_after, ordinary_cur_path_after, ordinary_path_length_after;
	int ordinary_hide_index_after, ordinary_path_dir_after, ordinary_goal_segment_after;
	int route_mode_after, route_cur_path_after, route_path_length_after;
	int route_hide_index_after, route_path_dir_after, route_goal_segment_after;
	int points_match;

	memset(&Escort_path_parity_result, 0, sizeof(Escort_path_parity_result));
	Escort_path_parity_result.first_mismatch = -1;
	Escort_path_parity_result.first_passability_segment = -1;
	Escort_path_parity_result.first_passability_side = -1;
	Escort_path_parity_result.first_passability_wall = -1;
	if (!Escort_route_goal.active || !escort_is_companion_object(Buddy_objnum) ||
	    !escort_valid_segment(Escort_route_goal.target_seg) ||
	    !d_rand_get_state(&rng_before))
		return 0;

	objp = &Objects[Buddy_objnum];
	aip = &objp->ctype.ai_info;
	ailp = &Ai_local_info[Buddy_objnum];
	saved_aip = *aip;
	saved_ailp = *ailp;
	saved_route_goal = Escort_route_goal;
	escort_path_parity_capture_robot_paths();
	rng_calls_before = d_rand_get_call_count();
	ailp->goal_segment = saved_route_goal.target_seg;

	escort_route_clear_goal();
	/* These probes write to dedicated scratch buffers, not Point_segs.  Safety
	 * insertion assumes its output belongs to the global Point_segs pool and
	 * may reset every live AI path when given an external buffer. */
	Escort_path_parity_result.ordinary_result = create_path_points(
	    objp, objp->segnum, saved_route_goal.target_seg,
	    Escort_path_parity_ordinary, &ordinary_length,
	    Max_escort_length, 1, 0, -1);
	d_rand_get_state(&Escort_path_parity_result.ordinary_rng_state);
	ordinary_rng_calls_after = d_rand_get_call_count();
	ordinary_mode_after = ailp->mode;
	ordinary_cur_path_after = aip->cur_path_index;
	ordinary_path_length_after = aip->path_length;
	ordinary_hide_index_after = aip->hide_index;
	ordinary_path_dir_after = aip->PATH_DIR;
	ordinary_goal_segment_after = ailp->goal_segment;

	d_rand_set_state(rng_before);
	d_rand_set_call_count(rng_calls_before);
	escort_path_parity_restore_robot_paths();
	*aip = saved_aip;
	*ailp = saved_ailp;
	ailp->goal_segment = saved_route_goal.target_seg;
	Escort_route_goal = saved_route_goal;
	Escort_path_parity_result.route_result = create_guidebot_route_path_points(
	    objp, objp->segnum, saved_route_goal.target_seg,
	    Escort_path_parity_route, &route_length,
	    Max_escort_length, 1, 0);
	d_rand_get_state(&Escort_path_parity_result.route_rng_state);
	route_rng_calls_after = d_rand_get_call_count();
	route_mode_after = ailp->mode;
	route_cur_path_after = aip->cur_path_index;
	route_path_length_after = aip->path_length;
	route_hide_index_after = aip->hide_index;
	route_path_dir_after = aip->PATH_DIR;
	route_goal_segment_after = ailp->goal_segment;

	/* Android/host automation diagnostics: different traversable side sets can
	 * consume different BFS random rolls even when the final path is identical */
	Escort_route_goal.active = 0;
	for (int segnum = 0; segnum <= Highest_segment_index; ++segnum) {
		segment *segp = &Segments[segnum];
		for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
			if (!IS_CHILD(segp->children[side]))
				continue;
			const int ordinary = !!((WALL_IS_DOORWAY(segp, side) & WID_FLY_FLAG) ||
			    ai_door_is_openable(objp, segp, side));
			const int route = !!level_metadata_guidebot_side_passable_current(segnum, side);
			if (ordinary == route)
				continue;
			if (!Escort_path_parity_result.passability_difference_count) {
				Escort_path_parity_result.first_passability_segment = segnum;
				Escort_path_parity_result.first_passability_side = side;
				Escort_path_parity_result.first_passability_wall = segp->sides[side].wall_num;
				Escort_path_parity_result.first_ordinary_passable = ordinary;
				Escort_path_parity_result.first_route_passable = route;
			}
			++Escort_path_parity_result.passability_difference_count;
		}
	}

	d_rand_set_state(rng_before);
	d_rand_set_call_count(rng_calls_before);
	escort_path_parity_restore_robot_paths();
	*aip = saved_aip;
	*ailp = saved_ailp;
	Escort_route_goal = saved_route_goal;

	Escort_path_parity_result.valid = 1;
	Escort_path_parity_result.start_seg = objp->segnum;
	Escort_path_parity_result.goal_seg = saved_route_goal.target_seg;
	Escort_path_parity_result.ordinary_length = ordinary_length;
	Escort_path_parity_result.route_length = route_length;
	Escort_path_parity_result.ordinary_rng_calls = ordinary_rng_calls_after - rng_calls_before;
	Escort_path_parity_result.route_rng_calls = route_rng_calls_after - rng_calls_before;
	Escort_path_parity_result.ai_state_match =
	    ordinary_mode_after == route_mode_after &&
	    ordinary_cur_path_after == route_cur_path_after &&
	    ordinary_path_length_after == route_path_length_after &&
	    ordinary_hide_index_after == route_hide_index_after &&
	    ordinary_path_dir_after == route_path_dir_after &&
	    ordinary_goal_segment_after == route_goal_segment_after;
	d_rand_get_state(&rng_restored);
	Escort_path_parity_result.restored_state_match =
	    aip->cur_path_index == saved_aip.cur_path_index &&
	    aip->path_length == saved_aip.path_length &&
	    aip->hide_index == saved_aip.hide_index &&
	    aip->PATH_DIR == saved_aip.PATH_DIR &&
	    ailp->mode == saved_ailp.mode &&
	    ailp->goal_segment == saved_ailp.goal_segment &&
	    Escort_route_goal.active == saved_route_goal.active &&
	    Escort_route_goal.target_seg == saved_route_goal.target_seg &&
	    Escort_route_goal.objective_kind == saved_route_goal.objective_kind &&
	    Escort_route_goal.objective_wall == saved_route_goal.objective_wall &&
	    rng_restored == rng_before &&
	    d_rand_get_call_count() == rng_calls_before;
	points_match = escort_path_points_match(
	    Escort_path_parity_ordinary, ordinary_length,
	    Escort_path_parity_route, route_length,
	    &Escort_path_parity_result.first_mismatch);
	Escort_path_parity_result.match =
	    points_match && Escort_path_parity_result.ai_state_match &&
	    Escort_path_parity_result.restored_state_match &&
	    Escort_path_parity_result.ordinary_result == Escort_path_parity_result.route_result &&
	    Escort_path_parity_result.ordinary_rng_state == Escort_path_parity_result.route_rng_state &&
	    Escort_path_parity_result.ordinary_rng_calls == Escort_path_parity_result.route_rng_calls;
	return Escort_path_parity_result.match;
}

void escort_get_path_parity_result(escort_path_parity_result *result)
{
	if (result)
		*result = Escort_path_parity_result;
}
#endif

int escort_get_route_target_mode(void)
{
	return Escort_route_target_mode;
}

const char *escort_get_route_last_replan_reason(void)
{
	return Escort_route_last_replan_reason;
}

unsigned int escort_get_route_metadata_rescan_count(void)
{
	return Escort_route_metadata_rescan_count;
}

unsigned int escort_get_route_guidance_full_search_count(void)
{
	return Escort_route_guidance_full_search_count;
}

int escort_get_route_avoid_seg(void)
{
	return Escort_route_avoid_seg;
}

int escort_get_route_avoid_seg2(void)
{
	return Escort_route_avoid_seg2;
}

unsigned int escort_get_route_stall_recovery_count(void)
{
	return Escort_route_stall_recovery_count;
}

unsigned int escort_get_route_ignored_nonowner_key_change_count(void)
{
	return Escort_route_ignored_nonowner_key_change_count;
}

unsigned int escort_get_route_boss_move_invalidation_count(void)
{
	return Escort_route_boss_move_invalidation_count;
}

unsigned int escort_get_route_wall_generation(void)
{
	return Escort_route_wall_generation;
}

unsigned int escort_get_route_trigger_generation(void)
{
	return Escort_route_trigger_generation;
}

unsigned int escort_get_route_object_generation(void)
{
	return Escort_route_object_generation;
}

unsigned int escort_get_route_reactor_generation(void)
{
	return Escort_route_reactor_generation;
}

unsigned int escort_get_route_automap_generation(void)
{
	return Escort_route_automap_generation;
}

unsigned int escort_get_route_pending_event_mask(void)
{
	return Escort_route_pending_event_mask;
}

unsigned int escort_get_route_event_notification_count(void)
{
	return Escort_route_event_notification_count;
}

unsigned int escort_get_route_notification_coalesced_count(void)
{
	return Escort_route_notification_coalesced_count;
}

unsigned int escort_get_route_redundant_dirty_domain_count(void)
{
	return Escort_route_redundant_dirty_domain_count;
}

unsigned int escort_get_route_event_coalesced_rescan_count(void)
{
	return Escort_route_event_coalesced_rescan_count;
}

unsigned int escort_get_route_publish_latency_sample_count(void)
{
	return Escort_route_publish_latency_sample_count;
}

unsigned int escort_get_route_publish_latency_last_ticks(void)
{
	return Escort_route_publish_latency_last_ticks;
}

unsigned int escort_get_route_publish_latency_max_ticks(void)
{
	return Escort_route_publish_latency_max_ticks;
}

unsigned int escort_get_route_ignored_nonowner_event_count(void)
{
	return Escort_route_ignored_nonowner_event_count;
}

unsigned int escort_get_route_pending_audit_mask(void)
{
	return Escort_route_pending_audit_mask;
}

unsigned int escort_get_route_audit_check_count(void)
{
	return Escort_route_audit_check_count;
}

unsigned int escort_get_route_audit_discovery_count(void)
{
	return Escort_route_audit_discovery_count;
}

unsigned int escort_get_route_audit_only_discovery_count(void)
{
	return Escort_route_audit_only_discovery_count;
}

unsigned int escort_get_route_audit_work_total(void)
{
	return Escort_route_audit_work_total;
}

unsigned int escort_get_route_audit_work_max(void)
{
	return Escort_route_audit_work_max;
}

unsigned int escort_get_route_audit_deferred_count(void)
{
	return Escort_route_audit_deferred_count;
}

unsigned int escort_get_route_certificate_check_count(void)
{
	return Escort_route_certificate_check_count;
}

unsigned int escort_get_route_certificate_failure_count(void)
{
	return Escort_route_certificate_failure_count;
}

unsigned int escort_get_route_certificate_work_total(void)
{
	return Escort_route_certificate_work_total;
}

unsigned int escort_get_route_certificate_work_max(void)
{
	return Escort_route_certificate_work_max;
}

unsigned int escort_get_route_path_retained_count(void)
{
	return Escort_route_path_retained_count;
}

unsigned int escort_get_route_path_replaced_count(void)
{
	return Escort_route_path_replaced_count;
}

unsigned int escort_get_route_invalid_path_stopped_count(void)
{
	return Escort_route_invalid_path_stopped_count;
}

#ifdef INTROSPECT_ON
void escort_set_route_notifications_suppressed(int suppressed)
{
	Escort_route_notifications_suppressed = suppressed != 0;
}

int escort_get_route_notifications_suppressed(void)
{
	return Escort_route_notifications_suppressed;
}

void escort_reset_route_efficiency_counters(void)
{
	Escort_route_metadata_rescan_count = 0;
	Escort_route_guidance_full_search_count = 0;
	Escort_route_event_notification_count = 0;
	Escort_route_notification_coalesced_count = 0;
	Escort_route_redundant_dirty_domain_count = 0;
	Escort_route_event_coalesced_rescan_count = 0;
	Escort_route_publish_latency_sample_count = 0;
	Escort_route_publish_latency_last_ticks = 0;
	Escort_route_publish_latency_max_ticks = 0;
	Escort_route_first_dirty_notification_time = 0;
	Escort_route_dirty_notification_time_valid = 0;
	Escort_route_audit_check_count = 0;
	Escort_route_audit_discovery_count = 0;
	Escort_route_audit_only_discovery_count = 0;
	Escort_route_audit_work_total = 0;
	Escort_route_audit_work_max = 0;
	Escort_route_audit_deferred_count = 0;
	Escort_route_last_audit_rescan_time = 0;
	Escort_route_last_audit_rescan_time_valid = 0;
	Escort_route_certificate_check_count = 0;
	Escort_route_certificate_failure_count = 0;
	Escort_route_certificate_work_total = 0;
	Escort_route_certificate_work_max = 0;
	Escort_route_path_retained_count = 0;
	Escort_route_path_replaced_count = 0;
	Escort_route_invalid_path_stopped_count = 0;
}

void escort_set_route_certificate_checks_suppressed(int suppressed)
{
	Escort_route_certificate_checks_suppressed = suppressed != 0;
}

int escort_get_route_certificate_checks_suppressed(void)
{
	return Escort_route_certificate_checks_suppressed;
}
#endif

void escort_restore_route_target_mode(int target_mode)
{
	escort_route_set_target_mode(
	    target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED ||
	            target_mode == ESCORT_ROUTE_TARGET_EXIT ?
	        target_mode : ESCORT_ROUTE_TARGET_END_OF_LEVEL);
	Escort_route_target_mode_restore_pending = 1;
}

const char *escort_get_route_target_mode_name(void)
{
	return Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED ?
	           "unexplored" :
	       Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT ?
	           "exit" :
	           "end_of_level";
}

int escort_get_unexplored_component_size(void)
{
	return Escort_unexplored_route_target.active ? Escort_unexplored_route_target.component_size : 0;
}

int escort_get_unexplored_target_seg(void)
{
	return Escort_unexplored_route_target.active ? Escort_unexplored_route_target.target_seg : -1;
}

int escort_get_unexplored_waypoint_seg(void)
{
	return Escort_unexplored_route_target.active ? Escort_unexplored_route_target.waypoint_seg : -1;
}

int escort_get_unexplored_direct_reachable(void)
{
	return Escort_unexplored_route_target.active ? Escort_unexplored_route_target.direct_reachable : 0;
}

int escort_get_unexplored_target_visited(void)
{
	return Escort_unexplored_route_target.active &&
	       escort_valid_segment(Escort_unexplored_route_target.target_seg) &&
	       Automap_visited[Escort_unexplored_route_target.target_seg];
}

const char *escort_get_route_goal_label(void)
{
	return Escort_route_goal.active ? escort_route_goal_label() : "";
}

const char *escort_get_route_goal_guidance_mode_name(void)
{
	if (!Escort_route_goal.active)
		return "";
	switch (Escort_route_goal.guidance_mode) {
		case ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE:
			return "reach_objective";
		case ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR:
			return "reach_hidden_door";
		case ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA:
			return "reach_switch_area";
		case ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT:
			return "nearest_progress_point";
		default:
			return "none";
	}
}

int escort_valid_segment(int segnum)
{
	return segnum >= 0 && segnum <= Highest_segment_index;
}

int escort_route_key_powerup_id(int key_index)
{
	switch (key_index) {
		case 0:
			return POW_KEY_BLUE;
		case 1:
			return POW_KEY_RED;
		case 2:
			return POW_KEY_GOLD;
		default:
			return -1;
	}
}

int escort_route_key_flag(int key_index)
{
	switch (key_index) {
		case 0:
			return PLAYER_FLAGS_BLUE_KEY;
		case 1:
			return PLAYER_FLAGS_RED_KEY;
		case 2:
			return PLAYER_FLAGS_GOLD_KEY;
		default:
			return 0;
	}
}

int escort_route_is_marker_request(int goal)
{
	return goal >= ESCORT_GOAL_MARKER1 && goal <= ESCORT_GOAL_MARKER9;
}

/* Use the same physical frontier for direct lookup and path creation.
 * A pickup or hostage needs contact. Even with the key, the player
 * must open the door first. Markers retain their player-assisted path
 * and its directional lock watch. */
int escort_route_direct_side_blocked(guidebot_shaft_list *passages, int room, int side)
{
	/* The indexed search handles adjacent hostage contact without
	 * traversing a narrow portal. Keep markers on their own policy. */
	const int w = Segments[room].sides[side].wall_num;
	if (Escort_special_goal == ESCORT_GOAL_ENERGY || Escort_special_goal == ESCORT_GOAL_SHIELD ||
	    Escort_special_goal == ESCORT_GOAL_HOSTAGE) {
		/* Match the direct lookup even when an intact wall would
		 * provide a shorter route to the selected object. */
		if ((level_metadata_guidebot_side_excludes_hull(room, side) && !guidebot_route_shaft_side(passages, room, side)) ||
		    (w >= 0 && w < Num_walls && Walls[w].type == WALL_BLASTABLE && !(Walls[w].flags & WALL_BLASTED)))
			return 1;
	}
	if (w < 0 || w >= Num_walls || Walls[w].type != WALL_DOOR)
		return 0;
	if (Walls[w].keys != KEY_NONE && escort_route_is_marker_request(Escort_special_goal))
		return 0;
	return !level_metadata_guidebot_side_open_current(room, side);
}

int escort_route_is_object_request(int goal)
{
	return escort_route_is_marker_request(goal) || goal == ESCORT_GOAL_HOSTAGE || goal == ESCORT_GOAL_SHIELD || goal == ESCORT_GOAL_ENERGY;
}

static int escort_requested_powerup_id(int goal)
{
	return goal == ESCORT_GOAL_ENERGY ? POW_ENERGY : POW_SHIELD_BOOST;
}

static int escort_requested_object(void)
{
	return Escort_objects.goal && Escort_special_goal == Escort_objects.goal;
}

int escort_route_request_pending(void)
{
	return !Escort_route_goal.active && (Escort_special_goal == ESCORT_GOAL_ENERGYCEN || escort_requested_object());
}

static int escort_route_watches_request(void)
{
	if (Escort_request_status < 0 || (Escort_special_goal != ESCORT_GOAL_ENERGYCEN && !escort_requested_object()) ||
	    !escort_route_has_local_authority())
		return 0;
#ifdef INTROSPECT_ON
	if (Escort_route_notifications_suppressed)
		return 0;
#endif
	return 1;
}

void escort_route_invalidate_request(void)
{
	if (escort_route_watches_request())
		Escort_request_dirty = 1;
}

/* The player may open an unkeyed door that the companion cannot.
 * A persistent, untriggered pair can safely extend the current order.
 * A timed crossing can close again and needs its own recovery. */
int escort_route_frontier_door(void)
{
	const int room = Escort_route_goal.guidance_seg;
	if (!Escort_route_goal.active || !Escort_route_goal.frontier_player_openable_door ||
	    Escort_route_goal.guidance_mode != ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT ||
	    Escort_route_goal.target_seg == room || Escort_route_goal.player_approach_available ||
	    !escort_valid_segment(room))
		return -1;
	int front = -1;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int w = Segments[room].sides[side].wall_num;
		if (!escort_valid_wall(w) || Walls[w].type != WALL_DOOR)
			continue;
		if (front >= 0 || Walls[w].segnum != room || Walls[w].sidenum != side)
			return -1;
		front = w;
	}
	if (front < 0)
		return -1;
	const int child = Segments[room].children[Walls[front].sidenum];
	if (!escort_valid_segment(child))
		return -1;
	const int side = find_connect_side(&Segments[room], &Segments[child]);
	if (side < 0)
		return -1;
	const int back = Segments[child].sides[side].wall_num;
	if (!escort_valid_wall(back) || Walls[back].segnum != child || Walls[back].sidenum != side ||
	    Walls[back].type != WALL_DOOR)
		return -1;
	for (int i = 0; i < 2; ++i) {
		const wall *w = &Walls[i ? back : front];
		if ((w->keys && w->keys != KEY_NONE) || (w->flags & (WALL_DOOR_LOCKED | WALL_DOOR_AUTO)) ||
		    wall_trigger_index(w->trigger) >= 0)
			return -1;
	}
	return front;
}

/* The objective is unchanged. Queue the physical path through the
 * existing limiter after the wall callback has updated both faces. */
static void escort_continue_from_frontier(int wall_num)
{
#ifdef INTROSPECT_ON
	if (Escort_route_notifications_suppressed)
		return;
#endif
	if (!Escort_route_goal.frontier_player_openable_door || (Game_mode & GM_MULTI) ||
	    Escort_route_target_mode != ESCORT_ROUTE_TARGET_EXIT || Escort_special_goal != ESCORT_GOAL_UNSPECIFIED ||
	    !guidebot_routing_is_enhanced() || !escort_is_companion_object(Buddy_objnum) ||
	    Ai_local_info[Buddy_objnum].mode != AIM_GOTO_OBJECT || !escort_valid_wall(wall_num) ||
	    !(Walls[wall_num].flags & WALL_DOOR_OPENED) || wall_num != escort_route_frontier_door())
		return;
	escort_route_path_recalc_sync_goal();
	if (Escort_route_path_recalc_pending)
		return;
	Escort_route_path_recalc_pending = 1;
	Escort_route_path_recalc_requested_time = Escort_route_path_recalc_due_time = GameTime64;
}

/* An opening door can hide a switch until it admits passage. The
 * opening event already handled existing guidance. Wake an unfinished
 * request only if it encountered this door before the midpoint. */
void escort_route_note_door_opened(int wall_num)
{
	level_metadata_request_transits()->num_segments = 0;
	escort_continue_from_frontier(wall_num);
	if (Escort_request_status != GUIDEBOT_ROUTE_CERTIFIER_VALID && wall_num >= 0 && wall_num < Num_walls &&
	    wall_num < LEVEL_METADATA_MAX_WALLS && Escort_request_search.observed_wall[wall_num])
		escort_route_invalidate_request();
}

/* Recheck one selected pose against live textures. A missing view or
 * position gives no evidence that a previously valid shot changed. */
static int escort_switch_ray_clear(int source, int room)
{
	const level_metadata_scan_view *view = level_metadata_route_view_current(Buddy_objnum);
	if (!view || !view->live_switch_center_hit)
		return -1;
	int center[3];
	const int *position = guidebot_goal_switch_position(&Escort_request_search, source, room);
	if (!position && !view->segment_center(view->user, room, center))
		return -1;
	const int separate = view->route_recovery_collision_budget && view->route_recovery_collision_budget(view->user, 1);
	const int clear = view->live_switch_center_hit(view->user, room, position ? position : center, source,
	                                               Escort_request_search.observed_wall);
	if (separate)
		view->route_recovery_collision_budget(view->user, 0);
	return clear;
}

/* Losing passage can precede the last transparent frame of a sliding
 * door. If an instruction survived that frame, recheck the selected
 * switch ray once the observed keyed or hidden door has closed. */
static int escort_switch_covered_after_closing(int wall_num)
{
	const int source = Escort_route_goal.objective_wall;
	const int room = Escort_route_goal.target_seg;
	if (Escort_request_dirty || !escort_route_watches_request() ||
	    wall_num < 0 || wall_num >= Num_walls || wall_num >= LEVEL_METADATA_MAX_WALLS ||
	    !Escort_request_search.observed_wall[wall_num])
		return 0;
	const int key = Walls[wall_num].keys;
	const int clip = Walls[wall_num].clip_num;
	/* A missed hidden face can still admit a switch ray,
	 * including from the door's own room. */
	const int missed = escort_requested_object() && guidebot_goal_missed_face(&Escort_request_search, wall_num);
	const int hidden = (Escort_request_search.alcove_shot || missed) && key == KEY_NONE && clip >= 0 && clip < Num_wall_anims &&
	                   (WallAnims[clip].flags & WCF_HIDDEN);
	/* A remote center ray may pass through an intermediate
	 * door until its last transparent frame. Only recheck an
	 * observed closure for the current center instruction. */
	if (escort_requested_object() && Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID &&
	    Escort_route_goal.active && Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    escort_valid_wall(source) && escort_valid_segment(room) &&
	    Escort_request_search.remote_approach[source] == room + 1 &&
	    !guidebot_goal_switch_position(&Escort_request_search, source, room))
		return escort_switch_ray_clear(source, room) == 0;
	if (!hidden && (!Escort_request_search.switch_door || (key != KEY_BLUE && key != KEY_RED && key != KEY_GOLD)))
		return 0;
	if (Escort_request_status != GUIDEBOT_ROUTE_CERTIFIER_VALID)
		return Escort_request_search.remote.count > 0;
	if (!Escort_route_goal.active || Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH ||
	    !escort_valid_wall(source) || !escort_valid_segment(room) ||
	    Escort_request_search.remote_approach[source] != room + 1)
		return 0;
	if (hidden && Walls[wall_num].segnum != Walls[source].segnum && !(missed && Walls[wall_num].segnum == room)) {
		const int entry = Walls[wall_num].segnum, side = Walls[wall_num].sidenum;
		if (!escort_valid_segment(entry) || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
		    Segments[entry].children[side] != Walls[source].segnum)
			return 0;
	}
	return escort_switch_ray_clear(source, room) == 0;
}

/* A closing door can block travel while the center of its
 * texture is still transparent. Retry only a missed contact on that
 * face. Keep an already valid alternative. The final texture does
 * not affect hull transit, which changed at the closing midpoint. */
void escort_route_note_door_closed(int wall_num)
{
	if (escort_switch_covered_after_closing(wall_num)) {
		escort_route_invalidate_request();
		return;
	}
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID || wall_num >= Num_walls ||
	    !guidebot_goal_missed_face(&Escort_request_search, wall_num))
		return;
	const int clip = Walls[wall_num].clip_num;
	if ((clip >= 0 && clip < Num_wall_anims && (WallAnims[clip].flags & WCF_HIDDEN)) ||
	    Escort_request_search.remote_approach[wall_num] == GUIDEBOT_MISSED_REMOTE_DOOR)
		escort_route_invalidate_request();
}

/* A replacement can take several updates or fail outright. Drop the old
 * destination immediately, preserving any trip back to the player. */
void escort_route_release_object_path(void)
{
	if (escort_route_has_local_authority() && escort_is_companion_object(Buddy_objnum) &&
	    Ai_local_info[Buddy_objnum].mode == AIM_GOTO_OBJECT) {
		ai_static *ai = &Objects[Buddy_objnum].ctype.ai_info;
		ai->path_length = 0;
		ai->cur_path_index = 0;
	}
}

static void escort_release_direct_path(void)
{
	Escort_goal_index = -1;
	invalidate_escort_goal();
	escort_goal_message_reset();
	escort_route_release_object_path();
}

static int escort_object_matches_goal(const object *objp, int goal)
{
	if (escort_route_is_marker_request(goal))
		return objp->type == OBJ_MARKER && objp->id == goal - ESCORT_GOAL_MARKER1;
	if (goal == ESCORT_GOAL_HOSTAGE)
		return objp->type == OBJ_HOSTAGE;
	return objp->type == OBJ_POWERUP && objp->id == escort_requested_powerup_id(goal);
}

/* A directly reachable object has no search subscription. */
static int escort_direct_object(void)
{
#ifdef INTROSPECT_ON
	if (Escort_route_notifications_suppressed)
		return 0;
#endif
	if (!escort_route_is_object_request(Escort_special_goal) || escort_requested_object() ||
	    Escort_goal_index < 0 || Escort_goal_index > Highest_object_index ||
	    !guidebot_routing_is_enhanced() || !escort_route_has_local_authority())
		return 0;
	return escort_object_matches_goal(&Objects[Escort_goal_index], Escort_special_goal);
}

static int escort_direct_marker(void)
{
	return escort_route_is_marker_request(Escort_special_goal) && escort_direct_object();
}

/* Only a crossing still ahead in the current direction matters.
 * Inspect the short waypoint list on a door event. */
static int escort_path_crosses_wall(int wall_num)
{
	if (!escort_is_companion_object(Buddy_objnum) || Ai_local_info[Buddy_objnum].mode != AIM_GOTO_OBJECT)
		return 0;
	const int from = Walls[wall_num].segnum, side = Walls[wall_num].sidenum;
	const ai_static *ai = &Objects[Buddy_objnum].ctype.ai_info;
	if (!escort_valid_segment(from) || side < 0 || side >= 6 || ai->hide_index < 0 ||
	    ai->path_length <= 0 || ai->hide_index + ai->path_length > MAX_POINT_SEGS)
		return 0;
	const int to = Segments[from].children[side];
	int previous = Objects[Buddy_objnum].segnum;
	const int step = ai->PATH_DIR < 0 ? -1 : 1;
	for (int i = ai->cur_path_index; i >= 0 && i < ai->path_length; i += step) {
		const int room = Point_segs[ai->hide_index + i].segnum;
		if (previous == from && room == to)
			return 1;
		previous = room;
	}
	return 0;
}

static void escort_check_marker_lock(int wall_num)
{
	if (escort_valid_wall(wall_num) && Walls[wall_num].type == WALL_DOOR &&
	    (Walls[wall_num].flags & WALL_DOOR_LOCKED) && escort_direct_marker() && escort_path_crosses_wall(wall_num))
		escort_release_direct_path();
}

/* At the closing midpoint the door blocks the hull, even if
 * the animation has not yet reached its last frame. */
static int escort_hidden_door_closing(int wall_num)
{
	if (!escort_valid_wall(wall_num))
		return 0;
	const wall *w = &Walls[wall_num];
	const int clip = w->clip_num;
	return w->type == WALL_DOOR && w->state == WALL_DOOR_CLOSING &&
	       (w->flags & (WALL_DOOR_AUTO | WALL_DOOR_LOCKED | WALL_DOOR_OPENED)) == WALL_DOOR_AUTO &&
	       clip >= 0 && clip < Num_wall_anims && (WallAnims[clip].flags & WCF_HIDDEN);
}

/* Station searches also wait for the final texture. */
static int escort_station_door_closing(int wall_num)
{
	return escort_hidden_door_closing(wall_num) && Walls[wall_num].keys == KEY_NONE;
}

static void escort_route_record_wall_change(int wall_num)
{
	level_metadata_request_transits()->num_segments = 0;
	int matches_objective = Escort_route_goal.active && wall_num >= 0 &&
	                        wall_num == Escort_route_goal.objective_wall;
	/* The next instruction can already point beyond a hidden door
	 * when it closes again. Reconsider the order on loss of passage
	 * without waiting for the periodic navigation audit. The player
	 * can also open a door whose key field is zero. */
	if (!matches_objective && Escort_route_goal.active && !(Game_mode & GM_MULTI) &&
	    Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT && Escort_special_goal == ESCORT_GOAL_UNSPECIFIED &&
	    escort_hidden_door_closing(wall_num) &&
	    (Walls[wall_num].keys == KEY_NONE || !Walls[wall_num].keys) && escort_path_crosses_wall(wall_num))
		matches_objective = 1;
	escort_route_record_event(
	    ESCORT_ROUTE_EVENT_WALL,
	    &Escort_route_wall_generation,
	    matches_objective);
}

void escort_route_notify_wall_changed(int wall_num)
{
	escort_check_marker_lock(wall_num);
	if (wall_num >= 0 && wall_num < LEVEL_METADATA_MAX_WALLS && Escort_request_search.observed_wall[wall_num]) {
		if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID &&
		    escort_station_door_closing(wall_num))
			Escort_station_closing = wall_num;
		escort_route_invalidate_request();
	}
	escort_route_record_wall_change(wall_num);
}

static int escort_request_wall(int wall_num)
{
	return escort_valid_wall(wall_num) && wall_num < LEVEL_METADATA_MAX_WALLS;
}

static int escort_request_room_reachable(int room);

/* A countdown link was already traversable for this search. Keep the
 * complete path to a different switch only if its shot still clears.
 * An automatic back face can settle after its permanent front. */
static int escort_keep_countdown_switch(int wall_num, int opposite)
{
	const int link = Walls[wall_num].state == WALL_DOOR_OPEN ? wall_num : opposite;
	const int source = Escort_route_goal.objective_wall;
	const int room = Escort_route_goal.target_seg;
	if (!Escort_request_search.observed_reactor || Escort_request_search.waiting_for_opening ||
	    Walls[link].state != WALL_DOOR_OPEN || (Walls[link].flags & WALL_DOOR_AUTO) ||
	    (Walls[opposite].state != WALL_DOOR_OPENING && Walls[opposite].state != WALL_DOOR_OPEN &&
	     Walls[opposite].state != WALL_DOOR_WAITING) ||
	    !Escort_request_search.observed_wall[wall_num] || !Escort_request_search.observed_wall[opposite] ||
	    Walls[wall_num].trigger >= 0 || Walls[opposite].trigger >= 0 ||
	    Walls[wall_num].keys != KEY_NONE || Walls[opposite].keys != KEY_NONE ||
	    !escort_request_room_reachable(Walls[wall_num].segnum) || !escort_request_room_reachable(Walls[opposite].segnum) ||
	    room != Walls[source].segnum || Escort_request_search.remote_approach[source] ||
	    !escort_request_room_reachable(room) || escort_get_route_goal_path_endpoint_seg() != room)
		return 0;
	/* A newly exposed route could lead to a different station. */
	int centers = 0;
	for (int i = 0; i < Num_fuelcenters; ++i)
		if (Station[i].Type == SEGMENT_IS_FUELCEN && ++centers > 1)
			return 0;
	if (centers != 1)
		return 0;
	const level_metadata_scan_view *view = level_metadata_route_view_current(Buddy_objnum);
	return view && view->initial_control_center_destroyed && view->side_is_control_center_link &&
	       view->side_is_control_center_link(view->user, Walls[link].segnum, Walls[link].sidenum) &&
	       escort_switch_ray_clear(source, room) == 1;
}

/* A keyed automatic door may finish opening after the object
 * search has already crossed it. Reuse only a still-clear switch
 * shot with both sides and the firing room in the accessible region. */
static int escort_keep_keyed_switch(int front, int back, int source, int room)
{
	const int key = Walls[front].keys;
	const int flag = key == KEY_BLUE ? PLAYER_FLAGS_BLUE_KEY :
	                 key == KEY_RED ? PLAYER_FLAGS_RED_KEY :
	                 key == KEY_GOLD ? PLAYER_FLAGS_GOLD_KEY : 0;
	if (!(Players[Player_num].flags & flag) || Walls[back].keys != key ||
	    Escort_request_search.waiting_for_opening || !escort_request_room_reachable(room))
		return 0;
	for (int i = 0; i < 2; ++i) {
		const int wall = i ? back : front;
		const int flags = WALL_DOOR_AUTO | WALL_DOOR_OPENED;
		if (Walls[wall].type != WALL_DOOR || Walls[wall].trigger >= 0 ||
		    (Walls[wall].flags & (flags | WALL_DOOR_LOCKED)) != flags ||
		    (Walls[wall].state != WALL_DOOR_OPENING && Walls[wall].state != WALL_DOOR_WAITING) ||
		    !Escort_request_search.observed_wall[wall] || !escort_request_room_reachable(Walls[wall].segnum))
			return 0;
	}
	return escort_switch_ray_clear(source, room) == 1;
}

/* The last frame of an already passable automatic door can leave a
 * different contact or a nearby switch usable. */
static int escort_keep_opening_goal(int wall_num, int opposite)
{
	const int source = Escort_route_goal.objective_wall;
	if (Escort_request_status != GUIDEBOT_ROUTE_CERTIFIER_VALID || Escort_request_dirty || !Escort_route_goal.active ||
	    source == wall_num || source == opposite || wall_num == opposite ||
	    !escort_request_wall(source) || !escort_request_wall(wall_num) || !escort_request_wall(opposite) ||
	    Walls[opposite].type != WALL_DOOR || !(Walls[opposite].flags & WALL_DOOR_OPENED))
		return 0;
	if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH)
		return escort_keep_countdown_switch(wall_num, opposite);
	if (Walls[wall_num].state == WALL_DOOR_OPEN)
		return 0;
	if (escort_fixed_destination())
		return escort_route_goal_is_contact() && Escort_request_search.contact_action[source] == 1 &&
		       Escort_request_search.contact_action[wall_num] == 1 && Escort_request_search.contact_action[opposite] == 1;
	/* An object command must have reached the firing room at the
	 * opening itself and its shot must still clear from that pose. */
	const int room = Escort_route_goal.target_seg;
	if (!escort_requested_object() || Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH)
		return 0;
	if (Walls[wall_num].keys != KEY_NONE)
		return escort_keep_keyed_switch(wall_num, opposite, source, room);
	if (!escort_request_room_reachable(room) || !Escort_request_search.observed_wall[wall_num] ||
	    (room != Walls[wall_num].segnum && room != Walls[opposite].segnum))
		return 0;
	const int clip = Walls[wall_num].clip_num;
	if (clip < 0 || clip >= Num_wall_anims || !(WallAnims[clip].flags & WCF_HIDDEN))
		return 0;
	return escort_switch_ray_clear(source, room) == 1;
}

/* Always retain the wall event and forget cached hull transits. */
void escort_route_notify_door_finished_opening(int wall_num, int opposite)
{
	if (escort_keep_opening_goal(wall_num, opposite))
		escort_route_record_wall_change(wall_num);
	else
		escort_route_notify_wall_changed(wall_num);
}

/* Arming a delayed switch changes its availability without activating it.
 * Only an active search observing this trigger depends on its timer. */
void escort_route_note_trigger_schedule(int trigger_num)
{
	if (trigger_num >= 0 && trigger_num < LEVEL_METADATA_MAX_TRIGGERS && Escort_request_search.observed_trigger[trigger_num])
		escort_route_invalidate_request();
}

static void escort_route_record_trigger_change(int trigger_num)
{
	escort_route_note_trigger_schedule(trigger_num);
	escort_route_record_event(
	    ESCORT_ROUTE_EVENT_TRIGGER,
	    &Escort_route_trigger_generation,
	    Escort_route_goal.active && trigger_num >= 0 && trigger_num == Escort_route_goal.objective_trigger);
}

/* A switch can become usable or change action without being activated */
void escort_route_notify_trigger_eligibility_changed(int trigger_num)
{
	if (!guidebot_routing_is_enhanced() || trigger_num < 0 || trigger_num >= Num_triggers)
		return;
	escort_route_record_trigger_change(trigger_num);
}

void escort_route_notify_trigger_changed(int trigger_num)
{
#ifdef INTROSPECT_ON
	if (Escort_route_notifications_suppressed)
		return;
#endif
	if (trigger_num >= 0 && trigger_num < MAX_TRIGGERS &&
	    !Escort_route_activated_triggers[trigger_num]) {
		Escort_route_activated_triggers[trigger_num] = 1;
		debug_log(DLOG_GUIDEBOT,
		          "route_trigger_latched trigger=%d", trigger_num);
	}
#ifdef DXX_XL_RUNTIME
	/* A player crossing notifies us after relinking the actor. Never infer
	 * a transfer from an ordinary room change or an unverified trigger. */
	if (escort_transfer_command() && Escort_route_goal.active &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT &&
	    Escort_route_goal.objective_trigger == trigger_num && ConsoleObject && escort_valid_segment(ConsoleObject->segnum) &&
	    trigger_num >= 0 &&
	    trigger_num < LEVEL_METADATA_MAX_TRIGGERS && escort_valid_wall(Escort_route_goal.objective_wall) &&
	    wall_trigger_index(Walls[Escort_route_goal.objective_wall].trigger) == trigger_num &&
	    escort_is_companion_object(Buddy_objnum) &&
	    xl_route_live_contact_destination(Escort_route_goal.objective_wall, Escort_request_search.observed_trigger) ==
	        ConsoleObject->segnum) {
		Escort_transfer.wall = Escort_route_goal.objective_wall;
		Escort_transfer.trigger = trigger_num;
		Escort_transfer.landing = ConsoleObject->segnum;
		Escort_transfer.signature = Objects[Buddy_objnum].signature;
		Escort_transfer.blocked = 0;
	}
#endif
	escort_route_record_trigger_change(trigger_num);
}

int escort_route_trigger_was_activated(int trigger_num)
{
	return trigger_num >= 0 && trigger_num < MAX_TRIGGERS &&
	       Escort_route_activated_triggers[trigger_num];
}

void escort_route_reset_activated_triggers(void)
{
	Escort_transfer.wall = -1;
	Escort_transport_stage = Escort_transport_wall = -1;
	Escort_transport_checked = 0;
	memset(Escort_route_activated_triggers, 0,
	       sizeof(Escort_route_activated_triggers));
}

static int escort_request_room_known(int room)
{
	return room >= 0 && room < Escort_request_search.num_segments && Escort_request_search.distance[room] >= 0;
}

static int escort_request_room_reachable(int room)
{
	return escort_request_room_known(room) && Escort_request_search.first_action[room] < 0;
}

static int escort_object_matches_request(const object *objp)
{
	return escort_object_matches_goal(objp, Escort_objects.goal);
}

/* Only authored, unambiguous single-player contents qualify. Never
 * consult randomized robot-definition loot or roll the simulation RNG. */
/* Explicit robot contents suppress a definition roll. A guaranteed
 * definition drop follows the same native cap and boss-gate rules. */
static int escort_definition_carrier(const object *robot, int powerup)
{
	if ((powerup != POW_ENERGY && powerup != POW_SHIELD_BOOST) ||
	    (robot->flags & OF_DESTROYED) ||
	    level_metadata_guaranteed_definition_powerup((int) (robot - Objects)) != powerup)
		return 0;
	const robot_info *definition = &Robot_info[robot->id];
	return !definition->companion && !definition->boss_flag &&
	       (powerup != POW_ENERGY || robot->matcen_creator != BOSS_GATE_MATCEN_NUM);
}

static int escort_phoenix_source(const object *stock)
{
	if (stock->flags & (OF_SHOULD_BE_DEAD | OF_EXPLODING | OF_DESTROYED))
		return 0;
	if (stock->type == OBJ_POWERUP)
		return stock->id == POW_PHOENIX_WEAPON;
	return stock->type == OBJ_ROBOT && stock->id < N_robot_types && stock->id < MAX_ROBOT_TYPES &&
	       !Robot_info[stock->id].companion && !Robot_info[stock->id].boss_flag &&
	       stock->contains_type == OBJ_POWERUP && stock->contains_count == 1 && stock->contains_id == POW_PHOENIX_WEAPON;
}

static int escort_phoenix_stock(int prior, level_metadata_route_step *step)
{
	if (!level_metadata_phoenix_reverse_available())
		return 0;
	if (Players[Player_num].primary_weapon_flags & HAS_FLAG(PHOENIX_INDEX))
		return 1;
	int best = -1;
	for (unsigned int i = 0; i < Escort_objects.phoenix_source_count; ++i) {
		const int object_num = Escort_objects.phoenix_sources[i];
		if (object_num > Highest_object_index || !escort_phoenix_source(&Objects[object_num]))
			continue;
		const int room = Objects[object_num].segnum;
		if (!escort_request_room_known(room))
			continue;
		const int first = Escort_request_search.first_action[room];
		if (first < 0) {
			best = object_num;
			break;
		}
		if (first == prior && best < 0)
			best = object_num;
	}
	if (best < 0)
		return 0;
	if (step) {
		const object *stock = &Objects[best];
		const int carrier = stock->type == OBJ_ROBOT;
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_POWERUP;
		step->activation_kind = carrier ? LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_POWERUP_CARRIER : LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
		step->wall_num = step->trigger_num = step->side = step->key_index = -1;
		step->seg = step->path_terminal_segment = stock->segnum;
		step->key_carrier_objnum = best;
		step->activation_pos[0] = step->label_pos[0] = stock->pos.x;
		step->activation_pos[1] = step->label_pos[1] = stock->pos.y;
		step->activation_pos[2] = step->label_pos[2] = stock->pos.z;
		step->activation_pos_valid = step->label_pos_valid = 1;
		snprintf(step->label, sizeof(step->label), "%s", carrier ? "destroy the robot carrying the Phoenix" : "pick up the Phoenix");
	}
	return best + 2;
}

static int escort_smart_source(const object *stock)
{
	return stock->type == OBJ_POWERUP && stock->id == POW_SMARTBOMB_WEAPON &&
	       !(stock->flags & (OF_SHOULD_BE_DEAD | OF_EXPLODING | OF_DESTROYED));
}

static int escort_stock_missile_supply(int prior, level_metadata_route_step *step)
{
	if (Players[Player_num].secondary_ammo[SMART_INDEX] > 0)
		return 1;
	int best = -1;
	for (unsigned int i = 0; i < Escort_objects.smart_source_count; ++i) {
		const int object_num = Escort_objects.smart_sources[i];
		if (object_num > Highest_object_index || !escort_smart_source(&Objects[object_num]))
			continue;
		const int room = Objects[object_num].segnum;
		if (!escort_request_room_known(room))
			continue;
		const int first = Escort_request_search.first_action[room];
		if (first < 0) {
			best = object_num;
			break;
		}
		if (first == prior && best < 0)
			best = object_num;
	}
	if (best < 0)
		return 0;
	if (step) {
		const object *stock = &Objects[best];
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_POWERUP;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
		step->wall_num = step->trigger_num = step->side = step->key_index = -1;
		step->seg = step->path_terminal_segment = stock->segnum;
		step->key_carrier_objnum = best;
		step->activation_pos[0] = step->label_pos[0] = stock->pos.x;
		step->activation_pos[1] = step->label_pos[1] = stock->pos.y;
		step->activation_pos[2] = step->label_pos[2] = stock->pos.z;
		step->activation_pos_valid = step->label_pos_valid = 1;
		snprintf(step->label, sizeof(step->label), "Pick up a Smart missile");
	}
	return best + 2;
}

static int escort_resource_carrier(const object *objp)
{
	if (objp->type != OBJ_ROBOT || objp->id >= N_robot_types || objp->id >= MAX_ROBOT_TYPES ||
	    (Escort_objects.goal != ESCORT_GOAL_ENERGY && Escort_objects.goal != ESCORT_GOAL_SHIELD) || (Game_mode & GM_MULTI) ||
	    Robot_info[objp->id].companion || Robot_info[objp->id].boss_flag)
		return 0;
	const int powerup = escort_requested_powerup_id(Escort_objects.goal);
	if (objp->contains_type == OBJ_POWERUP && objp->contains_count > 0 && objp->contains_id == powerup)
		return powerup != POW_ENERGY || objp->matcen_creator != BOSS_GATE_MATCEN_NUM;
	return Escort_objects.definition_carriers && escort_definition_carrier(objp, powerup);
}

static int escort_repair_room(int room)
{
#ifdef DXX_XL_RUNTIME
	return escort_valid_segment(room) && Segment2s[room].special == SEGMENT_IS_REPAIRCEN && xl_repair_segment(room);
#else
	(void) room;
	return 0;
#endif
}

static int escort_has_repair_center(void)
{
#ifdef DXX_XL_RUNTIME
	if (Escort_special_goal == ESCORT_GOAL_SHIELD && xl_level_extensions_active() && !(Game_mode & GM_MULTI))
		for (int i = 0; i < Num_fuelcenters; ++i)
			if (Station[i].Type == SEGMENT_IS_REPAIRCEN && escort_repair_room(Station[i].segnum))
				return 1;
#endif
	return 0;
}

static int escort_needs_repair(void)
{
	const fix shields = Players[Player_num].shields;
	return !Player_is_dead && shields >= 0 && shields < INITIAL_SHIELDS;
}

static int escort_below_drop_limit(void)
{
	/* D1 gameplay skips object_create_egg's resource suppression. */
	if (d1_in_d2_use_d1_gameplay())
		return 1;
	const player *pilot = &Players[Player_num];
	return (Escort_objects.goal == ESCORT_GOAL_ENERGY ? pilot->energy : pilot->shields) < i2f(100);
}

static int escort_object_available(int objnum)
{
	if (objnum < 0 || objnum > Highest_object_index)
		return 0;
	const object *objp = &Objects[objnum];
	if ((objp->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) ||
	    !escort_valid_segment(objp->segnum) || objp->segnum >= LEVEL_METADATA_MAX_SEGMENTS)
		return 0;
	if (objp->type == OBJ_ROBOT)
		return !(objp->flags & OF_EXPLODING) && escort_resource_carrier(objp) && escort_below_drop_limit();
	if (!escort_object_matches_request(objp))
		return 0;
#ifdef __ANDROID__
	if (objp->type == OBJ_POWERUP && coop_powerup_duplication_hide(objp))
		return 0;
#endif
	return 1;
}

static int escort_live_carrier(void *user, int index)
{
	(void) user;
	const int n = Escort_objects.carriers[index];
	Escort_objects.last_carrier = n;
	if (n <= Highest_object_index && escort_request_room_known(Objects[n].segnum) &&
	    !escort_below_drop_limit() && !(Objects[n].flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED | OF_EXPLODING)) &&
	    escort_resource_carrier(&Objects[n])) {
		Escort_objects.watch_amount = 1;
		if (escort_request_room_reachable(Objects[n].segnum))
			Escort_objects.watch_direct = 1;
	}
	if (!escort_object_available(n) || Objects[n].type != OBJ_ROBOT)
		return -1;
	Escort_objects.has_carrier = 1;
	return n;
}

static void escort_retarget_object(int room, int goal_index)
{
	Escort_route_goal.objective_seg = Escort_route_goal.target_seg = room;
	if (Escort_route_goal.guidance_mode == ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE)
		Escort_route_goal.guidance_seg = room;
	Escort_goal_index = goal_index;
	invalidate_escort_goal();
}

/* A negative origin denotes creation or removal. Only a relink preserves
 * identity, including when a deleted carrier's slot holds the released key */
void escort_route_note_object_source(int objnum, int previous_seg)
{
	if (objnum < 0 || objnum > Highest_object_index || objnum >= LEVEL_METADATA_MAX_OBJECTS)
		return;
	const object *objp = &Objects[objnum];
	const int direct = objp == ConsoleObject && escort_direct_object();
	if (!direct && !escort_route_watches_request())
		return;
	if (objp == ConsoleObject) {
		/* A one-way crossing can leave the player inside the search's
		 * forward region but unable to return to its chosen action */
		if (Escort_request_dirty || previous_seg == objp->segnum || !escort_valid_segment(previous_seg) ||
		    !escort_valid_segment(objp->segnum))
			return;
		const int side = find_connect_side(&Segments[previous_seg], &Segments[objp->segnum]);
		if (side >= 0) {
			const level_metadata_scan_view *view = level_metadata_route_view_current(Buddy_objnum);
			if (direct) {
				/* The companion may still be on the open side. Start the
				 * next search from the player's new room before it can
				 * rebuild the same direct path from its own position. */
				if (view && !guidebot_route_gate_player_accessible(view, objp->segnum, side)) {
					escort_release_direct_path();
					if (escort_route_is_marker_request(Escort_special_goal))
						Escort_objects.goal = Escort_special_goal;
					else
						Escort_objects.from_player = 1;
				}
				return;
			}
			if (!view || !guidebot_route_gate_player_accessible(view, objp->segnum, side)) {
				/* A replacement action may be ready in the same update,
				 * before the usual return-to-player path is requested. */
				if (Escort_route_goal.active)
					escort_route_release_object_path();
				Escort_request_dirty = 1;
			}
		}
		return;
	}
	if (Escort_objects.goal == ESCORT_GOAL_HOSTAGE && Escort_request_search.phoenix_door_trials &&
	    previous_seg != objp->segnum) {
		for (unsigned int i = 0; i < Escort_objects.phoenix_source_count; ++i) {
			if (Escort_objects.phoenix_sources[i] == objnum) {
				Escort_request_dirty = 1;
				break;
			}
		}
		if (previous_seg < 0 && escort_phoenix_source(objp)) {
			Escort_objects.next = -1;
			Escort_request_dirty = 1;
			if (objp->type == OBJ_POWERUP)
				Escort_objects.phoenix_owner = -1;
		}
	}
	if (Escort_objects.goal == ESCORT_GOAL_HOSTAGE && Escort_request_search.stock_probe.source >= 0 &&
	    previous_seg != objp->segnum &&
	    ((Escort_request_search.stock_door_supply > 1 && objnum == Escort_request_search.stock_door_supply - 2) ||
	     (previous_seg < 0 && escort_smart_source(objp)))) {
		Escort_objects.next = -1;
		Escort_request_dirty = 1;
	}
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_INVALID &&
	    Escort_request_search.remote.return_blocker == objnum + 1 && previous_seg != objp->segnum)
		Escort_request_dirty = 1;
	if (objp->type == OBJ_ROBOT && previous_seg != objp->segnum &&
	    (objnum != Buddy_objnum || (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_INVALID &&
	                                Escort_objects.guided_source >= 0 && Escort_request_search.guided_source == Escort_objects.guided_source &&
	                                Escort_request_search.guided_supply && level_metadata_guided_buddy_blocked(Escort_objects.guided_source))) &&
	    (Escort_request_search.guided_selected || Escort_objects.guided_source >= 0) &&
	    (level_metadata_guided_crossing(Escort_request_search.guided_source, previous_seg) ||
	     level_metadata_guided_crossing(Escort_request_search.guided_source, objp->segnum)))
		Escort_request_dirty = 1;
	const int unlock = Escort_request_search.observed_robot[objnum / 8] & (1u << (objnum % 8));
	if (escort_requested_object() && escort_resource_carrier(objp)) {
		if (previous_seg < 0) {
			Escort_objects.next = -1;
			Escort_request_dirty = 1;
			return;
		}
		/* Moving candidates are read only after graph expansion. Once a
		 * carrier is selected, a move inside the same region preserves the
		 * first instruction. An independent gate dependency still applies. */
		const int selected = Escort_objects.selected;
		const int newly_known = selected < 0 && !escort_request_room_known(previous_seg) && escort_request_room_known(objp->segnum);
		const int newly_direct = !escort_request_room_reachable(previous_seg) && escort_request_room_reachable(objp->segnum);
		const int detour = selected >= 0 && selected <= Highest_object_index && !escort_request_room_reachable(Objects[selected].segnum);
		if (objnum <= Escort_objects.last_carrier && objnum != selected &&
		    (newly_known || (newly_direct && (selected < 0 || detour)))) {
			if (escort_below_drop_limit())
				Escort_request_dirty = 1;
			else {
				Escort_objects.watch_amount = 1;
				if (newly_direct)
					Escort_objects.watch_direct = 1;
			}
		} else if (objnum == Escort_objects.selected && previous_seg != objp->segnum) {
			const int room = objp->segnum;
			const guidebot_goal_search *q = &Escort_request_search;
			if (previous_seg >= q->num_segments || room < 0 || room >= q->num_segments ||
			    q->distance[previous_seg] < 0 || q->distance[room] < 0 ||
			    q->first_action[previous_seg] != q->first_action[room])
				Escort_request_dirty = 1;
			else if (Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER)
				escort_retarget_object(room, objnum);
		}
		if (!unlock)
			return;
	} else if (escort_requested_object() && (objnum == Escort_objects.selected || escort_object_matches_request(objp))) {
		if (previous_seg >= 0 && (previous_seg == objp->segnum ||
		                          (Escort_objects.next >= 0 && objnum >= Escort_objects.next && objnum < Escort_objects.count)))
			return;
		/* A drifting pickup can keep its proved approach. Rebuild the
		 * candidate index only if a future event requires another search. */
		Escort_objects.next = -1;
		if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_INVALID && previous_seg >= 0 &&
		    !escort_request_room_known(previous_seg) && !escort_request_room_known(objp->segnum))
			return;
		if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && escort_object_available(objnum) &&
		    escort_request_room_reachable(previous_seg) && escort_request_room_reachable(objp->segnum)) {
			if (objnum != Escort_objects.selected)
				return;
			if (objp->signature == Escort_objects.signature) {
				Escort_objects.by_room[objp->segnum] = (unsigned short) (objnum + 1);
				escort_retarget_object(objp->segnum, objnum);
				return;
			}
		}
		Escort_request_dirty = 1;
		return;
	}
	if (Escort_request_dirty)
		return;
	if (!Escort_request_search.observed_keys && !unlock)
		return;
	int id = -1;
	if (objp->type == OBJ_POWERUP)
		id = objp->id;
	else if (objp->type == OBJ_ROBOT) {
		if (objp->contains_count > 0 && objp->contains_type == OBJ_POWERUP)
			id = objp->contains_id;
		else
			id = level_metadata_guaranteed_definition_key(objnum);
	}
	const int selected = Escort_route_goal.active && objnum == Escort_route_goal.objective_object;
	int key = -1;
	for (int i = 0; i < 3; ++i)
		if ((Escort_request_search.observed_keys & (1 << i)) && id == escort_route_key_powerup_id(i))
			key = i;
	if (key < 0 && !selected && !unlock)
		return;
	const int key_matches = key >= 0 && (!selected || (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY &&
	                                                   Escort_route_goal.objective_key_index == key));
	const int robot_matches = unlock && objp->type == OBJ_ROBOT &&
	                          (!selected || Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT);
	if (previous_seg >= 0 && !(objp->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) && (key_matches || robot_matches)) {
		/* The initial object scan reads live rooms. After that, moves inside
		 * the known component keep the proof valid. The pending search reads
		 * the carrier's current room again before publishing its first action */
		if (previous_seg == objp->segnum ||
		    (!unlock && Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_PENDING && !Escort_request_search.examined_objects))
			return;
		if (escort_request_room_reachable(previous_seg) && escort_request_room_reachable(objp->segnum)) {
			if (selected)
				escort_retarget_object(objp->segnum, -1);
			return;
		}
	}
	Escort_request_dirty = 1;
}

void escort_route_notify_object_changed(int objnum)
{
	int matches_objective = 0;

#ifdef INTROSPECT_ON
	if (Escort_route_notifications_suppressed)
		return;
#endif
	/* A directly reachable marker has no graph subscription. The map
	 * deletes its old object before placing a replacement, often in
	 * the same slot. Resolve the number on the next path request. */
	if (objnum == Escort_goal_index && escort_direct_marker()) {
		escort_release_direct_path();
	}

	if (Escort_route_goal.active && objnum >= 0 && objnum <= Highest_object_index) {
		object *objp = &Objects[objnum];
		if (objnum == Escort_route_goal.objective_object)
			matches_objective = 1;
		else if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY) {
			int powerup_id = escort_route_key_powerup_id(
			    Escort_route_goal.objective_key_index);
			matches_objective = powerup_id >= 0 &&
                     ((objp->type == OBJ_POWERUP && objp->id == powerup_id) ||
                      (objp->type == OBJ_ROBOT &&
                       ((objp->contains_type == OBJ_POWERUP && objp->contains_id == powerup_id && objp->contains_count > 0) ||
                        level_metadata_guaranteed_definition_key(objnum) == powerup_id)));
		} else if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_BOSS)
			matches_objective = objp->type == OBJ_ROBOT &&
			                    Robot_info[objp->id].boss_flag;
		else if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR)
			matches_objective = objp->type == OBJ_CNTRLCEN;
	}
	escort_route_note_object_source(objnum, -1);
	escort_route_record_event(
	    ESCORT_ROUTE_EVENT_OBJECT,
	    &Escort_route_object_generation,
	    matches_objective);
}

void escort_route_notify_reactor_changed(void)
{
	level_metadata_request_transits()->num_segments = 0;
	if (Escort_request_search.observed_reactor)
		escort_route_invalidate_request();
	int matches_objective = Escort_route_goal.active &&
	                        (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR ||
	                         Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_BOSS ||
	                         Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_EXIT);
	escort_route_record_event(
	    ESCORT_ROUTE_EVENT_REACTOR,
	    &Escort_route_reactor_generation,
	    matches_objective);
}

void escort_route_notify_automap_changed(int segnum)
{
	if (segnum < 0 || (segnum < Escort_request_search.num_segments && Escort_request_search.observed_exploration[segnum]))
		escort_route_invalidate_request();
	escort_route_record_event(
	    ESCORT_ROUTE_EVENT_AUTOMAP,
	    &Escort_route_automap_generation,
	    0);
}

int escort_route_key_goal(int key_index)
{
	return key_index == 0 ? ESCORT_GOAL_BLUE_KEY :
	       key_index == 2 ? ESCORT_GOAL_GOLD_KEY :
	                        ESCORT_GOAL_RED_KEY;
}

int escort_route_goal_object_for_step(const level_metadata_route_step *step)
{
	if (!step)
		return ESCORT_GOAL_EXIT;
	switch (step->kind) {
		case LEVEL_METADATA_ROUTE_KEY:
			return escort_route_key_goal(step->key_index);
		case LEVEL_METADATA_ROUTE_REACTOR:
			return ESCORT_GOAL_CONTROLCEN;
		case LEVEL_METADATA_ROUTE_BOSS:
			return ESCORT_GOAL_BOSS;
		case LEVEL_METADATA_ROUTE_EXIT:
			return ESCORT_GOAL_EXIT;
		case LEVEL_METADATA_ROUTE_UNEXPLORED:
			return ESCORT_GOAL_EXIT;
		default:
			return ESCORT_GOAL_EXIT;
	}
}

static int escort_route_step_guidance_mode_from_activation(
    int kind,
    int activation_kind)
{
	switch (kind) {
		case LEVEL_METADATA_ROUTE_TRIGGER:
			switch (activation_kind) {
				case LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER:
				case LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_OBJECT_REMOVAL:
					return ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT;
				case LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH:
					return ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
				case LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER:
				case LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER:
				case LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT:
				case LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT:
				case LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE:
				case LEVEL_METADATA_ROUTE_ACTIVATION_RESCUE_GATE_HOSTAGE:
				case LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING:
					return ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE;
				default:
					return ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
			}
		case LEVEL_METADATA_ROUTE_HIDDEN_DOOR:
			return ESCORT_ROUTE_GUIDANCE_REACH_HIDDEN_DOOR;
		case LEVEL_METADATA_ROUTE_BLASTABLE_WALL:
			return ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
		case LEVEL_METADATA_ROUTE_KEY:
		case LEVEL_METADATA_ROUTE_REACTOR:
		case LEVEL_METADATA_ROUTE_BOSS:
		case LEVEL_METADATA_ROUTE_EXIT:
		case LEVEL_METADATA_ROUTE_UNEXPLORED:
		case LEVEL_METADATA_ROUTE_POWERUP:
		case ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER:
		case ESCORT_ROUTE_OBJECTIVE_REPAIR_CENTER:
			return ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE;
		default:
			return ESCORT_ROUTE_GUIDANCE_NONE;
	}
}

int escort_route_step_guidance_mode(const level_metadata_route_step *step)
{
	/* Android route metadata can describe a hidden door that must be shot from
	 * another segment before a switch behind it becomes visible.  Guide to that
	 * general area; ordinary adjacent hidden doors retain classic behavior. */
	if (step && step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
	    step->activation_pos_valid && escort_valid_wall(step->wall_num) &&
	    step->seg != Walls[step->wall_num].segnum)
		return ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
	return step ? escort_route_step_guidance_mode_from_activation(
	                  step->kind, step->activation_kind)
	            : ESCORT_ROUTE_GUIDANCE_NONE;
}

int escort_route_step_is_targetable(const level_metadata_route_step *step)
{
	if (!step)
		return 0;
	switch (step->kind) {
		case LEVEL_METADATA_ROUTE_KEY:
		case LEVEL_METADATA_ROUTE_TRIGGER:
		case LEVEL_METADATA_ROUTE_HIDDEN_DOOR:
		case LEVEL_METADATA_ROUTE_BLASTABLE_WALL:
		case LEVEL_METADATA_ROUTE_REACTOR:
		case LEVEL_METADATA_ROUTE_BOSS:
		case LEVEL_METADATA_ROUTE_EXIT:
		case LEVEL_METADATA_ROUTE_UNEXPLORED:
		case LEVEL_METADATA_ROUTE_POWERUP:
			return escort_valid_segment(step->seg) || escort_valid_wall(step->wall_num);
		default:
			return 0;
	}
}

static void escort_route_build_step_goal(
	const level_metadata_route_step *step,
	int guidance_mode,
	int path_terminal_seg,
	escort_route_goal *goal)
{
	int target_seg = escort_valid_segment(path_terminal_seg) ? path_terminal_seg : step->seg;

	if (step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER &&
	    escort_valid_segment(step->seg))
		target_seg = step->seg;
	else if ((step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER ||
	          step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER ||
	          step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT) &&
	    escort_valid_segment(step->seg))
		target_seg = step->seg;
	escort_route_goal_initialize(goal);
	goal->active = 1;
	goal->target_seg = target_seg;
	goal->objective_kind = step->kind;
	goal->activation_kind = step->activation_kind;
	goal->requires_guided_missile = step->requires_guided_missile;
	goal->requires_vulcan = step->requires_vulcan;
	goal->requires_phoenix = step->requires_phoenix;
	goal->wait_for_phoenix_reflector = step->wait_for_phoenix_reflector;
	goal->switch_shot_unconfirmed = step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	                               step->switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	goal->switch_firing_position_available =
	    step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    step->activation_pos_valid && step->aim_pos_valid &&
	    (step->switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED ||
	     step->switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP);
	goal->objective_seg = step->seg;
	goal->objective_side = step->side;
	goal->objective_wall = step->wall_num;
	goal->objective_trigger = step->trigger_num;
	goal->objective_object = step->key_carrier_objnum;
	goal->objective_key_index = step->key_index;
	goal->door_requires_shot = step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR &&
	                           guidance_mode == ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA;
	goal->guidance_mode = guidance_mode;
	goal->guidance_seg = target_seg;
	if (step->kind == LEVEL_METADATA_ROUTE_UNEXPLORED) {
		goal->objective_kind = ESCORT_ROUTE_OBJECTIVE_UNEXPLORED;
		if (Escort_unexplored_route_target.active)
			goal->objective_seg = Escort_unexplored_route_target.target_seg;
	}
	if (escort_valid_wall(step->wall_num)) {
		goal->objective_seg = Walls[step->wall_num].segnum;
		goal->objective_side = Walls[step->wall_num].sidenum;
	}
	snprintf(goal->label, sizeof(goal->label), "%s",
	         step->label[0] ? step->label : "route objective");
}

static void escort_route_build_frontier_goal(
	int target_seg,
	escort_route_goal *goal)
{
	escort_route_goal_initialize(goal);
	goal->active = 1;
	goal->target_seg = target_seg;
	goal->guidance_mode = ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT;
	goal->guidance_seg = target_seg;
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED)
		goal->objective_kind = ESCORT_ROUTE_OBJECTIVE_UNEXPLORED;
	snprintf(goal->label, sizeof(goal->label), "%s",
	         "closest reachable route point");
}

int escort_route_build_goal_for_step(
	const level_metadata_route_step *step,
	escort_route_goal *candidate)
{
	int guidance_mode;
	if (!step || !candidate || !escort_route_step_is_targetable(step))
		return ESCORT_GOAL_UNSPECIFIED;
	guidance_mode = escort_route_step_guidance_mode(step);
	if (guidance_mode == ESCORT_ROUTE_GUIDANCE_NONE)
		return ESCORT_GOAL_UNSPECIFIED;
	escort_route_build_step_goal(
		step, guidance_mode,
		escort_valid_segment(step->path_terminal_segment) ?
			step->path_terminal_segment : step->seg,
		candidate);
	return escort_route_goal_object_for_step(step);
}

extern int find_exit_segment(void);

static int escort_route_locked_exit_frontier(escort_route_goal *candidate)
{
	const int exit_seg = find_exit_segment();
	if ((Game_mode & GM_MULTI) || !ConsoleObject || !escort_valid_segment(exit_seg) ||
	    !escort_valid_segment(ConsoleObject->segnum))
		return ESCORT_GOAL_UNSPECIFIED;
	const int room = ConsoleObject->segnum;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		if (Segments[room].children[side] != exit_seg)
			continue;
		const int wall = Segments[room].sides[side].wall_num;
		if (!escort_valid_wall(wall) || Walls[wall].type != WALL_DOOR ||
		    !(Walls[wall].flags & WALL_DOOR_LOCKED) ||
		    WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG)
			continue;
		if (candidate) {
			escort_route_build_frontier_goal(room, candidate);
			candidate->objective_kind = LEVEL_METADATA_ROUTE_EXIT;
			candidate->objective_seg = exit_seg;
			candidate->objective_wall = wall;
			candidate->objective_side = side;
			snprintf(candidate->label, sizeof(candidate->label), "the exit door is locked");
		}
		return ESCORT_GOAL_EXIT;
	}
	return ESCORT_GOAL_UNSPECIFIED;
}

static int escort_route_continuation_goal(escort_route_goal *candidate)
{
	level_metadata_route_step step;
	if (Escort_route_target_mode != ESCORT_ROUTE_TARGET_END_OF_LEVEL ||
	    !level_metadata_get_xl_continuation_current(&step))
		return ESCORT_GOAL_UNSPECIFIED;
	return candidate ? escort_route_build_goal_for_step(&step, candidate) : ESCORT_GOAL_EXIT;
}

int escort_route_select_next_goal(
	escort_route_goal *candidate,
	int *selected_index)
{
	const level_metadata_state *metadata = level_metadata_get_live_route_state();
	route_planner_plan_summary summary;
	level_metadata_route_step exit_step;
	const level_metadata_route_step *step;
	int guidance_mode;
	int index;
	int target_segment;

	if (selected_index)
		*selected_index = -1;
	if (candidate)
		escort_route_goal_initialize(candidate);
	if (!guidebot_routing_is_enhanced())
		return ESCORT_GOAL_UNSPECIFIED;
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED &&
	    !Escort_unexplored_route_target.active) {
		return ESCORT_GOAL_UNSPECIFIED;
	}
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT) {
		if (!escort_is_companion_object(Buddy_objnum))
			return ESCORT_GOAL_UNSPECIFIED;
		int beyond_remote_door;
		if (!level_metadata_get_exit_route_step_current_with_detour(
		        Buddy_objnum, &exit_step, &index, &target_segment, &beyond_remote_door) ||
		    !escort_route_step_is_targetable(&exit_step)) {
			return escort_route_locked_exit_frontier(candidate);
		}
		guidance_mode = escort_route_step_guidance_mode(&exit_step);
		if (guidance_mode == ESCORT_ROUTE_GUIDANCE_NONE) {
			return ESCORT_GOAL_UNSPECIFIED;
		}
		if (candidate) {
			escort_route_build_step_goal(
			    &exit_step, guidance_mode, target_segment, candidate);
			candidate->beyond_remote_door = beyond_remote_door;
		}
		if (selected_index)
			*selected_index = index;
		return escort_route_goal_object_for_step(&exit_step);
	}
	if (!metadata || !level_metadata_get_live_route_plan_summary(&summary)) {
		return escort_route_continuation_goal(candidate);
	}
	index = summary.first_pending_step;
	if (index < 0 || index >= metadata->route_step_count ||
	    index >= LEVEL_METADATA_MAX_ROUTE_STEPS) {
		if (!escort_valid_segment(summary.partial_frontier_segment)) {
			return escort_route_continuation_goal(candidate);
		}
		if (candidate)
			escort_route_build_frontier_goal(
			    summary.partial_frontier_segment, candidate);
		return ESCORT_GOAL_EXIT;
	}
	step = &metadata->route_steps[index];
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_END_OF_LEVEL &&
	    step->kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR &&
	    level_metadata_get_timed_transport_current(index, step->wall_num, &exit_step))
		return candidate ? escort_route_build_goal_for_step(&exit_step, candidate) : ESCORT_GOAL_EXIT;
	if (!escort_route_step_is_targetable(step)) {
		return ESCORT_GOAL_UNSPECIFIED;
	}
	guidance_mode = escort_route_step_guidance_mode(step);
	if (guidance_mode == ESCORT_ROUTE_GUIDANCE_NONE) {
		if (selected_index)
			*selected_index = index;
		return ESCORT_GOAL_UNSPECIFIED;
	}
	if (candidate)
		escort_route_build_step_goal(
		    step, guidance_mode,
		    escort_valid_segment(summary.first_pending_path_terminal_segment) ?
		        summary.first_pending_path_terminal_segment :
		        summary.partial_frontier_segment,
		    candidate);
	if (selected_index)
		*selected_index = index;
	return escort_route_goal_object_for_step(step);
}


int escort_route_metadata_pending(void)
{
	if (!guidebot_routing_is_enhanced())
		return 0;
	return level_metadata_get_route_readiness() ==
	       LEVEL_METADATA_READINESS_CALCULATING;
}

int escort_route_next_waypoint_pending(void)
{
	if (!guidebot_routing_is_enhanced())
		return 0;
	const int readiness = level_metadata_get_route_readiness();

	if (readiness == LEVEL_METADATA_READINESS_CALCULATING)
		return 1;
	return readiness == LEVEL_METADATA_READINESS_PARTIAL &&
	       escort_route_select_next_goal(NULL, NULL) == ESCORT_GOAL_UNSPECIFIED;
}

int escort_get_route_next_waypoint_pending(void)
{
	return escort_route_next_waypoint_pending();
}

int escort_get_route_cache_improvement_pending(void)
{
	return Escort_route_cache_improvement_pending;
}

void escort_route_poll_pending_cache(void)
{
	if (!guidebot_routing_is_enhanced())
		return;
	const int readiness = level_metadata_get_route_readiness();
	const fix64 now = timer_query();
	const unsigned int revision = level_metadata_get_route_revision();
	if (revision != Escort_route_seen_revision) {
		/* A station request can predate its prepared firing pose. */
		if (Escort_request_search.phoenix_index || Escort_request_search.guided_supply ||
		    ((Escort_request_search.door_trials || Escort_request_search.remote.count) &&
		     Escort_request_status != GUIDEBOT_ROUTE_CERTIFIER_VALID))
			escort_route_invalidate_request();
		Escort_route_seen_revision = revision;
		if (Escort_route_goal.active)
			Escort_route_cache_improvement_pending = 1;
		else
			Escort_route_metadata_dirty = 1;
	}
	if (readiness != Escort_route_logged_readiness) {
		debug_log(DLOG_GAME, "Guide-Bot route metadata readiness=%s",
		          level_metadata_route_readiness_name(readiness));
		Escort_route_logged_readiness = readiness;
	}
	if (readiness == LEVEL_METADATA_READINESS_COMPLETE ||
	    readiness == LEVEL_METADATA_READINESS_FAILED)
		return;
#ifdef NETWORK
	if (!escort_route_cache_poll_allowed(
	        (Game_mode & GM_MULTI) != 0,
	        (Game_mode & GM_MULTI_COOP) != 0))
		return;
#endif
	if (input_demo_recorder_is_active() || input_demo_replay_is_loaded())
		return;
	if (escort_route_cache_poll_wait(now))
		return;
	Escort_route_cache_poll_time = now + F1_0;
	if (level_metadata_try_load_pending_cache()) {
		const int loaded_readiness = level_metadata_get_route_readiness();
		debug_log(DLOG_GAME, "Guide-Bot loaded route metadata readiness=%s",
		          level_metadata_route_readiness_name(loaded_readiness));
		Escort_route_logged_readiness = loaded_readiness;
		if (Escort_route_goal.active)
			Escort_route_cache_improvement_pending = 1;
		else
			Escort_route_metadata_dirty = 1;
	}
}

static int escort_route_goal_object_for_goal(const escort_route_goal *goal)
{
	if (!goal || !goal->active)
		return ESCORT_GOAL_UNSPECIFIED;
	switch (goal->objective_kind) {
		case LEVEL_METADATA_ROUTE_KEY:
			return escort_route_key_goal(goal->objective_key_index);
		case LEVEL_METADATA_ROUTE_REACTOR:
			return ESCORT_GOAL_CONTROLCEN;
		case LEVEL_METADATA_ROUTE_BOSS:
			return ESCORT_GOAL_BOSS;
		default:
			return ESCORT_GOAL_EXIT;
	}
}

void escort_route_announce_exit_goal(void)
{
	if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_EXIT)
		buddy_goal_message("Finding EXIT");
	else
		buddy_goal_message("Exit route: %s", escort_get_route_goal_instruction());
}

static void escort_route_publish_goal(const escort_route_goal *candidate)
{
	level_metadata_set_companion_transport_step(-1, NULL, -1);
	if (Escort_route_avoid_seg >= 0 &&
	    (Escort_route_avoid_trigger != candidate->objective_trigger ||
	     Escort_route_avoid_wall != candidate->objective_wall)) {
		Escort_route_avoid_from_seg = -1;
		Escort_route_avoid_seg = -1;
		Escort_route_avoid_from_seg2 = -1;
		Escort_route_avoid_seg2 = -1;
		Escort_route_avoid_trigger = -1;
		Escort_route_avoid_wall = -1;
	}
	Escort_route_goal = *candidate;
}

#ifdef __ANDROID__
static unsigned long long escort_request_clock_us(void *user)
{
	(void) user;
	return (unsigned long long)android_profile_monotonic_us();
}
#endif

/* A shallow tunnel can put consecutive segment centers through a solid
 * side. Move those points toward the opposite open face only when a short
 * approach from an unchanged waypoint fits both ships all the way. */
static void escort_route_align_carrier_approach(const object *objp, point_seg *last, int length)
{
	enum { MAX_ADJUSTED_POINTS = 4 };
	vms_vector adjusted[MAX_ADJUSTED_POINTS];
	object probe = { 0 };
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	int count = 0;
	for (;;) {
		if (count == length)
			return;
		const point_seg *pt = last - count;
		probe.segnum = pt->segnum;
		probe.pos = pt->point;
		int room, side;
		if (!route_object_blocking_face(&probe, &room, &side))
			break;
		if (count == MAX_ADJUSTED_POINTS || room != pt->segnum || side < 0)
			return;
		/* The carrier may be backed up against a keyed door.
		 * Keep the approach in its room and move away from the
		 * closed face, never through it. */
		const int w = Segments[room].sides[side].wall_num;
		if ((w >= 0 || Segments[room].children[side] != -1) &&
		    (count || w < 0 || w >= Num_walls || Walls[w].type != WALL_DOOR ||
		     level_metadata_guidebot_side_passable_current(room, side)))
			return;
		const int opposite = Side_opposite[side];
		if (!(WALL_IS_DOORWAY(&Segments[room], opposite) & WID_FLY_FLAG))
			return;
		vms_vector face, offset;
		compute_center_point_on_side(&face, &Segments[room], opposite);
		vm_vec_sub(&offset, &face, &pt->point);
		vm_vec_scale_add(&probe.pos, &pt->point, &offset, 7 * (F1_0 / 8));
		if (vm_vec_dist_quick(&probe.pos, &pt->point) > probe.size ||
		    !check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return;
		adjusted[count++] = probe.pos;
	}
	const vms_vector *from = &last[-count].point;
	for (int i = count - 1; i >= 0; --i) {
		if (!guidebot_route_waypoint_leg_clear(objp, from, last[-i - 1].segnum, &adjusted[i]))
			return;
		from = &adjusted[i];
	}
	for (int i = 0; i < count; ++i)
		last[-i].point = adjusted[i];
}

static void escort_route_accept_pickup_point(const object *objp, point_seg *last, object *probe)
{
	if (check_obj_seg(probe) && !route_object_intersects_blocking_wall(probe) &&
	    guidebot_route_waypoint_leg_clear(objp, &last[-1].point, last[-1].segnum, &probe->pos))
		last->point = probe->pos;
}

/* A key or hostage can sit in a shallow alcove whose geometric center is
 * inside solid rock at ship radius. Stand just clear of that same face
 * at the object's lateral position and verify the actual incoming leg. */
static void escort_route_align_pickup_approach(const object *objp, point_seg *last, const object *target)
{
	object probe = { 0 };
	probe.segnum = last->segnum;
	probe.pos = last->point;
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	int room, side;
	if (!escort_valid_segment(probe.segnum))
		return;
	/* An off-center hostage can be clear even when the room center
	 * clips a different face. Check contact directly before backing off. */
	if (target->type == OBJ_HOSTAGE || !get_seg_masks(&probe.pos, probe.segnum, probe.size, __FILE__, __LINE__).facemask) {
		if (vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size >= target->size) {
			probe.pos = target->pos;
			escort_route_accept_pickup_point(objp, last, &probe);
		}
		return;
	}
	if (!route_object_blocking_face(&probe, &room, &side) || room != probe.segnum || side < 0)
		return;
	if (Segments[room].sides[side].type != SIDE_IS_QUAD ||
	    Segments[room].children[side] != -1 || Segments[room].sides[side].wall_num >= 0) {
		/* For a split face or a wall across a portal, try the near
		 * edge of the object along the incoming line. */
		vms_vector incoming;
		if (target->size > 0 && vm_vec_normalized_dir(&incoming, &last[-1].point, &target->pos) > target->size) {
			vm_vec_scale_add(&probe.pos, &target->pos, &incoming, target->size);
			if (vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size < target->size)
				escort_route_accept_pickup_point(objp, last, &probe);
		}
		return;
	}
	const int entry = Side_opposite[side];
	/* A retained safety point can already be inside the alcove. */
	if ((last[-1].segnum != room && Segments[room].children[entry] != last[-1].segnum) ||
	    !(WALL_IS_DOORWAY(&Segments[room], entry) & WID_FLY_FLAG))
		return;
	vms_vector normal;
#ifdef COMPACT_SEGS
	get_side_normal(&Segments[room], side, 0, &normal);
#else
	normal = Segments[room].sides[side].normals[0];
#endif
	const int vertex = Segments[room].verts[Side_to_verts[side][0]];
	const fix clearance = vm_dist_to_plane(&target->pos, &normal, &Vertices[vertex]);
	if (clearance < 0 || clearance > probe.size)
		return;
	vm_vec_scale_add(&probe.pos, &target->pos, &normal, probe.size + F1_0 / 64 - clearance);
	if (vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size < target->size)
		escort_route_accept_pickup_point(objp, last, &probe);
}

/* The station is entered anywhere in its segment. Stop just clear of a
 * solid end face, keeping the arrival point's lateral position. A safety
 * waypoint in the same shallow room can need the same clearance. */
static void escort_route_align_station(const object *objp, point_seg *last, int length)
{
	object probe = { 0 };
	probe.segnum = last->segnum;
	probe.pos = last->point;
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	int room, side;
	if (length < 2 || !escort_valid_segment(probe.segnum) ||
	    (Segment2s[probe.segnum].special != SEGMENT_IS_FUELCEN && !escort_repair_room(probe.segnum)) ||
	    !get_seg_masks(&probe.pos, probe.segnum, probe.size, __FILE__, __LINE__).facemask ||
	    !route_object_blocking_face(&probe, &room, &side) || room != probe.segnum || side < 0)
		return;
	/* A tapered dead end can touch several faces at once. When the
	 * entrance is open, try just inside it before aligning to one wall. */
	const int previous = last[-1].segnum;
	const int entry = previous != room && escort_valid_segment(previous) ?
	                  find_connect_side(&Segments[previous], &Segments[room]) : -1;
	if (entry >= 0 && entry != Side_opposite[side] &&
	    (WALL_IS_DOORWAY(&Segments[room], entry) & WID_FLY_FLAG)) {
		vms_vector mouth, offset;
		compute_center_point_on_side(&mouth, &Segments[room], entry);
		vm_vec_sub(&offset, &last->point, &mouth);
		vm_vec_scale_add(&probe.pos, &mouth, &offset, F1_0 / 32);
		if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    guidebot_route_waypoint_leg_clear(objp, &last[-1].point, last[-1].segnum, &probe.pos)) {
			last->point = probe.pos;
			return;
		}
	}
	/* The far face of a shallow fuel center may be a fixed panel
	 * across a portal. Treat only an actual closed wall as solid. */
	const int wall = Segments[room].sides[side].wall_num;
	const int panel = Escort_special_goal == ESCORT_GOAL_ENERGYCEN && wall >= 0 && wall < Num_walls &&
	                  Walls[wall].type == WALL_CLOSED && Segments[room].children[side] >= 0;
	if (Segments[room].sides[side].type != SIDE_IS_QUAD ||
	    (!panel && (Segments[room].children[side] != -1 || wall >= 0)) ||
	    !(WALL_IS_DOORWAY(&Segments[room], Side_opposite[side]) & WID_FLY_FLAG))
		return;
	vms_vector normal, adjusted[2];
#ifdef COMPACT_SEGS
	get_side_normal(&Segments[room], side, 0, &normal);
#else
	normal = Segments[room].sides[side].normals[0];
#endif
	const int vertex = Segments[room].verts[Side_to_verts[side][0]];
	int count = 0;
	while (count < 2 && count + 1 < length && last[-count].segnum == room) {
		const vms_vector *point = &last[-count].point;
		const fix clearance = vm_dist_to_plane(point, &normal, &Vertices[vertex]);
		if (clearance < 0 || clearance >= probe.size)
			break;
		vm_vec_scale_add(&probe.pos, point, &normal, probe.size + F1_0 / 64 - clearance);
		if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
			return;
		adjusted[count++] = probe.pos;
	}
	const vms_vector *from = &last[-count].point;
	for (int i = count - 1; i >= 0; --i) {
		if (!guidebot_route_waypoint_leg_clear(objp, from, last[-i - 1].segnum, &adjusted[i]))
			return;
		from = &adjusted[i];
	}
	if (panel && count) {
		point_seg trial[3];
		trial[0] = last[-count];
		for (int i = 1; i <= count; ++i) {
			trial[i].segnum = room;
			trial[i].point = adjusted[count - i];
		}
		if (!guidebot_route_legs_clear(objp, trial, count + 1))
			return;
	}
	for (int i = 0; i < count; ++i)
		last[-i].point = adjusted[i];
}


static void escort_route_finish_rescue(object *objp, point_seg *last, int allocated, const vms_vector *contact)
{
	const ai_static *ai = &objp->ctype.ai_info;
	if (ai->path_length > 1 && guidebot_route_waypoint_leg_clear(objp, &last[-1].point, last[-1].segnum, contact))
		last->point = *contact;
	else if (ai->path_length < Max_escort_length && last + 1 < Point_segs + MAX_POINT_SEGS &&
	         (ai->path_length < allocated || last + 1 == Point_segs_free_ptr) &&
	         guidebot_route_waypoint_leg_clear(objp, &last->point, last->segnum, contact)) {
		/* A straight shortcut can clip the lip. Reuse a slot freed
		 * by polishing or extend only the most recent allocation. */
		if (last + 1 == Point_segs_free_ptr)
			++Point_segs_free_ptr;
		last[1] = *last;
		last[1].point = *contact;
		++objp->ctype.ai_info.path_length;
	}
}

/* A shallow pickup room can fit the player at its entrance but not
 * at its center. Replace the final approach only when the same pickup
 * is within contact distance and the incoming leg fits both hulls. */
static void escort_route_align_shallow_pickup(object *objp, point_seg *last, const object *target)
{
	ai_static *ai = &objp->ctype.ai_info;
	object probe = { 0 };
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	probe.segnum = last->segnum;
	probe.pos = last->point;
	if (!route_object_intersects_blocking_wall(&probe))
		return;
	/* An explicit crossing may already occupy a slot in this room. */
	const int steps = ai->path_length > 2 && last[-1].segnum == last->segnum ? 2 : 1;
	const point_seg *from = last - steps;
	if (!escort_valid_segment(from->segnum) || from->segnum == probe.segnum)
		return;
	const int entry = find_connect_side(&Segments[from->segnum], &Segments[probe.segnum]);
	if (entry < 0 || !(WALL_IS_DOORWAY(&Segments[probe.segnum], entry) & WID_FLY_FLAG))
		return;
	vms_vector mouth, offset;
	compute_center_point_on_side(&mouth, &Segments[probe.segnum], entry);
	vm_vec_sub(&offset, &last->point, &mouth);
	/* Try the mouth, then one hull radius inward from each side.
	 * For an offset pickup beyond reach of the mouth, approach its
	 * near edge along the incoming leg instead. */
	vm_vec_scale_add2(&mouth, &offset, F1_0 / 32);
	for (int side = -1; side <= MAX_SIDES_PER_SEGMENT; ++side) {
		probe.segnum = last->segnum;
		probe.pos = mouth;
		if (side == MAX_SIDES_PER_SEGMENT) {
			vms_vector incoming;
			if (vm_vec_normalized_dir(&incoming, &from->point, &target->pos) <= target->size)
				return;
			vm_vec_scale_add(&probe.pos, &target->pos, &incoming, target->size);
		} else if (side >= 0) {
			vms_vector normal;
#ifdef COMPACT_SEGS
			get_side_normal(&Segments[probe.segnum], side, 0, &normal);
#else
			normal = Segments[probe.segnum].sides[side].normals[0];
#endif
			vm_vec_scale_add2(&probe.pos, &normal, probe.size);
		}
		if (vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size < target->size &&
		    check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    guidebot_route_waypoint_leg_clear(objp, &from->point, from->segnum, &probe.pos)) {
			last[1 - steps].point = probe.pos;
			ai->path_length -= steps - 1;
			return;
		}
	}
}

/* Leave intermediate actions and stops outside the room intact. */
void escort_route_align_object_contact(object *objp, int index, int allocated)
{
	if (!ConsoleObject || (Game_mode & GM_MULTI) || index < 0 || index > Highest_object_index ||
	    (Escort_route_goal.active && Escort_route_goal.objective_kind != ESCORT_ROUTE_OBJECTIVE_HOSTAGE))
		return;
	const object *target = &Objects[index];
	const ai_static *ai = &objp->ctype.ai_info;
	if ((target->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) || ai->hide_index < 0 ||
	    ai->path_length < 2 || ai->hide_index + ai->path_length > MAX_POINT_SEGS)
		return;
	point_seg *last = &Point_segs[ai->hide_index + ai->path_length - 1];
	if (last->segnum != target->segnum || !escort_valid_segment(last->segnum) || target->size <= 0)
		return;
	if (!Escort_route_goal.active && target->type == OBJ_POWERUP &&
	    (Escort_special_goal == ESCORT_GOAL_SHIELD || Escort_special_goal == ESCORT_GOAL_ENERGY) &&
	    target->id == escort_requested_powerup_id(Escort_special_goal)) {
		escort_route_align_shallow_pickup(objp, last, target);
		guidebot_route_adjust_pickup(objp, target);
		return;
	}
	if (target->type != OBJ_HOSTAGE || Escort_special_goal != ESCORT_GOAL_HOSTAGE)
		return;
	if (vm_vec_dist(&last->point, &target->pos) - ConsoleObject->size >= target->size)
		escort_route_align_pickup_approach(objp, last, target);
	if (vm_vec_dist(&last->point, &target->pos) - ConsoleObject->size < target->size) {
		guidebot_route_adjust_pickup(objp, target);
		return;
	}
	/* A hostage can be set flush against rock. Try the near edge
	 * of the pickup sphere without crossing the segment boundary. */
	vms_vector direction;
	if (vm_vec_normalized_dir(&direction, &last->point, &target->pos) - ConsoleObject->size >= target->size) {
		object probe = { 0 };
		probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
		probe.segnum = last->segnum;
		vm_vec_scale_add(&probe.pos, &target->pos, &direction, target->size + ConsoleObject->size / 2);
		if (vm_vec_dist(&probe.pos, &target->pos) - ConsoleObject->size < target->size &&
		    check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe))
			escort_route_finish_rescue(objp, last, allocated, &probe.pos);
	}
}

typedef struct escort_contact {
	vms_vector point, turn;
	int needs_turn;
} escort_contact;

static int escort_supply_approach(int index, escort_contact *contact);

/* Recompute against the live pickup. Check the actual polished
 * approach and reserve the whole edit before changing the path. */
static void escort_finish_supply(object *objp, point_seg *last, int allocated, int index)
{
	escort_contact contact = { 0 };
	if (escort_supply_approach(index, &contact) != last->segnum)
		return;
	ai_static *ai = &objp->ctype.ai_info;
	const int length = ai->path_length;
	point_seg leg[3] = { *last, *last, *last };
	leg[1].point = contact.needs_turn ? contact.turn : contact.point;
	leg[2].point = contact.point;
	for (int replace = length > 1; replace >= 0; --replace) {
		const int extra = 1 + contact.needs_turn - replace;
		if (length + extra > Max_escort_length ||
		    ai->hide_index + length + extra > MAX_POINT_SEGS ||
		    (length + extra > allocated && last + (allocated - length) + 1 != Point_segs_free_ptr))
			continue;
		leg[0] = last[-replace];
		if (!guidebot_route_legs_clear(objp, leg, 2 + contact.needs_turn))
			continue;
		memcpy(last + (1 - replace), leg + 1, (1 + contact.needs_turn) * sizeof(*leg));
		ai->path_length += extra;
		if (ai->path_length > allocated)
			Point_segs_free_ptr += ai->path_length - allocated;
		return;
	}
}

/* Only the player can open this door. The unassisted sweep must
 * contact it first and the continuing leg must end on this side. */
static int escort_frontier_door(void *user, int room, int side)
{
	const int wall = *(const int *) user;
	return Segments[room].sides[side].wall_num == wall;
}

static int escort_frontier_contact(const object *objp, point_seg *last, vms_vector *point, int side)
{
	const int room = last->segnum;
	int w = Segments[room].sides[side].wall_num;
	fvi_query q = { 0 };
	fvi_info hit = { 0 };
	q.p0 = &last[-1].point;
	q.p1 = point;
	q.startseg = last[-1].segnum;
	q.rad = objp->size;
	q.thisobjnum = objp - Objects;
	if (find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != room)
		return 0;
	q.rad = ConsoleObject->size;
	q.thisobjnum = ConsoleObject - Objects;
	if (find_vector_intersection(&q, &hit) != HIT_WALL ||
	    hit.hit_side_seg != room || hit.hit_side != side)
		return 0;
	q.flags = FQ_PASSABLE_WALL_CALLBACK | FQ_GET_SEGLIST;
	q.wall_is_passable = escort_frontier_door;
	q.wall_is_passable_user = &w;
	if (find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != room || hit.n_segs >= MAX_FVI_SEGS)
		return 0;
	for (int i = 0; i < hit.n_segs; ++i)
		if (hit.seglist[i] != q.startseg && hit.seglist[i] != room)
			return 0;
	return 1;
}

static int escort_reaches_door(vms_vector *from, vms_vector *door, int room, int side)
{
	fvi_query query = { 0 };
	fvi_info hit = { 0 };
	query.p0 = from;
	query.p1 = door;
	query.startseg = room;
	query.rad = ConsoleObject->size;
	query.thisobjnum = ConsoleObject - Objects;
	return find_vector_intersection(&query, &hit) == HIT_WALL &&
	       hit.hit_side_seg == room && hit.hit_side == side;
}

/* A shallow frontier can place its center inside a keyed door.
 * Stop in the same room, just clear of that door. Verify that the
 * player's next contact is still the intended door. */
static void escort_align_door_frontier(object *objp, point_seg *last)
{
	const int room = last->segnum;
	object probe = { 0 };
	probe.segnum = room;
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	probe.pos = last->point;
	int blocked, side;
	if (!route_object_blocking_face(&probe, &blocked, &side) || blocked != room ||
	    side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return;
	const int w = Segments[room].sides[side].wall_num;
	if (w < 0 || w >= Num_walls || Walls[w].type != WALL_DOOR ||
	    (Walls[w].flags & (WALL_DOOR_LOCKED | WALL_DOOR_OPENED)))
		return;
	/* Preserve existing contact with an ordinary door. At a door
	 * only the player can open, try to stop both hulls clear and
	 * verify that the ship can still reach the same panel. */
	if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && objp->size < probe.size &&
	    (!(Walls[w].flags & WALL_BUDDY_PROOF) || wall_trigger_index(Walls[w].trigger) >= 0)) {
		probe.size = objp->size;
		if (!route_object_intersects_blocking_wall(&probe))
			return;
		probe.size = ConsoleObject->size;
	}
	const level_metadata_scan_view *view = level_metadata_route_view_current(Buddy_objnum);
	if (!view || !guidebot_route_gate_player_accessible(view, room, side))
		return;
	for (int f = 0; f < MAX_SIDES_PER_SEGMENT; ++f) {
		const int other = Segments[room].sides[f].wall_num;
		if (f != side && other >= 0 && other < Num_walls && Walls[other].type == WALL_DOOR)
			return;
	}
	vms_vector door, inward;
	compute_center_point_on_side(&door, &Segments[room], side);
	/* Keep a clear entry if the center would put the companion
	 * inside the door and the player can already reach it. */
	if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && objp->ctype.ai_info.path_length >= 3 &&
	    last[-1].segnum == room && last[-2].segnum != room) {
		probe.pos = last[-1].point;
		if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    guidebot_route_legs_clear(objp, last - 2, 2) && escort_reaches_door(&probe.pos, &door, room, side)) {
			--objp->ctype.ai_info.path_length;
			return;
		}
	}
	/* A shallow connector can leave both final points in the
	 * closed face. Keep the same destination room and require
	 * player contact with this door from the preceding cell. */
	if (objp->ctype.ai_info.path_length >= 3 && last[-1].segnum == room && last[-2].segnum != room &&
	    objp->size < ConsoleObject->size) {
		const int entry = find_connect_side(&Segments[last[-2].segnum], &Segments[room]);
		if (entry >= 0 && entry != side && Segments[room].sides[entry].wall_num < 0) {
			vms_vector base, line;
			compute_center_point_on_side(&base, &Segments[room], entry);
			vm_vec_sub(&line, &door, &base);
			const fix depth = vm_vec_mag(&line);
			if (depth > objp->size && depth < probe.size) {
				vm_vec_scale_add(&probe.pos, &base, &line, F1_0 / 8);
				if (check_obj_seg(&probe) && escort_frontier_contact(objp, last - 1, &probe.pos, side)) {
					last[-1].point = probe.pos;
					--objp->ctype.ai_info.path_length;
					return;
				}
			}
		}
	}
	if (!vm_vec_normalized_dir(&inward, &last->point, &door))
		return;
	vm_vec_scale_add(&probe.pos, &door, &inward, probe.size + probe.size / 16);
	if (!check_obj_seg(&probe))
		vm_vec_scale_add(&probe.pos, &door, &inward, probe.size + probe.size / 32);
	if (!check_obj_seg(&probe)) {
		/* The entire room can be shallower than the player's
		 * radius. Let the player contact the door on approach,
		 * while keeping the companion clear of the closed face. */
		if (objp->size >= ConsoleObject->size || wall_trigger_index(Walls[w].trigger) >= 0)
			return;
		probe.size = objp->size;
		vm_vec_scale_add(&probe.pos, &door, &inward, probe.size + probe.size / 16);
		if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
		    escort_frontier_contact(objp, last, &probe.pos, side))
			last->point = probe.pos;
		return;
	}
	if (route_object_intersects_blocking_wall(&probe))
		return;
	point_seg trial[2] = { last[-1], *last };
	trial[1].point = probe.pos;
	if (!guidebot_route_legs_clear(objp, trial, 2))
		return;
	if (escort_reaches_door(&probe.pos, &door, room, side))
		last->point = probe.pos;
}

void escort_route_align_request_endpoint(object *objp, int allocated)
{
	if ((Escort_special_goal != ESCORT_GOAL_ENERGYCEN && !escort_requested_object()) || !Escort_route_goal.active ||
	    Escort_request_dirty || Escort_request_status != GUIDEBOT_ROUTE_CERTIFIER_VALID || !ConsoleObject)
		return;
	ai_static *ai = &objp->ctype.ai_info;
	if (ai->hide_index < 0 || ai->path_length <= 0 || ai->hide_index + ai->path_length > MAX_POINT_SEGS)
		return;
	if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && ai->path_length > 2) {
		point_seg *path = &Point_segs[ai->hide_index];
		const int end = path[ai->path_length - 1].segnum;
		if (end == Escort_route_goal.target_seg || end == Escort_route_goal.guidance_seg)
			ai->path_length = guidebot_finish_station_path(objp, path, ai->path_length);
	}
	point_seg *last = &Point_segs[ai->hide_index + ai->path_length - 1];
	if (Escort_route_goal.frontier_player_openable_door &&
	    last->segnum == Escort_route_goal.guidance_seg && ai->path_length > 1 &&
	    (Escort_special_goal == ESCORT_GOAL_ENERGYCEN || Escort_special_goal == ESCORT_GOAL_ENERGY ||
	     Escort_special_goal == ESCORT_GOAL_SHIELD || Escort_special_goal == ESCORT_GOAL_HOSTAGE)) {
		escort_align_door_frontier(objp, last);
		return;
	}
	if (last->segnum != Escort_route_goal.target_seg)
		return;
	if (escort_seeking_station() && (Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER ||
	                                 Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_REPAIR_CENTER)) {
		escort_route_align_station(objp, last, ai->path_length);
		return;
	}
	if (Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL &&
	    !Escort_route_goal.door_requires_shot) {
		const int n = Escort_route_goal.objective_object;
		if ((Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_ENERGY_PICKUP ||
		     Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_SHIELD) &&
		    escort_object_available(n)) {
			if (Escort_route_goal.objective_seg != last->segnum)
				escort_finish_supply(objp, last, allocated, n);
			else if (Objects[n].segnum == last->segnum && ai->path_length == 1) {
				/* A carrier can drop supplies far from the only waypoint.
				 * Keep it unless both actors can reach the item directly. */
				const object *target = &Objects[n];
				if (target->type != OBJ_POWERUP || objp->segnum != last->segnum ||
					ConsoleObject->segnum != last->segnum ||
					vm_vec_dist(&last->point, &target->pos) - ConsoleObject->size < target->size)
					return;
				object probe = { 0 };
				probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
				probe.segnum = last->segnum;
				probe.pos = target->pos;
				if (check_obj_seg(&probe) && !route_object_intersects_blocking_wall(&probe) &&
					guidebot_route_waypoint_leg_clear(objp, &objp->pos, probe.segnum, &probe.pos) &&
					guidebot_route_waypoint_leg_clear(ConsoleObject, &ConsoleObject->pos, probe.segnum, &probe.pos))
					last->point = probe.pos;
			} else if (Objects[n].segnum == last->segnum) {
				escort_route_align_shallow_pickup(objp, last, &Objects[n]);
				guidebot_route_adjust_pickup(objp, &Objects[n]);
			}
			return;
		}
		if (Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_HOSTAGE &&
		    Escort_route_goal.objective_seg != last->segnum && Escort_request_search.rescue_from == last->segnum &&
		    Escort_request_search.rescue_room == Escort_route_goal.objective_seg && escort_object_available(n)) {
			escort_route_finish_rescue(objp, last, allocated, &Escort_objects.rescue_position);
			return;
		}
		if (n < 0 || n > Highest_object_index || Objects[n].segnum != last->segnum)
			return;
		const object *target = &Objects[n];
		if ((Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY ||
		     Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_POWERUP_CARRIER ||
		     Escort_route_goal.objective_kind == ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER) && target->type == OBJ_ROBOT)
			escort_route_align_carrier_approach(objp, last, ai->path_length);
		else if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_POWERUP && ai->path_length > 1 &&
		         Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP &&
		         target->type == OBJ_POWERUP && !(target->flags & (OF_SHOULD_BE_DEAD | OF_EXPLODING | OF_DESTROYED)) &&
		         vm_vec_dist(&last->point, &target->pos) - ConsoleObject->size >= target->size)
			escort_route_align_pickup_approach(objp, last, target);
		else if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY && ai->path_length > 1 &&
		         Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY &&
		         target->type == OBJ_POWERUP && !(target->flags & OF_SHOULD_BE_DEAD) &&
		         !(Players[Player_num].flags & escort_route_key_flag(Escort_route_goal.objective_key_index)) &&
		         target->id == escort_route_key_powerup_id(Escort_route_goal.objective_key_index)) {
			escort_route_align_pickup_approach(objp, last, target);
			/* A key centered exactly on an open portal may resolve to
			 * its neighbor. Keep contact on the approach side. */
			if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN && target->size > 0 &&
			    vm_vec_equal(&last->point, &target->pos) &&
			    get_seg_masks(&target->pos, last->segnum, target->size, __FILE__, __LINE__).facemask &&
			    !guidebot_route_legs_clear(objp, last - 1, 2)) {
				vms_vector incoming;
				if (vm_vec_normalized_dir(&incoming, &last[-1].point, &target->pos) > target->size) {
					point_seg trial[2] = { last[-1], *last };
					vm_vec_scale_add(&trial[1].point, &target->pos, &incoming, target->size / 2);
					if (guidebot_route_legs_clear(objp, trial, 2))
						last->point = trial[1].point;
				}
			}
		}
		return;
	}
	/* A narrow firing room may have a valid entrance but an obstructed
	 * center. Reuse only the selected stance, after checking the final leg
	 * of the actual polished companion path at the larger actor radius. */
	const int *position = guidebot_goal_switch_position(&Escort_request_search, Escort_route_goal.objective_wall, last->segnum);
	if (!position)
		return;
	object probe = { 0 };
	probe.size = objp->size > ConsoleObject->size ? objp->size : ConsoleObject->size;
	probe.segnum = last->segnum;
	probe.pos.x = position[0];
	probe.pos.y = position[1];
	probe.pos.z = position[2];
	const int start = ai->path_length > 1 ? last[-1].segnum : objp->segnum;
	const vms_vector *from = ai->path_length > 1 ? &last[-1].point : &objp->pos;
	if (route_object_intersects_blocking_wall(&probe))
		return;
	/* The guided return stance can be the safe landing through an
	 * open mouth. The room center in between may hit the adjacent grate. */
	if (ai->path_length >= 3 && start == last->segnum && last[-2].segnum != start && escort_get_guided_return_path()) {
		point_seg arrival[2] = { last[-2], *last };
		arrival[1].point = probe.pos;
		const int side = find_connect_side(&Segments[start], &Segments[arrival[0].segnum]);
		if (side >= 0 && (WALL_IS_DOORWAY(&Segments[arrival[0].segnum], side) & WID_FLY_FLAG) &&
		    guidebot_route_legs_clear(objp, arrival, 2)) {
			last[-1] = arrival[1];
			--ai->path_length;
			return;
		}
	}
	if (guidebot_route_waypoint_leg_clear(objp, from, start, &probe.pos)) {
		last->point = probe.pos;
		return;
	}
	/* Keep the certified turn if replacing it cuts through the wall.
	 * Append only into our reservation or at the end of the pool. */
	if (escort_requested_object() &&
	    Escort_route_goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	    ai->path_length < Max_escort_length && ai->hide_index + ai->path_length < MAX_POINT_SEGS &&
	    (ai->path_length < allocated || Point_segs + ai->hide_index + allocated == Point_segs_free_ptr)) {
		point_seg bend[2] = { *last, *last };
		bend[1].point = probe.pos;
		if (guidebot_route_waypoint_leg_clear(objp, from, start, &last->point) && guidebot_route_legs_clear(objp, bend, 2)) {
			last[1] = bend[1];
			++ai->path_length;
			if (ai->path_length > allocated)
				Point_segs_free_ptr += ai->path_length - allocated;
			return;
		}
	}
	/* The inset crossing of a narrow turn can block the final
	 * approach. Slide it toward the recess only when the two
	 * new legs fit and all points keep their rooms. */
	if (Escort_special_goal != ESCORT_GOAL_HOSTAGE || ai->path_length < 3 || start != last->segnum ||
	    Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL ||
	    !escort_valid_wall(Escort_route_goal.objective_wall))
		return;
	const int face = Walls[Escort_route_goal.objective_wall].segnum;
	if (!escort_valid_segment(face) || !escort_valid_segment(start) || !escort_valid_segment(last[-2].segnum))
		return;
	const int side = find_connect_side(&Segments[face], &Segments[start]);
	if (side < 0 || !(WALL_IS_DOORWAY(&Segments[start], side) & WID_FLY_FLAG))
		return;
	vms_vector mouth;
	compute_center_point_on_side(&mouth, &Segments[start], side);
	object turn = { 0 };
	turn.size = probe.size;
	turn.segnum = start;
	vm_vec_avg(&turn.pos, from, &mouth);
	if (find_point_seg(&turn.pos, start) == start && !route_object_intersects_blocking_wall(&turn) &&
	    guidebot_route_waypoint_leg_clear(objp, &last[-2].point, last[-2].segnum, &turn.pos) &&
	    guidebot_route_waypoint_leg_clear(objp, &turn.pos, start, &probe.pos)) {
		last[-1].point = turn.pos;
		last->point = probe.pos;
	}
}

unsigned int escort_route_energy_search_count(void)
{
	return Escort_request_search_count;
}

/* Index loose objects once, sharing the search's work and time limits.
 * A door, key or trigger event can reuse the index. Only a matching
 * object event or replacement of the command invalidates it. */
static int escort_index_requested_objects(guidebot_route_certifier_budget *budget)
{
	if (Escort_objects.next < 0) {
		Escort_objects.preferred = 0;
		memset(Escort_objects.by_room, 0, sizeof(Escort_objects.by_room));
		Escort_objects.count = Highest_object_index + 1;
		Escort_objects.next = 0;
		Escort_objects.carrier_count = 0;
		Escort_objects.has_loose = 0;
		Escort_objects.phoenix_source_count = 0;
		Escort_objects.smart_source_count = 0;
	}
	while (Escort_objects.next < Escort_objects.count) {
		if (!budget->work_limit || (budget->clock_us && budget->clock_us(budget->clock_user) >= budget->deadline_us))
			return 0;
		--budget->work_limit;
		const int n = Escort_objects.next++;
		if (n <= Highest_object_index && Escort_objects.goal == ESCORT_GOAL_HOSTAGE &&
		    Escort_objects.phoenix_source_count < GUIDEBOT_GUIDED_DOORS && escort_phoenix_source(&Objects[n]))
			Escort_objects.phoenix_sources[Escort_objects.phoenix_source_count++] = (unsigned short) n;
		if (n <= Highest_object_index && Escort_objects.goal == ESCORT_GOAL_HOSTAGE && EMULATING_D1 &&
		    Escort_objects.smart_source_count < GUIDEBOT_GUIDED_DOORS && escort_smart_source(&Objects[n]))
			Escort_objects.smart_sources[Escort_objects.smart_source_count++] = (unsigned short) n;
		if (n <= Highest_object_index && escort_resource_carrier(&Objects[n]))
			Escort_objects.carriers[Escort_objects.carrier_count++] = (unsigned short) n;
		else if (escort_object_available(n)) {
			Escort_objects.by_room[Objects[n].segnum] = (unsigned short) (n + 1);
			Escort_objects.has_loose = 1;
		}
	}
	return budget->work_limit != 0;
}

static int escort_hidden_transition(int wall_num)
{
	if (!escort_request_wall(wall_num) || !Escort_request_search.observed_wall[wall_num])
		return 0;
	const wall *w = &Walls[wall_num];
	if (w->clip_num < 0 || w->clip_num >= Num_wall_anims || !(WallAnims[w->clip_num].flags & WCF_HIDDEN))
		return 0;
	if (w->state == WALL_DOOR_CLOSING)
		return guidebot_goal_missed_face(&Escort_request_search, wall_num);
	if (w->state != WALL_DOOR_OPENING || (w->flags & WALL_DOOR_OPENED) ||
	    !escort_valid_segment(w->segnum) || w->sidenum < 0 || w->sidenum >= MAX_SIDES_PER_SEGMENT)
		return 0;
	const int child = Segments[w->segnum].children[w->sidenum];
	/* The closed-door alcove check no longer applies, but the
	 * player cannot see through the opening yet. Wait only for
	 * the sole entrance of a room with a missed switch shot. */
	if (!escort_valid_segment(child))
		return 0;
	int entrances = 0, missed = 0;
	for (int s = 0; s < MAX_SIDES_PER_SEGMENT; ++s) {
		const int source = Segments[child].sides[s].wall_num;
		if (Segments[child].children[s] >= 0)
			++entrances;
		if (escort_request_wall(source) && Walls[source].trigger >= 0 &&
		    guidebot_goal_missed_face(&Escort_request_search, source))
			missed = 1;
	}
	return entrances == 1 && missed;
}

static int escort_waiting_on_blast(int room, int side)
{
	const int w = Segments[room].sides[side].wall_num;
	return escort_request_wall(w) && Walls[w].type == WALL_BLASTABLE &&
	       !(Walls[w].flags & WALL_BLASTED) && Escort_request_search.observed_wall[w];
}

/* A temporarily transparent face can hide every path to a pickup.
 * Only on a failed search, check the bounded lists of moving walls.
 * Reopening or restoring the closed texture wakes this request. */
static int escort_request_waits_for_wall(void)
{
	if (!Escort_objects.has_loose && !Escort_objects.has_carrier)
		return 0;
	/* Damage can retire the action before the passage opens. The
	 * explosion publishes a second wall event on both faces. */
	for (int i = 0; i < MAX_EXPLODING_WALLS; ++i) {
		const int room = expl_wall_list[i].segnum;
		if (!escort_valid_segment(room))
			continue;
		const int side = expl_wall_list[i].sidenum;
		if (side < 0 || side >= MAX_SIDES_PER_SEGMENT)
			continue;
		if (escort_waiting_on_blast(room, side))
			return 1;
		const int other = Segments[room].children[side];
		if (escort_valid_segment(other)) {
			const int back = find_connect_side(&Segments[room], &Segments[other]);
			if (back >= 0 && back < MAX_SIDES_PER_SEGMENT && escort_waiting_on_blast(other, back))
				return 1;
		}
	}
	for (int i = 0; i < Num_open_doors && i < MAX_DOORS; ++i) {
		const active_door *door = &ActiveDoors[i];
		for (int p = 0; p < door->n_parts && p < 2; ++p)
			if (escort_hidden_transition(door->front_wallnum[p]) ||
			    escort_hidden_transition(door->back_wallnum[p]))
				return 1;
	}
	return 0;
}

/* Use the usual station order only after a missing pickup or
 * exhausted object search. A pending drop or an opening wall
 * still belongs to the original command. */
int escort_route_try_refill(void)
{
	if (Escort_special_goal != ESCORT_GOAL_ENERGY || (Game_mode & GM_MULTI) ||
	    Player_is_dead || Players[Player_num].energy >= INITIAL_ENERGY)
		return 0;
	for (int i = 0; i < Num_fuelcenters; ++i) {
		const int room = Station[i].segnum;
		if (Station[i].Type != SEGMENT_IS_FUELCEN || room < 0 || room >= Num_segments ||
		    Segment2s[room].special != SEGMENT_IS_FUELCEN)
			continue;
		escort_route_clear_goal();
		Escort_special_goal = ESCORT_GOAL_ENERGYCEN;
		Escort_goal_index = -1;
		invalidate_escort_goal();
		buddy_goal_message("No reachable energy pickups. Finding ENERGY CENTER.");
		return 1;
	}
	return 0;
}

static int escort_decline_requested_object(void)
{
	if (Escort_objects.has_repair && escort_seeking_station() && !escort_needs_repair()) {
		/* Withdrawing a repair at the cap is not a route failure. */
		escort_goal_message_reset();
		Escort_goal_index = -1;
	} else if (escort_route_is_marker_request(Escort_objects.goal)) {
		escort_decline_marker();
		Escort_goal_index = -2;
	} else {
		const char *name = Escort_objects.goal == ESCORT_GOAL_ENERGY ? "ENERGY" : "SHIELD";
		buddy_goal_message("Can't reach %s.", Escort_objects.goal == ESCORT_GOAL_HOSTAGE ? "HOSTAGE" : name);
		Escort_goal_index = -2;
	}
	Escort_special_goal = -1;
	escort_route_clear_goal();
	invalidate_escort_goal();
	return 0;
}

/* The native path builder needs the pending goal's permissions, but
 * should not expose its unverified center points to either actor. */
static int escort_closing_blast_in_room(int room)
{
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int wall = Segments[room].sides[side].wall_num;
		if (!escort_valid_wall(wall) || Walls[wall].segnum != room || Walls[wall].sidenum != side ||
		    Walls[wall].type != WALL_BLASTABLE || !(Walls[wall].flags & WALL_BLASTED))
			continue;
		const int trigger = wall_trigger_index(Walls[wall].trigger);
		if (trigger >= 0 && trigger < Num_triggers && Triggers[trigger].type == TT_CLOSE_WALL &&
		    (WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG))
			return wall;
	}
	return -1;
}

static int escort_nearby_closing_blast(int room)
{
	const int local = escort_closing_blast_in_room(room);
	if (local >= 0)
		return local;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int child = Segments[room].children[side];
		if (!escort_valid_segment(child) || !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG))
			continue;
		const int wall = escort_closing_blast_in_room(child);
		if (wall >= 0)
			return wall;
	}
	return -1;
}

static int escort_begin_recess_path(const escort_route_goal *goal, const level_metadata_route_step *step, int closing_wall)
{
	enum { MAX_RECESS_DEPTH = 72 };
	if (!escort_is_companion_object(Buddy_objnum) || !ConsoleObject ||
	    (step && (!step->activation_pos_valid || goal->target_seg == goal->objective_seg)))
		return 0;
	const object *pilot = ConsoleObject;
	object *buddy = &Objects[Buddy_objnum];
	const int depth = min(Max_escort_length, MAX_RECESS_DEPTH);
	if (buddy->segnum != pilot->segnum || depth < 1 ||
	    Point_segs_free_ptr - Point_segs + 2 * depth + 3 >= MAX_POINT_SEGS)
		return 0;
	const escort_route_goal previous = Escort_route_goal;
	Escort_route_goal = *goal;
	point_seg *path = Point_segs_free_ptr;
	short count = 0;
	/* A required firing approach is certified over multiple frames.
	 * Give a repeated request from the same pose the same corridor.
	 * Optional recovery after a blast keeps its normal tie breaking. */
	const int result = create_guidebot_route_path_points(
	    buddy, buddy->segnum, goal->target_seg, path, &count, depth, step ? 0 : 1, 1);
	Escort_route_goal = previous;
	if (result < 0 || count < 2 || path[count - 1].segnum != goal->target_seg)
		return 0;
	if (closing_wall >= 0) {
		const int room = Walls[closing_wall].segnum;
		const int side = Walls[closing_wall].sidenum;
		const int next = Segments[room].children[side];
		int crosses = 0;
		for (int i = 0; i + 1 < count; ++i)
			if (path[i].segnum == room && path[i + 1].segnum == next)
				crosses = 1;
		if (!crosses)
			return 0;
	}
	path[0].point = pilot->pos;
	if (step)
		path[count - 1].point = (vms_vector) { step->activation_pos[0], step->activation_pos[1], step->activation_pos[2] };
	if (!guidebot_recess_path_begin(buddy, path, count, closing_wall))
		return 0;
	Escort_recess.goal = *goal;
	Escort_recess.buddy_signature = buddy->signature;
	Escort_recess.optional = closing_wall >= 0;
	Escort_recess.state = ESCORT_RECESS_PENDING;
	return 1;
}

int escort_uses_recess_path(const object *buddy, int goal)
{
	return buddy && Escort_recess.state == ESCORT_RECESS_READY && Escort_route_goal.active &&
	       buddy->signature == Escort_recess.buddy_signature &&
	       Escort_route_goal.objective_wall == Escort_recess.goal.objective_wall &&
	       goal == Escort_recess.goal.target_seg;
}

int escort_copy_recess_path(const object *buddy, int goal, point_seg *path, int capacity)
{
	if (!escort_uses_recess_path(buddy, goal))
		return 0;
	const int count = guidebot_recess_path_copy_current(buddy, path, capacity);
	return count ? count : -1;
}

/* A direct lookup runs before the indexed request owns the command. */
static int escort_live_hostage(int index)
{
	return index >= 0 && index <= Highest_object_index && Objects[index].type == OBJ_HOSTAGE &&
	       !(Objects[index].flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) &&
	       escort_valid_segment(Objects[index].segnum) && Objects[index].segnum < LEVEL_METADATA_MAX_SEGMENTS;
}

/* A ship can touch an item before crossing the opening. Require
 * a full-size sweep in the approach room and the player's actual
 * first collision with the selected object. */
static int escort_check_contact(object *probe, vms_vector *start, int index)
{
	const object *target = &Objects[index];
	if (!check_obj_seg(probe) || route_object_intersects_blocking_wall(probe) ||
	    vm_vec_dist(&probe->pos, &target->pos) - ConsoleObject->size >= target->size)
		return 0;
	fvi_query q = { 0 };
	fvi_info hit = { 0 };
	q.p0 = start;
	q.p1 = &probe->pos;
	q.startseg = probe->segnum;
	q.rad = probe->size;
	q.thisobjnum = -1;
	q.flags = FQ_GET_SEGLIST;
	if (find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != probe->segnum ||
	    hit.n_segs != 1 || hit.seglist[0] != probe->segnum)
		return 0;
	q.flags = FQ_CHECK_OBJS;
	q.thisobjnum = ConsoleObject - Objects;
	q.rad = ConsoleObject->size;
	if (find_vector_intersection(&q, &hit) != HIT_OBJECT || hit.hit_object != index || hit.hit_seg != probe->segnum)
		return 0;
	return 1;
}

static int escort_reach_contact(int from, int side, int index, vms_vector *position, int supply)
{
	if (!ConsoleObject || !escort_is_companion_object(Buddy_objnum))
		return 0;
	const object *target = &Objects[index];
	if (target->segnum != Segments[from].children[side] || target->size <= 0)
		return 0;
	object probe = { 0 };
	probe.size = ConsoleObject->size > Objects[Buddy_objnum].size ? ConsoleObject->size : Objects[Buddy_objnum].size;
	probe.segnum = from;
	vms_vector start, dir;
	compute_segment_center(&start, &Segments[from]);
	if (!vm_vec_normalized_dir(&dir, &start, &target->pos))
		return 0;
	for (int i = 1; i <= 2; ++i) {
		const fix offset = supply ? target->size + ConsoleObject->size / (i + 1) : target->size / i;
		vm_vec_scale_add(&probe.pos, &target->pos, &dir, offset);
		if (escort_check_contact(&probe, &start, index)) {
			*position = probe.pos;
			return 1;
		}
	}
	return 0;
}

static int escort_reach_hostage(int from, int side, int index)
{
	return escort_live_hostage(index) && escort_reach_contact(from, side, index, &Escort_objects.rescue_position, 0);
}

/* A supply can sit just inside a recess whose back wall is closer
 * than the ship radius. Guide to actual collision on the open side,
 * without treating the closed wall as passable. */
static int escort_supply_approach(int index, escort_contact *contact)
{
	if (!ConsoleObject || (Game_mode & GM_MULTI) ||
	    (Escort_special_goal != ESCORT_GOAL_ENERGY && Escort_special_goal != ESCORT_GOAL_SHIELD) ||
	    index < 0 || index > Highest_object_index)
		return -1;
	const object *target = &Objects[index];
	const int room = target->segnum;
	if (target->type != OBJ_POWERUP || target->id != escort_requested_powerup_id(Escort_special_goal) ||
	    target->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED) || !escort_valid_segment(room))
		return -1;
	object probe = { 0 };
	probe.segnum = room;
	probe.size = ConsoleObject->size;
	compute_segment_center(&probe.pos, &Segments[room]);
	int blocked, side;
	if (!route_object_blocking_face(&probe, &blocked, &side) || blocked != room || side < 0)
		return -1;
	/* Constrain the fallback to a center squeezed between opposing
	 * faces. A single clipped slope has an in-room adjustment. */
	if (!(get_seg_masks(&probe.pos, room, probe.size, __FILE__, __LINE__).sidemask & (1 << Side_opposite[side])))
		return -1;
	probe.pos = target->pos;
	if (!route_object_intersects_blocking_wall(&probe))
		return -1;
	const int w = Segments[room].sides[side].wall_num;
	int entry = Side_opposite[side];
	if (w < 0) {
		if (Segments[room].children[entry] != -1)
			return -1;
		/* A shallow dead end can be too low for either center
		 * but still allow contact through its only opening. */
		entry = -1;
		for (int j = 0; j < MAX_SIDES_PER_SEGMENT; ++j) {
			if (Segments[room].children[j] < 0)
				continue;
			if (entry >= 0)
				return -1;
			entry = j;
		}
		if (entry < 0)
			return -1;
	} else if (w >= Num_walls || Walls[w].type != WALL_CLOSED)
		return -1;
	const int from = Segments[room].children[entry];
	if (!escort_valid_segment(from) || Segments[room].sides[entry].wall_num >= 0)
		return -1;
	const int reverse = find_connect_side(&Segments[room], &Segments[from]);
	if (reverse < 0 || Segments[from].sides[reverse].wall_num >= 0)
		return -1;
	escort_contact scratch;
	if (!contact)
		contact = &scratch;
	contact->needs_turn = 0;
	if (escort_reach_contact(from, reverse, index, &contact->point, 1))
		return from;
	if (!escort_is_companion_object(Buddy_objnum))
		return -1;
	/* Line up with an off-center pickup in the approach room
	 * first. Confirm the turn and the first actual collision. */
	vms_vector center, dir, offset;
	compute_segment_center(&center, &Segments[from]);
#ifdef COMPACT_SEGS
	get_side_normal(&Segments[from], reverse, 0, &dir);
#else
	dir = Segments[from].sides[reverse].normals[0];
#endif
	probe.segnum = from;
	probe.size = ConsoleObject->size > Objects[Buddy_objnum].size ? ConsoleObject->size : Objects[Buddy_objnum].size;
	vm_vec_sub(&offset, &center, &target->pos);
	vm_vec_scale_add(&probe.pos, &target->pos, &dir, vm_vec_dot(&offset, &dir));
	if (!check_obj_seg(&probe) || route_object_intersects_blocking_wall(&probe))
		return -1;
	vms_vector turn = probe.pos;
	fvi_query q = { 0 };
	fvi_info hit = { 0 };
	q.p0 = &center;
	q.p1 = &turn;
	q.rad = probe.size;
	q.startseg = from;
	q.thisobjnum = ConsoleObject - Objects;
	q.flags = FQ_CHECK_OBJS | FQ_GET_SEGLIST;
	if (find_vector_intersection(&q, &hit) != HIT_NONE || hit.hit_seg != from || hit.n_segs != 1)
		return -1;
	vm_vec_scale_add(&probe.pos, &target->pos, &dir, target->size + 31 * ConsoleObject->size / 32);
	if (!escort_check_contact(&probe, &turn, index))
		return -1;
	contact->point = probe.pos;
	contact->turn = turn;
	contact->needs_turn = 1;
	return from;
}

/* Keep the command across intermediate actions. A completed or blocked
 * search costs no graph work until a relevant world notification arrives. */
int escort_route_prepare_destination(void)
{
	if (!escort_route_has_local_authority() || !ConsoleObject || !escort_valid_segment(ConsoleObject->segnum) ||
	    ConsoleObject->segnum >= LEVEL_METADATA_MAX_SEGMENTS)
		return 0;
	const int player_room = ConsoleObject->segnum;
	const int object_request = escort_requested_object();

	const int selected = Escort_objects.selected;
	const int phoenix_owner = Escort_objects.phoenix_owner;
	if (object_request && phoenix_owner >= 0 && phoenix_owner <= Highest_object_index) {
		const object *owner = &Objects[phoenix_owner];
		if (owner->type == OBJ_ROBOT && owner->signature == Escort_objects.phoenix_signature &&
		    !(owner->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) &&
		    ((owner->flags & OF_EXPLODING) || (owner->control_type == CT_AI && owner->ctype.ai_info.dying_start_time))) {
			if (Escort_route_goal.active) {
				escort_route_goal_initialize(&Escort_route_goal);
				Escort_goal_index = -1;
				invalidate_escort_goal();
			}
			return 0;
		}
	}
	/* The native death animation can precede the item creation event by
	 * several frames. Keep this request while its exact owner is dying. */
	if (object_request && Escort_objects.definition_carriers && selected >= 0 && selected <= Highest_object_index) {
		const object *owner = &Objects[selected];
		if (owner->type == OBJ_ROBOT && owner->signature == Escort_objects.signature && owner->contains_count <= 0 &&
		    !(owner->flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) &&
		    ((owner->flags & OF_EXPLODING) || (owner->control_type == CT_AI && owner->ctype.ai_info.dying_start_time))) {
			if (Escort_route_goal.active) {
				escort_route_goal_initialize(&Escort_route_goal);
				Escort_goal_index = -1;
				invalidate_escort_goal();
			}
			return 0;
		}
	}
	const int supply = Escort_objects.goal == ESCORT_GOAL_ENERGY || Escort_objects.goal == ESCORT_GOAL_SHIELD;
	/* Keep the capability stable across both search passes. The extended
	 * search uses it only after the ordinary loose-pickup approaches fail. */
	const int staged_reactor = Current_level_num > 0 && object_request && supply;
	const int allow_reactor = (Current_level_num < 0 && (!object_request || Escort_objects.goal == ESCORT_GOAL_HOSTAGE || supply)) ||
	                          staged_reactor;
	const level_metadata_route_step *reactor = allow_reactor && Control_center_present && !Control_center_destroyed && !(Game_mode & GM_MULTI)
	                                           ? level_metadata_station_reactor_step(staged_reactor)
	                                           : NULL;
	const level_metadata_route_step *boss = object_request && Escort_objects.goal == ESCORT_GOAL_HOSTAGE &&
	                                         !Control_center_present && !Control_center_destroyed &&
	                                         !EMULATING_D1 && !(Game_mode & GM_MULTI)
	                                         ? level_metadata_hostage_boss_step() : NULL;
	const int station_reactor = boss ? 1 : level_metadata_station_reactor_laser(reactor);
	if (Escort_request_status >= 0 && Escort_request_search.observed_reactor &&
	    (Escort_request_status != GUIDEBOT_ROUTE_CERTIFIER_VALID || Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_REACTOR) &&
	    Escort_request_search.station_reactor != station_reactor)
		Escort_request_dirty = 1;
	/* Withdraw published or pending repairs at the cap. A mixed
	 * search keeps its pickup progress and checks the cap at dispatch. */
	if (object_request && selected < 0 && Escort_objects.has_repair && !Escort_request_dirty &&
	    (escort_seeking_station() || Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID) && !escort_needs_repair())
		return escort_decline_requested_object();
#ifdef DXX_XL_RUNTIME
	if (Escort_request_status >= 0 && Escort_request_search.remote.pair_laser &&
	    Escort_request_search.remote.pair_laser != level_metadata_pair_laser())
		Escort_request_dirty = 1;
#endif
	if (Escort_request_status >= 0 && Escort_request_search.remote.grille_laser &&
	    Escort_request_search.remote.grille_laser != level_metadata_grille_laser())
		Escort_request_dirty = 1;
	if (Escort_request_status >= 0 && Escort_request_search.door_laser &&
	    Escort_request_search.door_laser != level_metadata_door_laser())
		Escort_request_dirty = 1;
	if (Escort_request_status >= 0 && Escort_request_search.phoenix_index &&
	    Escort_request_search.phoenix_supply != level_metadata_phoenix_supply(Escort_request_search.phoenix_index))
		Escort_request_dirty = 1;
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_request_search.phoenix_door_trials &&
	    Escort_route_goal.requires_phoenix && escort_phoenix_stock(-1, NULL) != 1)
		Escort_request_dirty = 1;
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_request_search.stock_door_supply &&
	    (Escort_request_search.stock_door_supply == 1) != (Players[Player_num].secondary_ammo[SMART_INDEX] > 0))
		Escort_request_dirty = 1;
	if (object_request && Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID && Escort_objects.guided_next >= 0 &&
	    !level_metadata_guided_pair(Escort_objects.guided_source, Escort_objects.guided_next))
		Escort_request_dirty = 1;
	if (Escort_request_status >= 0 && Escort_request_search.guided_supply &&
	    Escort_request_search.guided_supply != level_metadata_guided_supply(Escort_request_search.guided_source))
		Escort_request_dirty = 1;
    /* A newly eligible carrier may have been the only normal
     * approach before the wider search found a loose pickup.
     * Recheck once on crossing the drop limit, as for a direct carrier. */
    if (object_request && Escort_request_status >= 0 && Escort_objects.watch_amount &&
	    (selected < 0 || Escort_objects.watch_direct ||
         (Escort_objects.extended && Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID)) && escort_below_drop_limit())
		Escort_request_dirty = 1;
	if (object_request && selected >= 0 && selected <= Highest_object_index &&
	    (!Escort_request_dirty || Escort_objects.next >= 0) &&
	    Objects[selected].signature == Escort_objects.signature && (Objects[selected].flags & OF_EXPLODING) &&
	    !(Objects[selected].flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) && escort_resource_carrier(&Objects[selected]) && escort_below_drop_limit()) {
		/* A door or inventory change does not end the secondary explosion.
		 * Stop guiding to its owner. A matching object event invalidates
		 * the index and releases this wait, including removal without loot. */
		if (Escort_route_goal.active) {
			escort_route_goal_initialize(&Escort_route_goal);
			Escort_request_status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			Escort_goal_index = -1;
			invalidate_escort_goal();
		}
		return 0;
	}
	if (object_request && selected >= 0 &&
	    (!escort_object_available(selected) || Objects[selected].signature != Escort_objects.signature ||
	     (Objects[selected].type != OBJ_ROBOT && Escort_objects.by_room[Objects[selected].segnum] != selected + 1))) {
		Escort_objects.next = -1;
		Escort_request_dirty = 1;
	}
	/* Crossing an unobserved barrier (including a teleport) can change
	 * components with no door or inventory event. Ordinary movement inside
	 * the accessible region leaves a finished decision intact. */
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID || Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_INVALID) {
		if (!escort_request_room_reachable(player_room))
			Escort_request_dirty = 1;
	}
	if (Escort_request_dirty) {
		if (Escort_request_slice_time == GameTime64)
			return 0;
		guidebot_cancel_goal_search(&Escort_request_search);
		guidebot_recess_path_cancel();
		Escort_recess.state = 0;
		Escort_request_status = -1;
		Escort_request_dirty = 0;
		Escort_objects.selected = -1;
		Escort_objects.extended = 0;
		escort_route_goal_initialize(&Escort_route_goal);
		Escort_goal_index = -1;
		invalidate_escort_goal();
	}
	if (Escort_station_closing >= 0) {
		/* Do not keep flying towards the blocked portal. A reversal,
		 * lock change or new starting room releases the wait too. */
		if (!object_request && Escort_request_status < 0 && player_room == Escort_request_search.start &&
		    escort_station_door_closing(Escort_station_closing))
			return 0;
		Escort_station_closing = -1;
	}
	if (Escort_recess.state == ESCORT_RECESS_PENDING) {
		if (Escort_request_slice_time == GameTime64)
			return 0;
		Escort_request_slice_time = GameTime64;
		const int status = guidebot_recess_path_step(&Objects[Buddy_objnum], Escort_recess.optional ? 16 : 8);
		if (!status)
			return 0;
		if (status < 0 && !Escort_recess.optional)
			return escort_decline_requested_object();
		Escort_recess.state = status > 0 ? ESCORT_RECESS_READY : 0;
		escort_route_publish_goal(&Escort_recess.goal);
		invalidate_escort_goal();
		return 1;
	}
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_VALID)
		return Escort_route_goal.active;
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_INVALID ||
	    (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_PENDING && Escort_request_slice_time == GameTime64))
		return 0;
	const level_metadata_scan_view *current = level_metadata_route_view_current(Buddy_objnum);
	if (!current)
		return 0;
	/* Use the player's component for the decision, then project the
	 * objective onto the companion's physically reachable frontier. */
	level_metadata_scan_view view = *current;
	/* Do not restart a long search on every room change. Check the
	 * resulting component before publishing it. */
	guidebot_route_certifier_clock clock_us = NULL;
#ifdef __ANDROID__
	clock_us = escort_request_clock_us;
#endif
	if (Escort_request_status < 0) {
		++Escort_request_search_count;
		Escort_objects.last_carrier = -1;
		Escort_objects.has_carrier = 0;
		Escort_objects.watch_direct = Escort_objects.watch_amount = 0;
	}
	Escort_request_slice_time = GameTime64;
	guidebot_route_certifier_budget budget = { clock_us, NULL, 0, 512 };
	if (object_request) {
		Escort_request_status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		if (clock_us)
			budget.deadline_us = clock_us(NULL) + 2000;
		if (!escort_index_requested_objects(&budget))
			return 0;
	}
	const int facility = escort_seeking_station();
	if (object_request && facility && !escort_needs_repair())
		return escort_decline_requested_object();
	/* Preserve an ordinary object approach before considering remote
	 * switches that can change the order of reachable rooms. */
	const int extended = facility || escort_route_is_marker_request(Escort_objects.goal) || Escort_objects.extended;
	Escort_request_search.prepared = extended ? level_metadata_get_canonical_state() : NULL;
	Escort_request_search.station_reactor = station_reactor;
	Escort_request_search.reactor_step = boss ? boss : (staged_reactor ? reactor : NULL);
	Escort_request_search.reactor_hit = level_metadata_station_reactor_hit;
	Escort_request_search.after_open = level_metadata_switch_after_open;
	Escort_request_search.prepared_reachable = level_metadata_prepared_pose_reachable;
	Escort_request_search.phoenix_approach = extended ? level_metadata_phoenix_approach : NULL;
	const int hostage_rebound = extended && object_request && Escort_objects.goal == ESCORT_GOAL_HOSTAGE &&
							 (Escort_objects.phoenix_source_count || (Players[Player_num].primary_weapon_flags & HAS_FLAG(PHOENIX_INDEX)));
	Escort_request_search.phoenix_stock = hostage_rebound ? escort_phoenix_stock : NULL;
	Escort_request_search.phoenix_reverse_door = hostage_rebound ? level_metadata_phoenix_reverse_door : NULL;
	const int hostage_stock = extended && object_request && Escort_objects.goal == ESCORT_GOAL_HOSTAGE && EMULATING_D1 &&
	                          !(Game_mode & GM_MULTI) &&
	                          (Escort_objects.smart_source_count || Players[Player_num].secondary_ammo[SMART_INDEX] > 0);
	Escort_request_search.stock_door_probe = hostage_stock ? level_metadata_stock_door_probe_step : NULL;
	Escort_request_search.stock_missile_supply = hostage_stock ? escort_stock_missile_supply : NULL;
#ifdef DXX_XL_RUNTIME
	Escort_request_search.panel_hit = extended && xl_level_extensions_active() ? level_metadata_live_panel_hit : NULL;
	Escort_request_search.screened_pair = extended && object_request && !facility && !xl_level_extensions_active() ? level_metadata_screened_pair : NULL;
	Escort_request_search.edge_hit = extended && object_request && !facility && !xl_level_extensions_active() ? level_metadata_live_panel_hit : NULL;
#endif
	Escort_request_search.guided_approach = extended ? level_metadata_guided_approach : NULL;
	Escort_request_search.allow_guided_return = extended && object_request && !facility &&
	                                            ((supply && Escort_objects.has_loose) || Escort_objects.goal == ESCORT_GOAL_HOSTAGE) &&
	                                            level_metadata_guided_return_available();
	Escort_request_search.guided_pair = extended ? level_metadata_guided_pair : NULL;
	Escort_request_search.linked_shot = object_request && !facility && (extended || level_metadata_linked_door_active()) ? level_metadata_linked_shot : NULL;
    Escort_request_search.return_shot = extended ? level_metadata_return_shot : NULL;
	Escort_request_search.grille_shot = extended ? level_metadata_grille_shot : NULL;
	Escort_request_search.outside_shot = extended ? level_metadata_outside_shot : NULL;
	Escort_request_search.alcove_shot = extended ? level_metadata_check_alcove_shot : NULL;
	Escort_request_search.shutter = extended ? level_metadata_shutter_pose : NULL;
	Escort_request_search.unlock_door = extended ? level_metadata_unlock_door : NULL;
	Escort_request_search.switch_door = extended ? level_metadata_current_switch_door : NULL;
	Escort_request_search.grille_flare = extended && object_request && !facility ? level_metadata_grille_flare : NULL;
	Escort_request_search.recess_shot = extended ? level_metadata_current_recess_shot : NULL;
	Escort_request_search.door_approach = extended ? level_metadata_current_remote_door : NULL;
	Escort_request_search.reach_hostage = object_request && extended && Escort_objects.goal == ESCORT_GOAL_HOSTAGE ? escort_reach_hostage : NULL;
	Escort_request_search.transits = level_metadata_request_transits();
	view.start_segment = Escort_request_search.phase ? Escort_request_search.start : player_room;
	guidebot_requested_route route;
	if (!object_request)
		Escort_request_status = guidebot_find_live_station(&view, &Escort_request_search, &route, clock_us, NULL);
	else if (facility)
		Escort_request_status = guidebot_find_facility(&view, SEGMENT_IS_REPAIRCEN, &Escort_request_search, &route, &budget);
	else {
		int reactor_supply = 0;
		if (supply && extended && !Escort_objects.has_repair) {
			if (Escort_objects.has_loose)
				reactor_supply = GUIDEBOT_REACTOR_SUPPLY_LOOSE;
			else if (staged_reactor && Escort_objects.carrier_count && !Escort_objects.definition_carriers) {
				/* Observe an authored carrier at the cap. The live carrier
				 * callback keeps the order waiting until a drop is reliable. */
				reactor_supply = GUIDEBOT_REACTOR_SUPPLY_CARRIER;
			}
		}
		const guidebot_object_index goals = {
			Escort_objects.by_room, Escort_objects.carrier_count, escort_live_carrier,
			Escort_objects.has_repair ? escort_repair_room : NULL, 1,
			reactor_supply, Escort_objects.preferred
		};
		Escort_request_status = guidebot_find_indexed_object(&view, &goals, &Escort_request_search, &route, &budget);
	}
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_PENDING)
		return 0;
	if (!escort_request_room_reachable(player_room)) {
		Escort_request_dirty = 1;
		return 0;
	}
	if (Escort_request_status == GUIDEBOT_ROUTE_CERTIFIER_INVALID) {
		if (Escort_request_search.waiting_for_opening || (object_request && escort_request_waits_for_wall()))
			return 0;
		/* A known carrier cannot drop this supply at the current amount.
		 * Wider switch access cannot change that. Still consider loose
		 * items and repair centers before waiting for inventory to fall. */
		const int capped = object_request && Escort_objects.watch_amount && !escort_below_drop_limit();
		if (object_request && !extended && (Escort_objects.has_loose ||
		                                   (Escort_objects.carrier_count && (!capped || Escort_objects.has_repair)))) {
			/* Reuse the index. Begin the single wider pass on a later
			 * frame so it has its own work budget. */
			guidebot_cancel_goal_search(&Escort_request_search);
			Escort_objects.extended = 1;
			Escort_request_status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
			++Escort_request_search_count;
			Escort_objects.last_carrier = -1;
			return 0;
		}
		if (object_request && Escort_objects.has_loose && Escort_request_search.remote.return_blocker) {
			buddy_goal_message("Waiting for a clear shot.");
			return 0;
		}
		/* Keep a proved request when its supply disappears or the
		 * firing path is obstructed. An unrelated failed switch trial
		 * cannot hold a new request open. */
		/* Keep the previously certified second switch pending if
		 * the companion is temporarily in its firing line. */
		if (object_request && Escort_objects.has_loose && Escort_objects.guided_source >= 0 &&
		    Escort_request_search.guided_supply && (Escort_request_search.guided_source == Escort_objects.guided_source || Escort_request_search.guided_source == Escort_objects.guided_next)) {
			Escort_objects.guided_source = Escort_request_search.guided_source;
			buddy_goal_message("Waiting for guided missile access.");
			return 0;
		}
		/* Like a station, a placed marker can become reachable again
		 * on a later door or key event. Removal still ends the command. */
		if (object_request && escort_route_is_marker_request(Escort_objects.goal) && Escort_objects.has_loose) {
			buddy_goal_message("Can't reach marker %d yet.", Escort_objects.goal - ESCORT_GOAL_MARKER1 + 1);
			return 0;
		}
		/* Preserve a proven reactor dependency when the player is
		 * temporarily unable to fire. Resume on a capability change */
		if (object_request && Escort_objects.reactor_selected && Escort_objects.has_loose &&
		    Escort_request_search.observed_reactor && !station_reactor && !Control_center_destroyed)
			return 0;
		/* A known carrier can become eligible without moving. Keep the
		 * failed search dormant until its drop is reliable or the request
		 * changes. Never direct the player to a possible drop as a pickup. */
		if (capped) {
			buddy_goal_message("Waiting for %s below 100.", Escort_objects.goal == ESCORT_GOAL_ENERGY ? "energy" : "shields");
			return 0;
		}
		/* Start the replacement on a later frame, after both
		 * passes have ruled out a reachable supply. */
		if (object_request && extended && !Escort_route_goal.active && escort_route_try_refill())
			return 0;
		if (object_request)
			return escort_decline_requested_object();
		for (int i = 0; i < Num_fuelcenters; ++i)
			if (Station[i].Type == SEGMENT_IS_FUELCEN) {
				buddy_goal_message("Can't reach ENERGY CENTER yet.");
				return 0;
			}
		buddy_goal_message("No ENERGY CENTER in mine.");
		Escort_special_goal = -1;
		escort_route_clear_goal();
		invalidate_escort_goal();
		return 0;
	}
	escort_route_goal goal;
	const int repair = object_request && route.destination_object < 0;
	if (repair) {
		if (!Escort_objects.has_repair || !escort_needs_repair() || !escort_repair_room(route.destination))
			return escort_decline_requested_object();
	} else if (object_request) {
		const int target = route.destination_object;
		if (!escort_object_available(target) || Objects[target].segnum != route.destination) {
			Escort_objects.next = -1;
			Escort_request_dirty = 1;
			return 0;
		}
		/* A door may briefly expose the pickup directly, then
		 * close before the player gets there. Keep the same
		 * preference until the order or object index changes. */
		Escort_objects.preferred = supply && !Escort_objects.carrier_count && !Escort_objects.has_repair &&
		                                   Objects[target].type == OBJ_POWERUP &&
		                                   (route.has_prerequisite || Escort_objects.preferred == target + 1)
		                               ? target + 1
		                               : 0;
		Escort_objects.selected = target;
		Escort_objects.signature = Objects[target].signature;
		Escort_objects.reactor_selected = route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_REACTOR;
		Escort_objects.guided_source = Escort_request_search.guided_selected ? Escort_request_search.guided_source : -1;
		Escort_objects.guided_next = Escort_request_search.guided_selected && route.has_prerequisite &&
		                                     route.prerequisite.requires_guided_missile
		                                 ? Escort_request_search.guided_next
		                                 : -1;
	}
	if (route.has_prerequisite) {
		if (Escort_request_search.guided_selected && route.prerequisite.kind == LEVEL_METADATA_ROUTE_BLASTABLE_WALL)
			Escort_request_search.remote.grille_laser = level_metadata_grille_laser();
		if (escort_route_build_goal_for_step(&route.prerequisite, &goal) == ESCORT_GOAL_UNSPECIFIED) {
			if (object_request)
				return escort_decline_requested_object();
			Escort_request_status = GUIDEBOT_ROUTE_CERTIFIER_INVALID;
			return 0;
		}
		goal.requires_smart_missile = route.requires_smart_missile;
	} else {
		escort_route_goal_initialize(&goal);
		goal.active = 1;
		goal.objective_kind = ESCORT_ROUTE_OBJECTIVE_ENERGY_CENTER;
		goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE;
		goal.target_seg = goal.objective_seg = goal.guidance_seg = route.destination;
		if (repair) {
			goal.objective_kind = ESCORT_ROUTE_OBJECTIVE_REPAIR_CENTER;
			snprintf(goal.label, sizeof(goal.label), "repair center");
		} else if (object_request) {
			goal.objective_object = Escort_objects.selected;
			if (Objects[Escort_objects.selected].type == OBJ_ROBOT) {
				goal.objective_kind = ESCORT_ROUTE_OBJECTIVE_RESOURCE_CARRIER;
				snprintf(goal.label, sizeof(goal.label), "follow me to the robot carrying %s",
				         Escort_objects.goal == ESCORT_GOAL_ENERGY ? "energy" : "shields");
			} else if (escort_route_is_marker_request(Escort_objects.goal)) {
				goal.objective_kind = ESCORT_ROUTE_OBJECTIVE_MARKER;
				snprintf(goal.label, sizeof(goal.label), "marker %d", Escort_objects.goal - ESCORT_GOAL_MARKER1 + 1);
			} else if (Escort_objects.goal == ESCORT_GOAL_HOSTAGE) {
				goal.objective_kind = ESCORT_ROUTE_OBJECTIVE_HOSTAGE;
				if (Escort_request_search.rescue_room == route.destination && Escort_request_search.distance[route.destination] < 0)
					goal.target_seg = goal.guidance_seg = Escort_request_search.rescue_from;
				snprintf(goal.label, sizeof(goal.label), "hostage");
			} else {
				const int energy = Escort_objects.goal == ESCORT_GOAL_ENERGY;
				const int from = escort_supply_approach(Escort_objects.selected, NULL);
				if (from >= 0 && escort_request_room_reachable(from))
					goal.target_seg = goal.guidance_seg = from;
				goal.objective_kind = energy ? ESCORT_ROUTE_OBJECTIVE_ENERGY_PICKUP : ESCORT_ROUTE_OBJECTIVE_SHIELD;
				snprintf(goal.label, sizeof(goal.label), "%s", energy ? "energy" : "shield");
			}
		} else
			snprintf(goal.label, sizeof(goal.label), "energy center");
	}
	if (Escort_transfer.wall != -1 && (route.has_prerequisite || !escort_request_room_reachable(Escort_transfer.landing)))
		Escort_transfer.wall = -1;
#ifdef DXX_XL_RUNTIME
	/* A distant actor can switch to the ordinary return path before a
	 * fresh command (or restored partial path) gets its first projection.
	 * Give that projection one turn. Its existing flood decides the hint. */
	if (Escort_transfer.wall == -1 && (!object_request || escort_route_is_marker_request(Escort_special_goal)) && !route.has_prerequisite &&
	    !(Game_mode & GM_MULTI) && escort_is_companion_object(Buddy_objnum) &&
	    !escort_request_room_reachable(Objects[Buddy_objnum].segnum)) {
		Escort_transfer.wall = ESCORT_PROJECT_PENDING;
		Escort_transfer.signature = Objects[Buddy_objnum].signature;
		Escort_transfer.landing = player_room;
	}
#endif
	Escort_objects.phoenix_owner = -1;
	if (goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_POWERUP_CARRIER) {
		Escort_objects.phoenix_owner = goal.objective_object;
		Escort_objects.phoenix_signature = Objects[goal.objective_object].signature;
	}
	if (object_request && route.has_prerequisite &&
	    guidebot_goal_has_recess_closure(&Escort_request_search, route.prerequisite.wall_num)) {
		if (escort_begin_recess_path(&goal, &route.prerequisite, -1))
			return 0;
		return escort_decline_requested_object();
	}
	if (object_request && route.has_prerequisite && goal.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT) {
		const int wall = escort_nearby_closing_blast(player_room);
		if (wall >= 0 && escort_begin_recess_path(&goal, NULL, wall))
			return 0;
	}
	escort_route_publish_goal(&goal);
	invalidate_escort_goal();
	return 1;
}

int escort_route_next_goal(void)
{
	if (!guidebot_routing_is_enhanced())
		return ESCORT_GOAL_UNSPECIFIED;
	escort_route_goal candidate;
	int route_goal = escort_route_select_next_goal(&candidate, NULL);
	int cache_improvement = Escort_route_cache_improvement_pending;
	int same_objective = escort_route_goal_semantic_equal(
	    &Escort_route_goal, &candidate);
	const int collected_exit_key =
	    !(Game_mode & GM_MULTI) && Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT &&
	    Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY &&
	    (Players[Player_num].flags & escort_route_key_flag(Escort_route_goal.objective_key_index));
	const int incumbent_active = Escort_route_goal.active && !collected_exit_key;
	int adoption_action = guidebot_route_passive_adoption_action(
	    incumbent_active, candidate.active, same_objective);

	if (!incumbent_active && !candidate.active &&
	    level_metadata_live_route_work_pending())
		Escort_route_goal_request_pending = 1;
	else if (candidate.active || !level_metadata_live_route_work_pending())
		Escort_route_goal_request_pending = 0;

	escort_route_consume_cache_improvement();
	if (adoption_action == GUIDEBOT_ROUTE_ADOPTION_RETAIN_PATH) {
#ifdef __ANDROID__
		if (cache_improvement && candidate.active &&
		    Escort_route_goal.target_seg != candidate.target_seg)
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_publish action=retain_incumbent objective=%d "
			    "trigger=%d wall=%d incumbent_target=%d candidate_target=%d "
			    "reason=cache_ready",
			    candidate.objective_kind, candidate.objective_trigger,
			    candidate.objective_wall, Escort_route_goal.target_seg,
			    candidate.target_seg);
#endif
		return escort_route_goal_object_for_goal(&Escort_route_goal);
	}
	if (adoption_action == GUIDEBOT_ROUTE_ADOPTION_STOP) {
		escort_route_goal_initialize(&Escort_route_goal);
		return ESCORT_GOAL_UNSPECIFIED;
	}
	escort_route_publish_goal(&candidate);
	return route_goal;
}

int escort_route_adopt_exit_command(void)
{
	if (!guidebot_routing_is_enhanced())
		return 0;
	int route_goal;

	escort_route_set_target_mode(ESCORT_ROUTE_TARGET_EXIT);
	escort_route_refresh_metadata();
	route_goal = escort_route_next_goal();
	if (!Escort_route_goal.active || !escort_goal_is_pathable(route_goal)) {
		escort_route_clear_goal();
		escort_route_set_target_mode(ESCORT_ROUTE_TARGET_END_OF_LEVEL);
		return 0;
	}
	debug_log(DLOG_GUIDEBOT,
	          "exit_command route_adopted goal=%d target=%d kind=%d trigger=%d wall=%d",
	          route_goal, Escort_route_goal.target_seg,
	          Escort_route_goal.objective_kind,
	          Escort_route_goal.objective_trigger,
	          Escort_route_goal.objective_wall);
	escort_route_sync_target_mode();
	return 1;
}

/* A direct room lookup can return a hostage in a recess whose
 * center is blocked. Ask the indexed search for a certified approach
 * only when an adjoining room actually affords contact. */
static int escort_hostage_needs_approach(int index)
{
	if (!ConsoleObject || (Game_mode & GM_MULTI) || !escort_live_hostage(index))
		return 0;
	const int room = Objects[index].segnum;
	object ship = { 0 };
	ship.segnum = room;
	ship.size = ConsoleObject->size;
	compute_segment_center(&ship.pos, &Segments[room]);
	if (!route_object_intersects_blocking_wall(&ship))
		return 0;
	for (int side = 0; side < MAX_SIDES_PER_SEGMENT; ++side) {
		const int from = Segments[room].children[side];
		if (from < 0 || from >= Num_segments || Segments[room].sides[side].wall_num >= 0)
			continue;
		const int reverse = find_connect_side(&Segments[room], &Segments[from]);
		if (reverse >= 0 && Segments[from].sides[reverse].wall_num < 0 && escort_reach_hostage(from, reverse, index))
			return 1;
	}
	return 0;
}

/* Keep ordinary escort navigation when a target is directly reachable.
 * A missing shield pickup can still leave an XL repair station. */
int escort_route_prepare_object(object *objp)
{
	if (!escort_requested_object()) {
		/* Preserve direct pickup and carrier selection on the player's
		 * side until the companion catches up or the order changes. */
		const int from_player = Escort_objects.from_player && ConsoleObject &&
		                        escort_valid_segment(ConsoleObject->segnum) && ConsoleObject->segnum != objp->segnum &&
		                        escort_route_has_local_authority();
		escort_route_clear_goal();
		Escort_objects.from_player = from_player;
		const int hostage = Escort_special_goal == ESCORT_GOAL_HOSTAGE;
		const int marker = escort_route_is_marker_request(Escort_special_goal);
		const int type = marker ? OBJ_MARKER : hostage ? OBJ_HOSTAGE : OBJ_POWERUP;
		const int id = marker ? Escort_special_goal - ESCORT_GOAL_MARKER1 : hostage ? -1 : escort_requested_powerup_id(Escort_special_goal);
		/* The last metadata query may have been made for the
		 * player. Apply buddy-proof restrictions from the very
		 * first direct lookup, as on a refreshed order. */
		if (!(Game_mode & GM_MULTI) && !marker)
			level_metadata_route_view_current(Buddy_objnum);
		const int direct = exists_in_mine(from_player ? ConsoleObject->segnum : objp->segnum, type, id, -1);
		if (!escort_route_has_local_authority() || (direct >= 0 && (hostage ? !escort_hostage_needs_approach(direct) : escort_supply_approach(direct, NULL) < 0)))
			return direct;
		Escort_objects.has_repair = escort_has_repair_center();
		if (direct == -1) {
			if (!marker && !hostage && !Escort_objects.has_repair) {
				for (int n = 0; n <= Highest_object_index && n < LEVEL_METADATA_MAX_OBJECTS; ++n)
					if (escort_definition_carrier(&Objects[n], id)) {
						Escort_objects.definition_carriers = 1;
						break;
					}
			}
			if (!Escort_objects.definition_carriers) {
				if (!Escort_objects.has_repair || !escort_needs_repair())
					return direct;
				Escort_objects.next = Escort_objects.count = 0;
				Escort_objects.has_loose = Escort_objects.carrier_count = 0;
			}
		}
		Escort_objects.goal = Escort_special_goal;
	}
	if (!escort_route_prepare_destination())
		return ESCORT_OBJECT_PENDING;
	return Escort_objects.selected >= 0 ? Escort_objects.selected : Escort_route_goal.target_seg;
}

void escort_route_refresh_metadata(void)
{
	if (!guidebot_routing_is_enhanced())
		return;
#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num)
		return;
#endif
	escort_route_poll_pending_cache();
	if (escort_route_metadata_pending())
		return;
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED &&
	    Escort_unexplored_route_target.active &&
	    escort_valid_segment(Escort_unexplored_route_target.target_seg) &&
	    Automap_visited[Escort_unexplored_route_target.target_seg])
		Escort_route_metadata_dirty = 1;
	if (!Escort_route_metadata_dirty)
		return;
	Escort_route_metadata_dirty = 0;
	escort_route_consume_pending_events();
	Escort_route_metadata_rescan_count++;
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_UNEXPLORED &&
	    escort_is_companion_object(Buddy_objnum)) {
		level_metadata_unexplored_route route;

		if (level_metadata_rescan_unexplored_route_from_object(Buddy_objnum, &route)) {
			escort_unexplored_route_target_clear(&Escort_unexplored_route_target);
			Escort_unexplored_route_target.active = 1;
			Escort_unexplored_route_target.component_size = route.component_size;
			Escort_unexplored_route_target.target_seg = route.target_seg;
			Escort_unexplored_route_target.waypoint_seg = route.waypoint_seg;
			Escort_unexplored_route_target.direct_reachable = route.direct_reachable;
			ESCORT_DIAG("unexplored target component=%d target=%d waypoint=%d direct=%d",
			            route.component_size,
			            route.target_seg,
			            route.waypoint_seg,
			            route.direct_reachable);
			escort_route_schedule_deferred_live_events();
			return;
		}
		if (level_metadata_live_route_work_pending()) {
			Escort_route_metadata_dirty = 1;
			return;
		}
		escort_unexplored_route_target_clear(&Escort_unexplored_route_target);
		return;
	}
	if (escort_is_companion_object(Buddy_objnum))
		level_metadata_rescan_route_from_object(Buddy_objnum);
	else
		level_metadata_rescan_current_level();
	/* A completed scan can itself publish a new route revision.
	 * With no active goal or separate destination search to update,
	 * the next cache poll would only repeat this scan. */
	if (level_metadata_live_route_work_pending())
		Escort_route_metadata_dirty = 1;
	else if (!Escort_route_goal.active && !escort_route_is_object_request(Escort_special_goal) &&
	         Escort_special_goal != ESCORT_GOAL_ENERGYCEN)
		Escort_route_seen_revision = level_metadata_get_route_revision();
	escort_route_schedule_deferred_live_events();
}

void escort_route_stop_invalid_path(void)
{
	if (!guidebot_routing_is_enhanced())
		return;
	object *objp;
	ai_local *ailp;
	ai_static *aip;

	if (!escort_is_companion_object(Buddy_objnum))
		return;
	objp = &Objects[Buddy_objnum];
	ailp = &Ai_local_info[Buddy_objnum];
	aip = &objp->ctype.ai_info;
	if (ailp->mode != AIM_GOTO_OBJECT)
		return;
	ailp->mode = AIM_GOTO_PLAYER;
	create_path_to_player(objp, Max_escort_length, 1);
	if (aip->path_length > 3)
		aip->path_length = polish_path(
		    objp, &Point_segs[aip->hide_index], aip->path_length);
	Buddy_last_player_path_created = GameTime64;
	Escort_last_path_created = GameTime64;
}

static int escort_route_goal_semantic_equal(
    const escort_route_goal *left,
    const escort_route_goal *right)
{
	return left && right && left->active && right->active &&
	       left->objective_kind == right->objective_kind &&
	       left->activation_kind == right->activation_kind &&
	       (left->activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_FIRE_REACTOR_MISSILE ||
	        (left->guidance_seg == right->guidance_seg && strcmp(left->label, right->label) == 0)) &&
	       left->requires_guided_missile == right->requires_guided_missile &&
	       left->requires_vulcan == right->requires_vulcan &&
	left->requires_phoenix == right->requires_phoenix &&
	       left->requires_smart_missile == right->requires_smart_missile &&
	left->wait_for_phoenix_reflector == right->wait_for_phoenix_reflector &&
	       left->beyond_remote_door == right->beyond_remote_door &&
	       left->switch_shot_unconfirmed == right->switch_shot_unconfirmed &&
	       left->switch_firing_position_available == right->switch_firing_position_available &&
	       left->objective_seg == right->objective_seg &&
	       left->objective_side == right->objective_side &&
	       left->objective_wall == right->objective_wall &&
	       left->objective_trigger == right->objective_trigger &&
	       left->objective_object == right->objective_object &&
	       left->objective_key_index == right->objective_key_index &&
	       left->door_requires_shot == right->door_requires_shot;
}


static int escort_route_refresh_vulcan_stance(void)
{
	if (Escort_route_target_mode != ESCORT_ROUTE_TARGET_EXIT || !ConsoleObject ||
	    Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR ||
	    !(Players[Player_num].primary_weapon_flags & HAS_FLAG(VULCAN_INDEX)) ||
	    !Players[Player_num].primary_ammo[VULCAN_INDEX])
		return 0;
	const level_metadata_state *canonical = level_metadata_get_canonical_state();
	if (!canonical || canonical->route_status != LEVEL_METADATA_ROUTE_OK ||
	    canonical->route_step_count < 2 || canonical->route_step_count > LEVEL_METADATA_MAX_ROUTE_STEPS)
		return 0;
	const level_metadata_route_step *wall = &canonical->route_steps[canonical->route_step_count - 2];
	if (!wall->requires_vulcan || ConsoleObject->segnum != wall->seg)
		return 0;
	escort_route_goal next;
	if (escort_route_select_next_goal(&next, NULL) == ESCORT_GOAL_UNSPECIFIED ||
	    !next.requires_vulcan || next.objective_wall != wall->wall_num)
		return 0;
	escort_route_publish_goal(&next);
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_route_path_replaced_count++;
	return 1;
}

#ifdef DXX_XL_RUNTIME
/* A cached hidden door can survive a real opening. Accept an ordinary
 * solution only when its marked shot opens the entrance to its transport. */
static int escort_transport_opening_child(void *user, int root)
{
	(void) user;
	return xl_route_transport_opening_child(root);
}

static int escort_transport_entrance(const level_metadata_scan_view *view,
                                     const level_metadata_route_step *shot,
                                     const level_metadata_route_step *transport)
{
	if (!view->master_opening_child || shot->trigger_num < 0 || shot->trigger_num >= Num_triggers ||
	    !(Triggers[shot->trigger_num].flags & TF_ONE_SHOT) || !escort_valid_segment(transport->seg))
		return -1;
	const int child = view->master_opening_child(view->user, shot->trigger_num);
	if (child < 0 || child >= Num_triggers || Triggers[child].type != TT_OPEN_WALL)
		return -1;
	const trigger *opening = &Triggers[child];
	for (int link = 0; link < opening->num_links; ++link) {
		const int room = opening->seg[link], side = opening->side[link];
		if (room != transport->seg || side < 0 || side >= 6)
			continue;
		const int wallnum = Segments[room].sides[side].wall_num;
		if (escort_valid_wall(wallnum) && Walls[wallnum].type == WALL_CLOSED)
			return wallnum;
	}
	return -1;
}

static int escort_route_finish_by_transport(void)
{
	if (!ConsoleObject || Player_is_dead || (Game_mode & GM_MULTI) ||
	    Escort_route_target_mode != ESCORT_ROUTE_TARGET_EXIT || !Escort_route_goal.active) {
		Escort_transport_stage = -1;
		return 0;
	}
	if (Escort_transport_stage < 0) {
		if (Escort_route_goal.objective_kind != LEVEL_METADATA_ROUTE_HIDDEN_DOOR ||
		    (Escort_transport_checked && GameTime64 >= Escort_transport_checked &&
		     GameTime64 - Escort_transport_checked < 5 * F1_0))
			return 0;
		Escort_transport_checked = GameTime64;
		/* Only reconsider after an actual one-shot wall opening. */
		int paid = 0;
		for (int t = 0; t < Num_triggers && !paid; ++t)
			paid = Triggers[t].type == TT_OPEN_WALL &&
			       (Triggers[t].flags & (TF_DISABLED | TF_ONE_SHOT)) == (TF_DISABLED | TF_ONE_SHOT) &&
			       escort_route_trigger_was_activated(t);
		if (!paid)
			return 0;
		level_metadata_state *plan = calloc(1, sizeof(*plan));
		if (!plan)
			return 0;
		const level_metadata_scan_view *view = level_metadata_route_view_current(Players[Player_num].objnum);
		route_planner_plan_summary summary = {0};
		char problem[128] = {0};
		/* Only the live transport handoff confirms the shot and both entrance faces. */
		level_metadata_scan_view transport_view;
		if (view) {
			transport_view = *view;
			transport_view.master_opening_child = escort_transport_opening_child;
		}
		const int ok = view && route_planner_plan_view(&transport_view, ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL, -1,
		    plan, NULL, &summary, problem, sizeof(problem)) && plan->route_status == LEVEL_METADATA_ROUTE_OK;
		const int i = summary.first_pending_step;
		if (ok && i > 0 && i + 3 == plan->route_step_count) {
			const level_metadata_route_step *steps = &plan->route_steps[i];
			if (steps[0].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
			    steps[1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT &&
			    steps[2].kind == LEVEL_METADATA_ROUTE_EXIT) {
				Escort_transport_wall = escort_transport_entrance(&transport_view, steps, steps+1);
				if (Escort_transport_wall >= 0) {
					memcpy(Escort_transport_finish, steps, sizeof(Escort_transport_finish));
					Escort_transport_first_index = i;
					xl_route_prepare_transport_approach(view, steps[0].seg);
					Escort_transport_stage = 0;
				}
			}
		}
		free(plan);
		level_metadata_route_view_current(Buddy_objnum);
		if (Escort_transport_stage < 0)
			return 0;
	}
	if (!escort_valid_wall(Escort_transport_wall)) {
		Escort_transport_stage = -1;
		return 0;
	}
	const wall *entrance = &Walls[Escort_transport_wall];
	if (Escort_transport_stage == 0 && (escort_route_trigger_was_activated(Escort_transport_finish[0].trigger_num) ||
	    xl_route_player_operated_trigger(Escort_transport_finish[0].trigger_num, 1)) &&
	    (WALL_IS_DOORWAY(&Segments[entrance->segnum], entrance->sidenum) & WID_FLY_FLAG)) {
		Escort_transport_stage = 1;
		const level_metadata_scan_view *view = level_metadata_route_view_current(Players[Player_num].objnum);
		xl_route_prepare_transport_approach(view, Escort_transport_finish[1].seg);
		level_metadata_route_view_current(Buddy_objnum);
	}
	if (Escort_transport_stage == 1 && (escort_route_trigger_was_activated(Escort_transport_finish[1].trigger_num) ||
	    xl_route_player_operated_trigger(Escort_transport_finish[1].trigger_num, 0)) &&
	    level_metadata_player_can_approach_current(Escort_transport_finish[2].seg))
		Escort_transport_stage = 2;
	const level_metadata_route_step *next = &Escort_transport_finish[Escort_transport_stage];
	const int via = Escort_transport_stage < 2 ? xl_route_next_transport_waypoint(ConsoleObject->segnum) : -1;
	if (Escort_route_goal.objective_kind == next->kind && Escort_route_goal.objective_trigger == next->trigger_num &&
	    Escort_route_goal.objective_wall == next->wall_num) {
		const int target = via >= 0 ? via : next->path_terminal_segment;
		if (target >= 0 && target != Escort_route_goal.target_seg) {
			Escort_route_goal.guidance_seg = Escort_route_goal.target_seg = target;
			Escort_last_path_created = 0;
		}
		level_metadata_set_companion_transport_step(Buddy_objnum, next, Escort_transport_first_index + Escort_transport_stage);
		return 1;
	}
	escort_route_goal goal;
	if (escort_route_build_goal_for_step(next, &goal) == ESCORT_GOAL_UNSPECIFIED) {
		Escort_transport_stage = -1;
		return 0;
	}
	if (via >= 0) goal.guidance_seg = goal.target_seg = via;
	escort_route_publish_goal(&goal);
	level_metadata_set_companion_transport_step(Buddy_objnum, next, Escort_transport_first_index + Escort_transport_stage);
	Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
	Escort_last_path_created = 0;
	return 1;
}

#endif

void escort_route_monitor_completion(void)
{
	if (!guidebot_routing_is_enhanced())
		return;
	if (escort_route_is_object_request(Escort_special_goal) && !escort_requested_object() && !Escort_request_restore_pending)
		return;
	/* Route certificates have no consumer until a live companion exists */
	if (!escort_is_companion_object(Buddy_objnum))
		return;
	escort_route_goal previous_goal;
	guidebot_route_decision previous_decision;
	guidebot_route_decision next_decision;
	int previous_decision_valid;
	int previous_goal_object;
	int certificate_valid = -1;
	int certificate_failed = 0;
	int has_active_goal;

#ifdef NETWORK
	if ((Game_mode & GM_MULTI_COOP) && Escort_owner_player != Player_num)
		return;
#endif
	escort_route_poll_pending_cache();
	if (!escort_route_has_local_authority())
		return;
	if (Escort_request_restore_pending) {
		Escort_request_restore_pending = 0;
		escort_create_path_to_goal(&Objects[Buddy_objnum]);
		if (escort_route_request_pending())
			escort_route_stop_invalid_path();
		return;
	}
	if (Escort_transfer.wall != -1) {
		const object *buddy = &Objects[Buddy_objnum];
		if (buddy->signature != Escort_transfer.signature || !escort_transfer_command() ||
		    buddy->segnum == Escort_transfer.landing || (ConsoleObject && buddy->segnum == ConsoleObject->segnum)) {
			Escort_transfer.wall = -1;
			invalidate_escort_goal();
		}
	}
	if (Escort_special_goal == ESCORT_GOAL_ENERGYCEN || escort_requested_object()) {
		const int had_path = Escort_route_goal.active;
		if (!escort_route_prepare_destination() && had_path)
			escort_route_stop_invalid_path();
		return;
	}
	has_active_goal = Escort_route_goal.active &&
	                  Escort_route_goal.objective_kind >= 0;
	previous_goal = Escort_route_goal;
	previous_goal_object = Escort_goal_object;
	previous_decision_valid =
	    level_metadata_get_live_route_decision(&previous_decision);
	if (!level_metadata_live_route_work_pending() &&
	    GameTime64 >= Escort_route_completion_check_time &&
	    GameTime64 - Escort_route_completion_check_time < F1_0 / 4)
		return;
	Escort_route_completion_check_time = GameTime64;
#ifdef DXX_XL_RUNTIME
	if (!level_metadata_live_route_work_pending() && escort_route_finish_by_transport())
		return;
#endif
	if (!level_metadata_live_route_work_pending() && escort_route_refresh_vulcan_stance())
		return;
	/* The incumbent certificate is expected to be stale while its replacement
	 * is being certified.  Rechecking it here would enqueue the same failure
	 * every frame and reset the resumable job before it can finish.  Explicit
	 * world-state notifications still invalidate live work at their source */
#ifdef INTROSPECT_ON
	if (!level_metadata_live_route_work_pending() &&
	    !Escort_route_certificate_checks_suppressed)
#else
	if (!level_metadata_live_route_work_pending())
#endif
	{
		unsigned int work_units = 0;
		int valid = level_metadata_validate_live_route_certificate(
		    Buddy_objnum, &work_units);
		certificate_valid = valid;

		if (valid >= 0) {
			Escort_route_certificate_check_count++;
			Escort_route_certificate_work_total += work_units;
			if (work_units > Escort_route_certificate_work_max)
				Escort_route_certificate_work_max = work_units;
		}
		if (valid == 0) {
			unsigned int event_mask =
			    escort_route_certificate_event_mask();

			escort_route_enqueue_event_mask(event_mask, 0, 0);
			Escort_route_certificate_failure_count++;
			certificate_failed = 1;
		}
	}
	if (has_active_goal && !Escort_route_pending_event_mask)
		escort_route_run_staggered_audit();
	if (Escort_route_pending_event_mask || Escort_route_metadata_dirty) {
		unsigned int pending_events = Escort_route_pending_event_mask;
		unsigned int audit_events = Escort_route_pending_audit_mask;
		int audit_only = audit_events && audit_events == pending_events &&
		                 !certificate_failed;
		int previous_certificate_valid =
		    certificate_valid == 1 && previous_decision_valid &&
		    previous_decision.certificate.status ==
		        GUIDEBOT_ROUTE_CERTIFICATE_VALID;
		if (escort_audit_replan_should_defer(
		        audit_only, Escort_route_last_audit_rescan_time_valid,
		        GameTime64, Escort_route_last_audit_rescan_time, 5 * F1_0)) {
			Escort_route_audit_deferred_count++;
#ifdef __ANDROID__
			debug_log(
			    DLOG_GUIDEBOT,
			    "route_work_deferred reason=audit_governor stage=queue "
			    "elapsed_us=0 pending=0x%x incumbent=%d",
			    pending_events, has_active_goal);
#endif
			return;
		}
		escort_route_consume_pending_events();
		if (pending_events)
			escort_route_note_replan(
			    certificate_failed ?
			        "state_certificate" :
			    audit_events == pending_events ?
			        "state_audit" :
			    pending_events == ESCORT_ROUTE_EVENT_AUTOMAP ?
			        "automap_exploration" :
			        "world_state_event");
		escort_route_refresh_metadata();
		if (audit_only) {
			Escort_route_last_audit_rescan_time = GameTime64;
			Escort_route_last_audit_rescan_time_valid = 1;
		}
		Escort_route_event_coalesced_rescan_count++;
		if (has_active_goal) {
			escort_route_goal candidate_goal;
			int next_decision_valid =
			    0;
			int adoption_action =
			    0;
			int same_guidance;

			(void) escort_route_select_next_goal(&candidate_goal, NULL);
			next_decision_valid =
			    level_metadata_get_live_route_decision(&next_decision);
			if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT) {
				same_guidance = escort_route_goal_semantic_equal(
				    &previous_goal, &candidate_goal);
				adoption_action = same_guidance ?
				                      GUIDEBOT_ROUTE_ADOPTION_RETAIN_PATH :
				                  candidate_goal.active ?
				                      GUIDEBOT_ROUTE_ADOPTION_REPLACE_PATH :
				                      GUIDEBOT_ROUTE_ADOPTION_STOP;
			} else {
				same_guidance = previous_decision_valid &&
				                next_decision_valid &&
				                guidebot_route_decision_guidance_equal(
				                    &previous_decision, &next_decision);
				adoption_action =
				    guidebot_route_decision_adoption_action(
				        previous_decision_valid, &previous_decision,
				        previous_certificate_valid,
				        next_decision_valid, &next_decision);
			}
#ifdef __ANDROID__
			if (debug_log_enabled[DLOG_GUIDEBOT])
				debug_log(
				    DLOG_GUIDEBOT,
				    "route_adoption action=%d previous_valid=%d "
				    "previous_certificate=%d next_valid=%d "
				    "same_guidance=%d previous_target=%d next_target=%d "
				    "reason=%s",
				    adoption_action, previous_decision_valid,
				    previous_certificate_valid, next_decision_valid,
				    same_guidance,
				    previous_decision_valid
				        ? previous_decision.objective_segment
				        : -1,
				    next_decision_valid ? next_decision.objective_segment : -1,
				    Escort_route_last_replan_reason);
#endif

			if (adoption_action ==
			    GUIDEBOT_ROUTE_ADOPTION_RETAIN_PATH) {
				Escort_route_goal = previous_goal;
				Escort_goal_object = previous_goal_object;
				Escort_route_path_retained_count++;
			} else if (adoption_action ==
			           GUIDEBOT_ROUTE_ADOPTION_REPLACE_PATH) {
				if (candidate_goal.active) {
					escort_route_publish_goal(&candidate_goal);
					if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT && !same_guidance)
						escort_route_announce_exit_goal();
				} else
					escort_route_goal_initialize(&Escort_route_goal);
				Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
				Escort_route_path_replaced_count++;
			} else {
				Escort_goal_object = ESCORT_GOAL_UNSPECIFIED;
				escort_route_clear_goal();
				escort_route_stop_invalid_path();
				Escort_route_invalid_path_stopped_count++;
			}
		} else if (Escort_route_goal_request_pending &&
		           !level_metadata_live_route_work_pending()) {
			Escort_goal_object = escort_route_next_goal();
			if (Escort_route_goal.active)
				Escort_last_path_created = 0;
		} else if (Escort_route_target_mode ==
		               ESCORT_ROUTE_TARGET_UNEXPLORED &&
		           Escort_unexplored_route_target.active) {
			escort_route_next_goal();
		}
		if (Escort_route_dirty_notification_time_valid &&
		    !Escort_route_metadata_dirty) {
			fix64 latency =
			    GameTime64 - Escort_route_first_dirty_notification_time;

			if (latency < 0)
				latency = 0;
			if (latency > 0xffffffffLL)
				latency = 0xffffffffLL;
			Escort_route_publish_latency_last_ticks =
			    (unsigned int) latency;
			if (Escort_route_publish_latency_last_ticks >
			    Escort_route_publish_latency_max_ticks)
				Escort_route_publish_latency_max_ticks =
				    Escort_route_publish_latency_last_ticks;
			Escort_route_publish_latency_sample_count++;
			Escort_route_dirty_notification_time_valid = 0;
		}
		return;
	}
}

int escort_route_publish_reachable_pickup(int goal_seg)
{
	const int pickup = Escort_route_goal.objective_object;
	if (Escort_route_target_mode != ESCORT_ROUTE_TARGET_EXIT ||
	    Escort_route_goal.frontier_player_openable_door ||
	    !ConsoleObject || pickup < 0 || pickup > Highest_object_index ||
	    Objects[pickup].type != OBJ_POWERUP || (Objects[pickup].flags & OF_SHOULD_BE_DEAD) ||
	    Objects[pickup].segnum != goal_seg)
		return 0;

	if (Escort_route_goal.objective_kind == LEVEL_METADATA_ROUTE_KEY) {
		const int key_index = Escort_route_goal.objective_key_index;
		if (Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY ||
		    Objects[pickup].id != escort_route_key_powerup_id(key_index) ||
		    (Players[Player_num].flags & escort_route_key_flag(key_index)))
			return 0;
	} else if (Escort_route_goal.objective_kind != LEVEL_METADATA_ROUTE_POWERUP) {
		return 0;
	}
	if (!level_metadata_player_can_approach_current(goal_seg))
		return 0;

	/* The companion keeps its partial path. The pilot can collect the marked pickup */
	Escort_route_goal.guidance_mode = ESCORT_ROUTE_GUIDANCE_REACH_OBJECTIVE;
	Escort_route_goal.guidance_seg = goal_seg;
	return 1;
}

/* Publish a contact beyond the companion's own path only when the player
 * can approach its source and cross the actual trigger face at ship radius. */
static int escort_route_player_contact_open(int seg)
{
	const int side = Escort_route_goal.objective_side;
	const int wall = Escort_route_goal.objective_wall;
	if (!escort_route_goal_is_contact() || seg != Escort_route_goal.objective_seg ||
		!escort_valid_segment(seg) || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
		!escort_valid_wall(wall) || Segments[seg].sides[side].wall_num != wall ||
		Walls[wall].trigger != Escort_route_goal.objective_trigger ||
		!(WALL_IS_DOORWAY(&Segments[seg], side) & WID_FLY_FLAG))
		return 0;
	const int child = Segments[seg].children[side];
	if (!escort_valid_segment(child))
		return 0;
	vms_vector face, from, to, offset;
	compute_center_point_on_side(&face, &Segments[seg], side);
	compute_segment_center(&from, &Segments[seg]);
	compute_segment_center(&to, &Segments[child]);
	vm_vec_sub(&offset, &from, &face);
	vm_vec_scale_add(&from, &face, &offset, F1_0 / 8);
	vm_vec_sub(&offset, &to, &face);
	vm_vec_scale_add(&to, &face, &offset, F1_0 / 8);
	return find_point_seg(&from, seg) == seg && find_point_seg(&to, child) == child &&
		   guidebot_route_waypoint_leg_clear(ConsoleObject, &from, seg, &to);
}

#ifdef DXX_XL_RUNTIME
static int escort_route_transfer_target(object *objp, int frontier)
{
	const int wall = Escort_transfer.wall;
	if (!escort_transfer_destination() || !ConsoleObject || (Game_mode & GM_MULTI))
		return frontier;
	if (wall < 0) {
		/* A new request provides no evidence that the robot can repeat
		 * a transfer. Offer the normal command only for a disconnected
		 * frontier beyond the player's current search component. */
		Escort_transfer.wall = -1;
		if (frontier == Escort_route_goal.target_seg || escort_request_room_reachable(objp->segnum) ||
		    escort_request_room_reachable(frontier) || !escort_request_room_reachable(ConsoleObject->segnum) ||
		    level_metadata_guidebot_transfer_current(objp->segnum, ConsoleObject->segnum, -1, -1) >= 0 ||
		    level_metadata_guidebot_frontier_has_player_openable_door_current(frontier, Escort_route_goal.target_seg))
			return frontier;
		Escort_transfer.wall = ESCORT_WARP_ONLY;
		Escort_transfer.signature = objp->signature;
		Escort_transfer.landing = ConsoleObject->segnum;
		Escort_transfer.blocked = 1;
		return objp->segnum;
	}
	Escort_transfer.blocked = 1;
	if (!escort_valid_wall(wall) || wall >= LEVEL_METADATA_MAX_WALLS)
		return objp->segnum;
	const int seg = Walls[wall].segnum, side = Walls[wall].sidenum;
	if (!escort_valid_segment(seg) || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
		return objp->segnum;
	const int child = Segments[seg].children[side];
	const int reachable = level_metadata_guidebot_transfer_current(objp->segnum, Escort_transfer.landing, seg, child);
	if (!reachable) {
		Escort_transfer.wall = -1;
		return frontier;
	}
	/* The ordinary child is a dead end. Reaching it can only cross the
	 * advertised face. Only physics can activate it on the robot's behalf. */
	Escort_request_search.observed_wall[wall] = 1;
	Escort_request_search.observed_trigger[Escort_transfer.trigger] = 1;
	if (reachable < 0 || objp->movement_type != MT_PHYSICS || !xl_wall_teleport_actor(objp - Objects) ||
	    Segments[seg].sides[side].wall_num != wall || wall_trigger_index(Walls[wall].trigger) != Escort_transfer.trigger ||
	    xl_route_live_contact_destination(wall, Escort_request_search.observed_trigger) != Escort_transfer.landing)
		return objp->segnum;
	const int reverse = find_connect_side(&Segments[seg], &Segments[child]);
	if (reverse < 0 || find_connect_side(&Segments[child], &Segments[seg]) != side)
		return objp->segnum;
	const int back = Segments[child].sides[reverse].wall_num;
	if (escort_valid_wall(back) && back < LEVEL_METADATA_MAX_WALLS)
		Escort_request_search.observed_wall[back] = 1;
	for (int i = 0; i < MAX_SIDES_PER_SEGMENT; ++i)
		if (i != reverse && Segments[child].children[i] >= 0)
			return objp->segnum;
	vms_vector from, to;
	compute_segment_center(&from, &Segments[seg]);
	compute_segment_center(&to, &Segments[child]);
	if (!guidebot_route_waypoint_leg_clear(objp, &from, seg, &to))
		return objp->segnum;
	Escort_transfer.blocked = 0;
	return child;
}
#endif

/* A trigger door may sit at the far end of a passage too shallow for
 * the companion. Verify a straight approach from its only entrance. */
static int escort_trigger_entrance(const object *objp, int room)
{
	const int w = Escort_route_goal.objective_wall;
	const int side = Escort_route_goal.objective_side;
	if (!ConsoleObject || !escort_requested_object() || !escort_valid_segment(room) ||
	    Escort_route_goal.activation_kind != LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER ||
	    room != Escort_route_goal.objective_seg || side < 0 || side >= MAX_SIDES_PER_SEGMENT ||
	    !escort_valid_wall(w) || Segments[room].sides[side].wall_num != w ||
	    Walls[w].type != WALL_DOOR || (Walls[w].flags & (WALL_DOOR_LOCKED | WALL_DOOR_OPENED)) ||
	    wall_trigger_index(Walls[w].trigger) != Escort_route_goal.objective_trigger)
		return -1;
	const int entry = Side_opposite[side];
	const int from = Segments[room].children[entry];
	const level_metadata_scan_view *view = level_metadata_route_view_current(Buddy_objnum);
	if (!view || !escort_valid_segment(from) || Segments[room].sides[entry].wall_num >= 0 ||
	    !guidebot_route_gate_player_accessible(view, room, side))
		return -1;
	for (int i = 0; i < MAX_SIDES_PER_SEGMENT; ++i)
		if (i != entry && i != side && Segments[room].children[i] >= 0)
			return -1;
	vms_vector mouth, face, start;
	compute_center_point_on_side(&mouth, &Segments[room], entry);
	compute_center_point_on_side(&face, &Segments[room], side);
	if (vm_vec_dist(&mouth, &face) >= objp->size)
		return -1;
	compute_segment_center(&start, &Segments[from]);
	fvi_query q = { 0 };
	q.p0 = &start;
	q.p1 = &face;
	q.startseg = from;
	q.thisobjnum = ConsoleObject - Objects;
	q.rad = ConsoleObject->size;
	fvi_info hit = { 0 };
	return find_vector_intersection(&q, &hit) == HIT_WALL && hit.hit_side_seg == room && hit.hit_side == side ? from : -1;
}

int escort_route_physical_target(object *objp, int goal_seg, int max_depth)
{
	int frontier;

	Escort_route_goal.frontier_player_openable_door = 0;
	Escort_route_goal.player_approach_available = 0;
	if (!objp || !level_metadata_prepare_guidebot_path_view(objp - Objects))
		return goal_seg;
	if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT)
		frontier =
		    level_metadata_guidebot_route_deferred_countdown_frontier_current(
		        objp->segnum, goal_seg, max_depth,
		        Escort_route_avoid_from_seg, Escort_route_avoid_seg,
		        Escort_route_avoid_from_seg2, Escort_route_avoid_seg2);
	else
		frontier = level_metadata_guidebot_route_frontier_current(
		    objp->segnum, goal_seg, max_depth,
		    Escort_route_avoid_from_seg, Escort_route_avoid_seg,
		    Escort_route_avoid_from_seg2, Escort_route_avoid_seg2);
	if (frontier < 0)
		return goal_seg;
#ifdef DXX_XL_RUNTIME
	frontier = escort_route_transfer_target(objp, frontier);
#endif
	if (frontier != goal_seg) {
		/* Keep the semantic objective intact so a later door or trigger change
		 * can extend the route, but publish the physical endpoint as the current
		 * guidance.  Otherwise Guide-Bot silently holds at a substituted path
		 * endpoint while the UI continues to claim the unreachable segment. */
		Escort_route_goal.guidance_mode =
		    ESCORT_ROUTE_GUIDANCE_NEAREST_PROGRESS_POINT;
		Escort_route_goal.guidance_seg = frontier;
		if (Escort_route_target_mode == ESCORT_ROUTE_TARGET_EXIT && ConsoleObject &&
		    (Escort_route_goal.switch_firing_position_available || escort_route_player_contact_open(goal_seg)))
			Escort_route_goal.player_approach_available =
			    level_metadata_player_can_approach_current(goal_seg);
		Escort_route_goal.frontier_player_openable_door =
		    !escort_route_rejoining() && !Escort_route_goal.player_approach_available &&
		    level_metadata_guidebot_frontier_has_player_openable_door_current(
		        frontier, goal_seg);
		debug_log(
		    DLOG_GUIDEBOT,
		    "route_frontier start=%d objective=%d frontier=%d player_keyed_door=%d avoid=%d>%d avoid2=%d>%d",
		    objp->segnum, goal_seg, frontier,
		    Escort_route_goal.frontier_player_openable_door,
		    Escort_route_avoid_from_seg, Escort_route_avoid_seg,
		    Escort_route_avoid_from_seg2, Escort_route_avoid_seg2);
	} else {
		Escort_route_goal.guidance_mode = Escort_route_goal.door_requires_shot
		                                    ? ESCORT_ROUTE_GUIDANCE_REACH_SWITCH_AREA
		                                    : escort_route_step_guidance_mode_from_activation(
		                                          Escort_route_goal.objective_kind,
		                                          Escort_route_goal.activation_kind);
		Escort_route_goal.guidance_seg = goal_seg;
	}
	if (frontier == goal_seg) {
		const int entry = escort_trigger_entrance(objp, goal_seg);
		if (entry >= 0) {
			Escort_route_goal.guidance_seg = entry;
			return entry;
		}
	}
	return frontier;
}

#endif

#ifdef __ANDROID__
#include "guidebot_info_overlay_impl.h"
#endif

/* Enhanced fallback also serves builds without the live metadata planner */
extern int exists_in_mine(int start_seg, int objtype, int objid, int special);

static int escort_key_exists(int powerup_id)
{
	return exists_in_mine(ConsoleObject->segnum, OBJ_POWERUP, powerup_id, -1) != -1;
}

static int escort_reactor_exists(void)
{
	int i;

	for (i=0; i<=Highest_object_index; i++)
		if (Objects[i].type == OBJ_CNTRLCEN && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			return 1;

	for (i=0; i<=Highest_segment_index; i++)
		if (Segment2s[i].special == SEGMENT_IS_CONTROLCEN)
			return 1;

	return 0;
}

int escort_enhanced_goal_object(int key_flags)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	int route_goal;
#endif

	if (Escort_special_goal != -1) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
		if (escort_route_is_object_request(Escort_special_goal) || Escort_special_goal == ESCORT_GOAL_ENERGYCEN)
			return Escort_special_goal;
		escort_route_clear_goal();
#endif
		return ESCORT_GOAL_UNSPECIFIED;
	}

#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_LIVE_ESCORT)
	escort_route_refresh_metadata();
	route_goal = escort_route_next_goal();
	if (route_goal != ESCORT_GOAL_UNSPECIFIED)
		return route_goal;
	if (escort_route_next_waypoint_pending())
		return ESCORT_GOAL_UNSPECIFIED;
	if (Escort_route_target_mode != ESCORT_ROUTE_TARGET_END_OF_LEVEL)
		return ESCORT_GOAL_UNSPECIFIED;
#endif
	if ((key_flags & PLAYER_FLAGS_RED_KEY) == 0) {
		if ((key_flags & (PLAYER_FLAGS_BLUE_KEY | PLAYER_FLAGS_GOLD_KEY)) == 0) {
			if (escort_key_exists(POW_KEY_BLUE))
				return ESCORT_GOAL_BLUE_KEY;
			if (escort_key_exists(POW_KEY_GOLD))
				return ESCORT_GOAL_GOLD_KEY;
		} else if ((key_flags & PLAYER_FLAGS_GOLD_KEY) == 0) {
			if (escort_key_exists(POW_KEY_GOLD))
				return ESCORT_GOAL_GOLD_KEY;
		}
		if (escort_key_exists(POW_KEY_RED))
			return ESCORT_GOAL_RED_KEY;
	}

	if (Control_center_destroyed == 0) {
		if (Num_boss_teleport_segs)
			return ESCORT_GOAL_BOSS;
		else if (escort_reactor_exists())
			return ESCORT_GOAL_CONTROLCEN;
	}

	return (Control_center_destroyed || find_exit_segment() != -1) ? ESCORT_GOAL_EXIT : ESCORT_GOAL_CONTROLCEN;
}

void escort_route_capture_runtime_state(guidebot_route_state *state)
{
    memset(state, 0, sizeof(*state));
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#if LEVEL_METADATA_ROUTE_LABEL_LEN != GUIDEBOT_ROUTE_LABEL_BYTES || ESCORT_PATH_RECALC_LIMIT_PER_SECOND != GUIDEBOT_ROUTE_RECALC_SLOTS
#error "Guidebot route snapshot does not match native capacities"
#endif
#if MAX_TRIGGERS > DXX_XL_MAX_TRIGGERS
#error "Guidebot route snapshot trigger storage is too small"
#endif
    state->enabled = 1;
    state->trigger_capacity = MAX_TRIGGERS;
    state->restore_pending = Escort_route_target_mode_restore_pending;
    /* timer_query reads the cached clock; it does not sample or advance time */
    state->cache_poll_wait = escort_route_cache_poll_wait(timer_query());
#define ROUTE_FIELD(type, name, source, kind) state->name = source;
#define ROUTE_LIMIT(type, name, source, kind, low, high) ROUTE_FIELD(type, name, source, kind)
#define ROUTE_HOST_CLOCK(type, name, source, kind) ROUTE_FIELD(type, name, source, kind)
#define ROUTE_ARRAY(type, name, source, capacity, kind) memcpy(state->name, source, sizeof(state->name));
#define ROUTE_TEXT(name, source, capacity) memcpy(state->name, source, sizeof(state->name));
#define ROUTE_TRIGGER_BYTES(name, source) memcpy(state->name, source, sizeof(source));
#include "guidebot_route_state_members.h"
#undef ROUTE_FIELD
#undef ROUTE_LIMIT
#undef ROUTE_HOST_CLOCK
#undef ROUTE_ARRAY
#undef ROUTE_TEXT
#undef ROUTE_TRIGGER_BYTES
#endif
}
