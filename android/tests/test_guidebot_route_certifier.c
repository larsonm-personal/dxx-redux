#include "guidebot_route_certifier.h"
#include "guidebot_route_decision.h"
#include "guidebot_goal_search.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#ifdef NDEBUG
#undef assert
#define assert(condition)                                                 \
	do {                                                                  \
		if (!(condition)) {                                               \
			fprintf(stderr, "assertion failed: %s (%s:%d)\n", #condition, \
			        __FILE__, __LINE__);                                  \
			abort();                                                      \
		}                                                                 \
	} while (0)
#endif

#define TEST_SEGMENTS      5
#define BENCHMARK_SEGMENTS 900
#define FIXTURE_SEGMENTS   BENCHMARK_SEGMENTS
#define TEST_WALLS         4
#define FIXTURE_WALLS      (TEST_WALLS + 1)
#define TEST_TRIGGERS      2

typedef struct certifier_fixture {
	int num_segments;
	int child[FIXTURE_SEGMENTS][LEVEL_METADATA_MAX_SIDES];
	int wall[FIXTURE_SEGMENTS][LEVEL_METADATA_MAX_SIDES];
	int wall_type[FIXTURE_WALLS];
	int wall_restoring[FIXTURE_WALLS];
	int wall_open[FIXTURE_WALLS];
	int wall_opening[FIXTURE_WALLS];
	int wall_extra_flags[FIXTURE_WALLS];
	int wall_clip[FIXTURE_WALLS];
	int wall_key[FIXTURE_WALLS];
	int hard_blocked[FIXTURE_WALLS];
	int control_center_link[FIXTURE_WALLS];
	int wall_shootable[FIXTURE_WALLS];
	int wall_trigger[FIXTURE_WALLS];
	int narrow_wall;
	int narrow_clearance;
	int transit_calls;
	int position_sensitive_wall;
	int shootable_segment[FIXTURE_SEGMENTS];
	int potentially_shootable_segment[FIXTURE_SEGMENTS];
	int incidence_cosine[FIXTURE_SEGMENTS];
	int center_x[FIXTURE_SEGMENTS];
	int explored[FIXTURE_SEGMENTS];
	int special[FIXTURE_SEGMENTS];
	int detailed_geometry;
	int detailed_shootable_segment;
	int wall_shootable_calls;
	unsigned int segment_child_calls;
	unsigned int segment_center_calls;
	int trigger_flags[TEST_TRIGGERS];
	int trigger_activated[TEST_TRIGGERS];
	int trigger_pending[TEST_TRIGGERS];
	int trigger_type[TEST_TRIGGERS];
	int trigger_link_count[TEST_TRIGGERS];
	int trigger_link_segment[TEST_TRIGGERS][LEVEL_METADATA_MAX_ROUTE_LINKS];
	int trigger_link_side[TEST_TRIGGERS][LEVEL_METADATA_MAX_ROUTE_LINKS];
	int object_dead;
	int object_type;
	int object_id;
	int object_segment;
	int required_countdown_objects;
	int reactor_shot_blocked;
	int removal_seconds;
	int gate_robot_bound;
	int live_landing;
} certifier_fixture;

static guidebot_route_certifier_workspace Workspace;
static level_metadata_state Prepared;
static level_metadata_state Live;

static int segment_child(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	fixture->segment_child_calls++;
	return fixture->child[segment][side];
}

static int reverse_side(void *user, int segment, int child)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int side;

	for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side)
		if (fixture->child[child][side] == segment)
			return side;
	return -1;
}

static int side_is_flyable(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int wall = fixture->wall[segment][side];
	return wall < 0 || fixture->wall_open[wall];
}

static int side_clearance(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int wall = fixture->wall[segment][side];

	if (wall == fixture->narrow_wall)
		return fixture->narrow_clearance;
	return 100;
}

static int side_is_hard_blocked(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int wall = fixture->wall[segment][side];

	return wall >= 0 && fixture->hard_blocked[wall];
}

static int side_is_control_center_link(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int wall = fixture->wall[segment][side];

	return wall >= 0 && fixture->control_center_link[wall];
}

static int wall_num(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall[segment][side];
}

static int wall_segment(void *user, int wall)
{
	(void) user;
	return wall;
}

static int wall_side(void *user, int wall)
{
	(void) user;
	(void) wall;
	return 0;
}

static int wall_type(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall_type[wall];
}

static int wall_flags(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return (fixture->wall_open[wall] ? 2 : 0) |
	       fixture->wall_extra_flags[wall];
}

static int wall_is_opening(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall_opening[wall];
}

static int wall_keys(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall_key[wall];
}

static int wall_clip_flags(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall_clip[wall];
}

static int wall_is_shootable_trigger(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall_shootable[wall];
}

static int wall_trigger(void *user, int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall_trigger[wall];
}

static int trigger_flags(void *user, int trigger)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->trigger_flags[trigger];
}

static int trigger_was_activated(void *user, int trigger)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->trigger_activated[trigger];
}

static int trigger_type(void *user, int trigger)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->trigger_type[trigger];
}

static int trigger_link_count(void *user, int trigger)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->trigger_link_count[trigger];
}

static int trigger_link_segment(void *user, int trigger, int link)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->trigger_link_segment[trigger][link];
}

static int trigger_link_side(void *user, int trigger, int link)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->trigger_link_side[trigger][link];
}

static int triggered_side_opener_count(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int wall = fixture->wall[segment][side];

	return wall >= 0 && wall < 2 ? 1 : 0;
}

static int object_count(void *user)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	return fixture->required_countdown_objects > 1 ? fixture->required_countdown_objects : 1;
}

static int object_is_boss(void *user, int object)
{
	(void) user;
	return object == 0;
}

static int visit_countdown_objects(void *user, void (*visit)(void *, int), void *context)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	for (int object = 0; object < fixture->required_countdown_objects; ++object)
		visit(context, object);
	return fixture->required_countdown_objects;
}

static int object_type(void *user, int object)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) object;
	return fixture->object_type;
}

static int object_id(void *user, int object)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) object;
	return fixture->object_id;
}

static int object_flags(void *user, int object)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) object;
	return fixture->object_dead ? 1 : 0;
}

static int object_segment(void *user, int object)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) object;
	return fixture->object_segment;
}

static int object_position(void *user, int object, int xyz[3])
{
	(void) user;
	(void) object;
	xyz[0] = 20;
	xyz[1] = 0;
	xyz[2] = 0;
	return 1;
}

static int segment_center(void *user, int segment, int xyz[3])
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	fixture->segment_center_calls++;
	xyz[0] = fixture->center_x[segment];
	xyz[1] = 0;
	xyz[2] = 0;
	return 1;
}

static int side_center(void *user, int segment, int side, int xyz[3])
{
	certifier_fixture *fixture = (certifier_fixture *) user;

	if (!fixture->detailed_geometry)
		return 0;
	xyz[0] = fixture->center_x[segment];
	xyz[1] = (side + 1) * 10;
	xyz[2] = 0;
	return 1;
}

static int segment_vertex(void *user, int segment, int vertex, int xyz[3])
{
	certifier_fixture *fixture = (certifier_fixture *) user;

	if (!fixture->detailed_geometry)
		return 0;
	xyz[0] = fixture->center_x[segment];
	xyz[1] = (vertex & 1) ? 10 : -10;
	xyz[2] = (vertex & 2) ? 10 : -10;
	return 1;
}

static int segment_is_explored(void *user, int segment)
{
	certifier_fixture *fixture = (certifier_fixture *) user;

	return fixture->explored[segment];
}

static int wall_shootable_from_position(
    void *user, int segment, const int from_pos[3], int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) from_pos;
	fixture->wall_shootable_calls++;
	if (wall == fixture->position_sensitive_wall) {
		if (segment == fixture->detailed_shootable_segment &&
		    from_pos[1] != 0)
			return 1;
		return fixture->shootable_segment[segment];
	}
	return fixture->wall_shootable[wall];
}

static int wall_potentially_shootable_from_position(
    void *user, int segment, const int from_pos[3], int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) from_pos;
	fixture->wall_shootable_calls++;
	if (wall == fixture->position_sensitive_wall)
		return fixture->potentially_shootable_segment[segment];
	return fixture->wall_shootable[wall];
}

static int wall_shot_incidence_cosine(
    void *user, const int from_pos[3], int wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	int segment;
	(void) wall;

	for (segment = 0; segment < fixture->num_segments; ++segment)
		if (fixture->center_x[segment] == from_pos[0])
			return fixture->incidence_cosine[segment];
	return LEVEL_METADATA_SHOT_COSINE_ONE;
}

static level_metadata_scan_view make_view(certifier_fixture *fixture)
{
	level_metadata_scan_view view;

	memset(&view, 0, sizeof(view));
	view.user = fixture;
	view.num_segments = fixture->num_segments;
	view.num_walls = TEST_WALLS;
	view.num_triggers = TEST_TRIGGERS;
	view.navigator_radius = 10;
	view.wall_type_door = 1;
	view.wall_type_illusion = 2;
	view.wall_type_open = 3;
	view.wall_flag_door_opened = 2;
	view.wall_flag_door_locked = 4;
	view.wall_flag_buddy_proof = 128;
	view.wall_clip_hidden = 8;
	view.wall_key_none = 0;
	view.wall_key_blue = 1;
	view.wall_key_red = 2;
	view.wall_key_gold = 3;
	view.obj_type_powerup = 2;
	view.obj_type_control_center = 3;
	view.obj_flag_should_be_dead = 1;
	view.powerup_key_blue = 10;
	view.powerup_key_red = 20;
	view.powerup_key_gold = 30;
	view.trigger_flag_disabled = 1;
	view.trigger_flag_one_shot = 2;
	view.trigger_type_open_wall = 9;
	view.trigger_type_unlock_door = 10;
	view.trigger_type_close_wall = 11;
	view.trigger_type_close_door = 12;
	view.segment_child = segment_child;
	view.reverse_side = reverse_side;
	view.side_is_flyable = side_is_flyable;
	view.side_clearance_radius = side_clearance;
	view.side_is_hard_blocked = side_is_hard_blocked;
	view.side_is_control_center_link = side_is_control_center_link;
	view.wall_num = wall_num;
	view.wall_segment = wall_segment;
	view.wall_side = wall_side;
	view.wall_type = wall_type;
	view.wall_flags = wall_flags;
	view.wall_is_opening = wall_is_opening;
	view.wall_keys = wall_keys;
	view.wall_clip_flags = wall_clip_flags;
	view.wall_is_shootable_trigger = wall_is_shootable_trigger;
	view.trigger_type = trigger_type;
	view.trigger_flags = trigger_flags;
	view.trigger_was_activated = trigger_was_activated;
	view.trigger_link_count = trigger_link_count;
	view.trigger_link_segment = trigger_link_segment;
	view.trigger_link_side = trigger_link_side;
	view.triggered_side_opener_count = triggered_side_opener_count;
	view.object_count = object_count;
	view.object_type = object_type;
	view.object_id = object_id;
	view.object_flags = object_flags;
	view.object_segment = object_segment;
	view.object_position = object_position;
	view.segment_center = segment_center;
	view.side_center = side_center;
	view.segment_vertex = segment_vertex;
	view.segment_is_explored = segment_is_explored;
	view.wall_shootable_from_position = wall_shootable_from_position;
	view.wall_potentially_shootable_from_position =
	    wall_potentially_shootable_from_position;
	view.wall_shot_incidence_cosine = wall_shot_incidence_cosine;
	return view;
}

static void initialize_fixture(certifier_fixture *fixture)
{
	int segment;
	int side;

	memset(fixture, 0, sizeof(*fixture));
	fixture->num_segments = TEST_SEGMENTS;
	fixture->object_type = 3;
	fixture->object_segment = 2;
	fixture->narrow_wall = -1;
	fixture->position_sensitive_wall = -1;
	fixture->detailed_shootable_segment = -1;
	for (segment = 0; segment < TEST_SEGMENTS; ++segment) {
		fixture->center_x[segment] = 100 + segment;
		fixture->incidence_cosine[segment] =
		    LEVEL_METADATA_SHOT_COSINE_ONE;
	}
	for (segment = 0; segment < TEST_SEGMENTS; ++segment)
		for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			fixture->child[segment][side] = -1;
			fixture->wall[segment][side] = -1;
		}
	for (segment = 0; segment + 1 < TEST_SEGMENTS; ++segment) {
		fixture->child[segment][0] = segment + 1;
		fixture->wall[segment][0] = segment;
		fixture->child[segment + 1][1] = segment;
		fixture->wall[segment + 1][1] = segment;
	}
	for (segment = 0; segment < TEST_WALLS; ++segment) {
		fixture->wall_type[segment] = 1;
		fixture->wall_shootable[segment] = 1;
		fixture->wall_trigger[segment] = segment < TEST_TRIGGERS ? segment : -1;
	}
	for (segment = 0; segment < TEST_TRIGGERS; ++segment)
		fixture->trigger_type[segment] = 9;
}

static void initialize_plan(route_planner_plan_summary *plan)
{
	level_metadata_route_step *step;

	memset(&Prepared, 0, sizeof(Prepared));
	memset(&Workspace, 0, sizeof(Workspace));
	memset(plan, 0, sizeof(*plan));
	Prepared.route_status = LEVEL_METADATA_ROUTE_OK;
	Prepared.route_step_count = 5;
	Prepared.route_steps[0].kind = LEVEL_METADATA_ROUTE_START;
	step = &Prepared.route_steps[1];
	step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	step->trigger_num = 0;
	step->wall_num = 0;
	step->seg = 0;
	step->path_segment_count = 1;
	step->path_terminal_segment = 0;
	step->activation_pos_valid = 1;
	step->activation_pos[0] = 10;
	step->aim_pos_valid = 1;
	step->aim_pos[0] = 20;
	step->opened_link_count = 1;
	step->opened_link_wall[0] = 0;
	step = &Prepared.route_steps[2];
	step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	step->trigger_num = 1;
	step->wall_num = 1;
	step->seg = 1;
	step->path_segment_count = 1;
	step->path_terminal_segment = 1;
	step->activation_pos_valid = 1;
	step->activation_pos[0] = 11;
	step->aim_pos_valid = 1;
	step->aim_pos[0] = 21;
	step->opened_link_count = 1;
	step->opened_link_wall[0] = 1;
	step = &Prepared.route_steps[3];
	step->kind = LEVEL_METADATA_ROUTE_REACTOR;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR;
	step->seg = 2;
	step->path_segment_count = 1;
	step->path_terminal_segment = 2;
	step = &Prepared.route_steps[4];
	step->kind = LEVEL_METADATA_ROUTE_EXIT;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
	step->seg = 3;
	step->path_segment_count = 1;
	step->path_terminal_segment = 3;
	plan->endpoint_kind = ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL;
	plan->route_step_count = Prepared.route_step_count;
	plan->first_pending_step = 1;
	plan->first_pending_path_segment_count = 1;
	plan->first_pending_path_terminal_segment = 0;
	plan->partial_frontier_segment = -1;
}

static int certify(
    level_metadata_scan_view *view,
    const route_planner_plan_summary *prepared_plan,
    route_planner_plan_summary *live_plan,
    guidebot_route_validity_certificate *certificate,
    guidebot_route_certifier_summary *summary)
{
	return guidebot_route_certify_current_state(
	    view, &Prepared, prepared_plan, &Workspace, &Live, live_plan,
	    certificate, summary);
}

static int select_compiled(
    level_metadata_scan_view *view,
    const route_planner_plan_summary *compiled_plan,
    route_planner_plan_summary *live_plan,
    guidebot_route_validity_certificate *certificate,
    guidebot_route_certifier_summary *summary)
{
	return guidebot_route_select_compiled_current_state(
	    view, &Prepared, compiled_plan, &Live, live_plan, certificate,
	    summary);
}

static void test_exhausted_plan_preserves_decision_status(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan, live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	guidebot_route_decision decision;
	static const struct {
		int route, decision;
	} cases[] = {
		{ LEVEL_METADATA_ROUTE_FAILED, GUIDEBOT_ROUTE_DECISION_FAILED },
		{ LEVEL_METADATA_ROUTE_PARTIAL, GUIDEBOT_ROUTE_DECISION_PARTIAL },
		{ LEVEL_METADATA_ROUTE_OK, GUIDEBOT_ROUTE_DECISION_COMPLETE },
	};

	/* A failed search may publish only the start. Both selection paths must
	 * preserve the reason that no further action is available. */
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
		initialize_fixture(&fixture);
		initialize_plan(&compiled_plan);
		view = make_view(&fixture);
		Prepared.route_step_count = 1;
		Prepared.route_status = cases[i].route;
		assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
		assert(live_plan.first_pending_step == -1);
		assert(guidebot_route_decision_project(&Live, &live_plan, NULL, 1, -1, &decision));
		assert(decision.status == cases[i].decision);
		assert(certify(&view, &compiled_plan, &live_plan, &certificate, &summary));
		assert(live_plan.first_pending_step == -1);
		assert(guidebot_route_decision_project(&Live, &live_plan, NULL, 1, -1, &decision));
		assert(decision.status == cases[i].decision);
	}
}

static void test_compiled_selector_never_restores_collected_key(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_GOLD;
	Prepared.route_steps[1].kind = LEVEL_METADATA_ROUTE_KEY;
	Prepared.route_steps[1].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
	Prepared.route_steps[1].key_index = 2;
	Prepared.route_steps[1].seg = 1;
	Prepared.route_steps[1].path_terminal_segment = 1;
	Prepared.route_steps[2].seg = 4;
	Prepared.route_steps[2].path_terminal_segment = 4;
	fixture.segment_child_calls = 0;

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 2);
	assert(summary.selected_segment == 4);
	assert(live_plan.first_pending_step == 2);
	assert(certificate.source_trigger == 1);
	assert(summary.evaluated_edges <= TEST_SEGMENTS * LEVEL_METADATA_MAX_SIDES);
}

static void test_compiled_selector_blocks_removed_switch_surface(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.wall_trigger = wall_trigger;
	Prepared.route_steps[1].opened_link_count = 0;
	fixture.wall_type[0] = view.wall_type_open;

	assert(!select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == -1);
	assert(summary.blocking_step == 1);
	assert(certificate.status == GUIDEBOT_ROUTE_CERTIFICATE_INVALID);
	assert(!certify(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == -1);
	assert(summary.blocking_step == 1);
	assert(certificate.status == GUIDEBOT_ROUTE_CERTIFICATE_INVALID);
}

static int wall_is_restoring(void *user, int wall)
{
	certifier_fixture *fixture = user;
	return wall >= 0 && wall < TEST_WALLS && fixture->wall_restoring[wall];
}

static void test_compiled_selector_waits_for_restoring_switch(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan, live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	int closed_type;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.wall_is_restoring = wall_is_restoring;
	Prepared.route_steps[1].opened_link_count = 0;
	closed_type = fixture.wall_type[0];
	fixture.wall_type[0] = view.wall_type_open;
	fixture.wall_restoring[0] = 1;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary) ==
	       GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(summary.blocking_step == 1);
	fixture.wall_type[0] = closed_type;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary) ==
	       GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	fixture.wall_restoring[0] = 0;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary) ==
	       GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(summary.selected_step == 1);
}

static void test_compiled_selector_restores_removed_switch_surface(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.wall_trigger = wall_trigger;
	Prepared.route_steps[1].opened_link_count = 0;
	fixture.wall_type[0] = view.wall_type_open;
	fixture.wall_open[0] = 1;
	fixture.trigger_type[1] = view.trigger_type_close_wall;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 0;
	fixture.trigger_link_side[1][0] = 0;
	fixture.wall_shootable[1] = 0;
	fixture.wall_type[1] = view.wall_type_open;
	fixture.wall_open[1] = 1;

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 1);
	assert(summary.used_prepared_fallback);
	assert(Live.route_steps[1].trigger_num == 1);
	assert(Live.route_steps[1].wall_num == 1);
	assert(Live.route_steps[1].is_switch_restorer);
	assert(Live.route_steps[1].restored_wall_num == 0);
	assert(Live.route_steps[1].activation_kind ==
	       LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER);
	assert(certificate.source_trigger == 1);
	assert(certificate.source_wall == 1);
	assert(certify(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.used_prepared_fallback);
}

static void test_one_shot_close_trigger_stays_complete_after_reopen(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	Prepared.route_steps[1].trigger_type = view.trigger_type_close_wall;
	fixture.wall_open[0] = 1;
	fixture.trigger_flags[0] = view.trigger_flag_one_shot;
	fixture.trigger_activated[0] = 1;

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 2);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	fixture.trigger_activated[0] = 0;
	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 2);
}

static void test_compiled_selector_rebinds_moving_key_object(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_gold;
	fixture.object_segment = 4;
	Prepared.route_steps[1].kind = LEVEL_METADATA_ROUTE_KEY;
	Prepared.route_steps[1].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
	Prepared.route_steps[1].key_index = 2;
	Prepared.route_steps[1].seg = 1;
	Prepared.route_steps[1].path_terminal_segment = 1;

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 4);
	assert(Live.route_steps[1].seg == 4);
	assert(live_plan.first_pending_path_terminal_segment == 4);
}

static void test_compiled_selector_preserves_reactor_firing_segment(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	Prepared.route_step_count = 2;
	Prepared.route_steps[1] = Prepared.route_steps[3];
	Prepared.route_steps[1].seg = 4;
	Prepared.route_steps[1].path_terminal_segment = 2;
	Prepared.route_steps[1].activation_pos_valid = 1;
	compiled_plan.route_step_count = 2;
	compiled_plan.first_pending_step = 1;
	compiled_plan.first_pending_path_terminal_segment = 2;

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 2);
	assert(live_plan.first_pending_path_terminal_segment == 2);
}

static void test_compiled_selector_chooses_reachable_switch_guidance(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_route_step *step;
	int wall;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	for (wall = 0; wall < TEST_WALLS; ++wall)
		fixture.wall_open[wall] = 1;
	step = &Prepared.route_steps[1];
	step->opened_link_count = 0;
	step->aim_pos[0] = 25;
	step->switch_guidance_candidate_count = 3;
	step->switch_guidance_candidate_seg[0] = 4;
	step->switch_guidance_candidate_quality[0] =
	    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED_STEEP;
	step->switch_guidance_candidate_incidence[0] = 10000;
	step->switch_guidance_candidate_pos[0][0] = 40;
	step->switch_guidance_candidate_seg[1] = 2;
	step->switch_guidance_candidate_quality[1] =
	    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	step->switch_guidance_candidate_incidence[1] =
	    LEVEL_METADATA_SHOT_COSINE_ONE;
	step->switch_guidance_candidate_pos[1][0] = 20;
	step->switch_guidance_candidate_seg[2] = 99;
	step->switch_guidance_candidate_quality[2] =
	    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	step->switch_guidance_candidate_incidence[2] =
	    LEVEL_METADATA_SHOT_COSINE_ONE;

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 2);
	assert(summary.reranked_firing_position);
	assert(summary.visited_segments == TEST_SEGMENTS);
	assert(Live.route_steps[1].seg == 2);
	assert(Live.route_steps[1].activation_pos[0] == 20);
	assert(Live.route_steps[1].switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);

	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.position_sensitive_wall = step->wall_num;
	fixture.shootable_segment[2] = 0;
	fixture.shootable_segment[4] = 1;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(Live.route_steps[1].seg == 4);
	assert(Live.route_steps[1].activation_pos[0] == 40);

	/* One fewer movement segment should not replace a short, square shot
	 * with a longer, angled one. Reconsider if that pose becomes blocked. */
	step->switch_guidance_candidate_quality[0] = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	step->switch_guidance_candidate_incidence[0] = LEVEL_METADATA_SHOT_COSINE_ONE;
	step->switch_guidance_candidate_seg[1] = 3;
	step->switch_guidance_candidate_pos[1][0] = 0;
	step->switch_guidance_candidate_incidence[1] = 57000;
	fixture.shootable_segment[3] = 1;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 4);
	fixture.shootable_segment[4] = 0;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 3);
	fixture.shootable_segment[3] = 0;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(Live.route_steps[1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER);
	assert(Live.route_steps[1].path_terminal_segment == view.start_segment);
	assert(!Live.route_steps[1].activation_pos_valid);
	assert(Prepared.route_steps[1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);

	/* The ricochet has no direct line of sight. Keep its prepared launch and aim. */
	step->requires_phoenix = 1;
	step->seg = step->path_terminal_segment = 4;
	step->activation_pos[0] = 42;
	view.phoenix_equipped = 1;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 4 && !summary.reranked_firing_position);
	assert(Live.route_steps[1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(Live.route_steps[1].activation_pos[0] == 42 && Live.route_steps[1].aim_pos[0] == 25);
	assert(certify(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 4 && !summary.reranked_firing_position);
	assert(Live.route_steps[1].activation_pos[0] == 42 && Live.route_steps[1].aim_pos[0] == 25);
}

static void test_reflected_switch_requirements(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan, live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_route_step selected;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	level_metadata_route_step *step = &Prepared.route_steps[1];
	step->requires_phoenix = 1;
	for (int invalid = 0; invalid < 5; ++invalid) {
		view.phoenix_equipped = invalid != 0;
		view.phoenix_needs_energy = invalid == 1;
		step->activation_pos_valid = invalid != 2;
		step->aim_pos_valid = invalid != 3;
		step->aim_pos[0] = invalid == 4 ? step->activation_pos[0] : 20;
		assert(!select_compiled(&view, &plan, &live_plan, &certificate, &summary));
		assert(!certify(&view, &plan, &live_plan, &certificate, &summary));
		assert(!guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	}
	step->aim_pos[0] = 20;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));

	/* Ordinary switches and doors have no Phoenix inventory requirement */
	step->requires_phoenix = 0;
	view.phoenix_equipped = 0;
	view.phoenix_needs_energy = 1;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	assert(selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	assert(selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR);
}

static void test_switch_behind_its_own_gate(void)
{
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.wall_trigger = wall_trigger;
	level_metadata_route_step step = { 0 };
	step.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER;
	step.wall_num = 3;
	step.trigger_num = 0;
	fixture.wall_trigger[3] = 0;
	fixture.wall_trigger[1] = -1;
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	fixture.trigger_link_side[0][0] = 0;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	assert(guidebot_route_switch_gate(&view, &step) == 1);
	/* Preserve an existing firing position. Never infer the locked face
	 * from a different switch, a used link or an ambiguous target. */
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	assert(guidebot_route_switch_gate(&view, &step) < 0);
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER;
	fixture.wall_trigger[3] = 1;
	assert(guidebot_route_switch_gate(&view, &step) < 0);
	fixture.wall_trigger[3] = 0;
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(guidebot_route_switch_gate(&view, &step) < 0);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_link_count[0] = 2;
	assert(guidebot_route_switch_gate(&view, &step) < 0);
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_side[0][0] = LEVEL_METADATA_MAX_SIDES;
	assert(guidebot_route_switch_gate(&view, &step) < 0);
	fixture.trigger_link_side[0][0] = 0;
	fixture.wall_extra_flags[1] = 0;
	assert(guidebot_route_switch_gate(&view, &step) < 0);
}

static void test_compiled_approximate_pose_observes_live_door(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary compiled_plan;
	guidebot_route_certifier_summary summary = { 0 };
	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.wall_open[0] = 1;

	/* Room 2 needs a player with the key. A previously blocked shot
	 * from room 1 now reaches the switch without crossing that door. */
	level_metadata_route_step step = Prepared.route_steps[1];
	step.seg = step.path_terminal_segment = 2;
	step.wall_num = 2;
	step.opened_link_count = 0;
	step.switch_guidance_candidate_count = 1;
	step.switch_guidance_candidate_seg[0] = 1;
	step.switch_guidance_candidate_pos[0][0] = fixture.center_x[1];
	step.switch_guidance_candidate_quality[0] = LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	fixture.position_sensitive_wall = step.wall_num;
	fixture.shootable_segment[1] = 1;
	view.wall_shootable_from_position = wall_potentially_shootable_from_position;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	level_metadata_route_step current = step;
	assert(guidebot_route_prepare_compiled_step_current(&view, &current, &summary));
	assert(current.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(current.seg == 1 && current.activation_pos[0] == fixture.center_x[1]);
	assert(fixture.wall_shootable_calls == 1);

	fixture.shootable_segment[1] = 0;
	fixture.potentially_shootable_segment[1] = 1;
	current = step;
	assert(guidebot_route_prepare_compiled_step_current(&view, &current, &summary));
	assert(current.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_UNRESOLVED_TRIGGER);
}

static void test_compiled_selector_recovers_access_without_completing_objective(void)
{
	int scenario;
	for (scenario = 0; scenario < 8; ++scenario) {
		certifier_fixture fixture;
		level_metadata_scan_view view;
		route_planner_plan_summary compiled_plan, live_plan;
		guidebot_route_validity_certificate certificate;
		guidebot_route_certifier_summary summary;
		level_metadata_route_step *step;
		initialize_fixture(&fixture);
		initialize_plan(&compiled_plan);
		view = make_view(&fixture);
		view.start_segment = 0;
		view.wall_type_closed = 4;
		view.wall_trigger = wall_trigger;
		fixture.wall_open[0] = fixture.wall_open[2] = 1;
		fixture.wall_type[0] = view.wall_type_open;
		fixture.wall_type[1] = view.wall_type_closed;
		fixture.wall_shootable[0] = 0;
		fixture.wall_trigger[0] = 1;
		fixture.wall_trigger[1] = fixture.wall_trigger[2] = -1;
		fixture.wall_trigger[3] = 0;
		fixture.trigger_link_count[1] = 1;
		fixture.trigger_link_segment[1][0] = 1;
		fixture.trigger_link_side[1][0] = 0;
		step = &Prepared.route_steps[1];
		step->wall_num = 3;
		step->seg = step->path_terminal_segment = 4;
		step->opened_link_count = 0;
		step->switch_guidance_candidate_count = 1;
		step->switch_guidance_candidate_seg[0] = 4;
		step->switch_guidance_candidate_pos[0][0] = 104;
		if (scenario == 1)
			fixture.trigger_flags[1] = view.trigger_flag_disabled;
		if (scenario == 2)
			fixture.trigger_link_count[1] = 0;
		if (scenario == 3) {
			fixture.narrow_wall = 1;
			fixture.narrow_clearance = 5;
		}
		if (scenario == 4 || scenario == 5) {
			fixture.trigger_type[1] = view.trigger_type_unlock_door;
			fixture.wall_type[1] = view.wall_type_door;
			fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
			fixture.wall_key[1] = view.wall_key_blue;
			if (scenario == 5)
				view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
		}
		if (scenario == 6) {
			step->kind = LEVEL_METADATA_ROUTE_EXIT;
			step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
		}
		if (scenario == 7) {
			fixture.wall_shootable[0] = 1;
			fixture.wall_trigger[3] = 1;
			step->trigger_num = 1;
		}
		assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
		assert(live_plan.first_pending_step == 1);
		if (scenario == 0 || scenario == 5 || scenario == 6) {
			assert(Live.route_steps[1].is_switch_restorer == LEVEL_METADATA_ROUTE_RECOVERY_ACCESS);
			assert(Live.route_steps[1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER);
			assert(Live.route_steps[1].trigger_num == 1);
			assert(Live.route_steps[1].seg == 0);
		} else if (scenario == 7) {
			assert(!Live.route_steps[1].is_switch_restorer);
			assert(Live.route_steps[1].activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
			assert(Live.route_steps[1].trigger_num == step->trigger_num);
			assert(Live.route_steps[1].wall_num == 0);
		} else {
			assert(!Live.route_steps[1].is_switch_restorer);
			assert(Live.route_steps[1].wall_num == 3);
		}
		assert(fixture.wall_shootable_calls == 0);
		assert(Prepared.route_steps[1].wall_num == 3);
	}
}

static void test_access_trigger_beyond_owned_key_door(void)
{
	int scenario;
	for (scenario = 0; scenario < 3; ++scenario) {
		certifier_fixture fixture;
		level_metadata_scan_view view;
		route_planner_plan_summary compiled_plan, live_plan;
		guidebot_route_validity_certificate certificate;
		guidebot_route_certifier_summary summary;
		initialize_fixture(&fixture);
		initialize_plan(&compiled_plan);
		view = make_view(&fixture);
		view.wall_trigger = wall_trigger;
		view.wall_type_closed = 4;
		view.start_segment = 0;
		view.initial_key_mask = scenario ? LEVEL_METADATA_KEY_MASK_BLUE : 0;
		fixture.detailed_geometry = 1;
		fixture.wall_key[0] = view.wall_key_blue;
		if (scenario == 2)
			fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
		fixture.wall_open[1] = fixture.wall_open[2] = 1;
		fixture.wall_type[3] = view.wall_type_closed;
		for (int wall = 0; wall < TEST_WALLS; ++wall) {
			fixture.wall_trigger[wall] = -1;
			fixture.wall_shootable[wall] = 0;
		}
		fixture.wall_trigger[2] = 0;
		fixture.trigger_link_count[0] = 1;
		fixture.trigger_link_segment[0][0] = 3;
		fixture.trigger_link_side[0][0] = 0;
		Prepared.route_steps[1].kind = LEVEL_METADATA_ROUTE_EXIT;
		Prepared.route_steps[1].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
		Prepared.route_steps[1].seg = Prepared.route_steps[1].path_terminal_segment = 4;
		Prepared.route_steps[1].wall_num = 3;
		assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
		if (scenario == 1) {
			assert(Live.route_steps[1].is_switch_restorer == LEVEL_METADATA_ROUTE_RECOVERY_ACCESS);
			assert(Live.route_steps[1].trigger_num == 0);
			assert(Live.route_steps[1].seg == 2);
			assert(!guidebot_route_side_passable_current(&view, 0, 0));
		} else
			assert(!Live.route_steps[1].is_switch_restorer);
		assert(Prepared.route_steps[1].kind == LEVEL_METADATA_ROUTE_EXIT);
		assert(fixture.wall_shootable_calls == 0);
	}
}

static void test_compiled_selector_replaces_switch_aim_with_local_fallback(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	memcpy(
	    Prepared.route_steps[1].aim_pos,
	    Prepared.route_steps[1].activation_pos,
	    sizeof(Prepared.route_steps[1].aim_pos));

	assert(select_compiled(
	    &view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.approximate_firing_position);
	assert(Live.route_steps[1].activation_pos[0] == 100);
	assert(memcmp(
	           Live.route_steps[1].activation_pos,
	           Live.route_steps[1].aim_pos,
	           sizeof(Live.route_steps[1].activation_pos)) != 0);
}

static void test_current_start_and_accessibility_select_action(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	if (!certify(
	        &view, &prepared_plan, &live_plan, &certificate, &summary))
		fprintf(
		    stderr, "initial certification failed visited=%u edges=%u actions=%u rejected=%u\n",
		    summary.visited_segments, summary.evaluated_edges,
		    summary.evaluated_actions, summary.rejected_actions);
	assert(summary.selected_step >= 0);
	assert(live_plan.first_pending_step == 1);
	assert(summary.selected_segment == 0);
	assert(certificate.status == GUIDEBOT_ROUTE_CERTIFICATE_VALID);

	fixture.wall_open[0] = 1;
	view.start_segment = 1;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_step == 2);
	assert(summary.selected_segment == 1);
	assert(certificate.source_trigger == 1);

	fixture.wall_open[1] = 1;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_step == 3);
	assert(summary.selected_segment == 2);

	view.initial_control_center_destroyed = 1;
	fixture.object_dead = 1;
	fixture.wall_open[2] = 1;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_step == 4);
	assert(summary.selected_segment == 3);
}

static void test_first_reachable_required_action_preserves_order(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	Prepared.route_steps[2].seg = 0;
	Prepared.route_steps[2].path_terminal_segment = 0;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 0);
	assert(live_plan.first_pending_step == 1);
	assert(certificate.source_trigger == 0);
}

static void test_identical_state_is_history_independent(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary first_plan;
	route_planner_plan_summary second_plan;
	guidebot_route_validity_certificate first_certificate;
	guidebot_route_validity_certificate second_certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_state first_state;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 1;
	fixture.wall_open[0] = 1;
	assert(certify(
	    &view, &prepared_plan, &first_plan, &first_certificate, &summary));
	first_state = Live;
	fixture.wall_open[2] = 1;
	fixture.wall_open[2] = 0;
	assert(certify(
	    &view, &prepared_plan, &second_plan, &second_certificate, &summary));
	assert(memcmp(&first_plan, &second_plan, sizeof(first_plan)) == 0);
	assert(memcmp(
	           &first_certificate, &second_certificate,
	           sizeof(first_certificate)) == 0);
	assert(memcmp(&first_state, &Live, sizeof(first_state)) == 0);
}

static void test_disabled_action_uses_reachable_prepared_alternative(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 1;
	fixture.wall_open[0] = 1;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	Prepared.route_steps[3].kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	Prepared.route_steps[3].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	Prepared.route_steps[3].wall_num = 2;
	Prepared.route_steps[3].seg = 1;
	Prepared.route_steps[3].path_terminal_segment = 1;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.rejected_actions == 0);
	assert(summary.evaluated_actions == 1);
	assert(summary.selected_step == 3);
	assert(summary.selected_segment == 1);
	assert(live_plan.first_pending_step == 3);
	assert(certificate.status == GUIDEBOT_ROUTE_CERTIFICATE_VALID);
}

static void test_destroyed_switch_stays_complete_when_link_recloses(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.wall_shootable[0] = 0;
	fixture.trigger_activated[0] = 1;
	assert(!fixture.wall_open[0]);

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 2);

	Prepared.route_steps[1].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER;
	fixture.trigger_activated[0] = 0;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_step == 1);
	assert(certificate.source_trigger == 0);
}

static void test_equal_switch_positions_use_segment_center(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	memcpy(
	    Prepared.route_steps[1].aim_pos,
	    Prepared.route_steps[1].activation_pos,
	    sizeof(Prepared.route_steps[1].aim_pos));

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_step == 1);
	assert(Live.route_steps[1].activation_pos[0] == 100);
	assert(Live.route_steps[1].activation_pos[0] !=
	       Live.route_steps[1].aim_pos[0]);
}

static void test_remote_cached_switch_position_reranks_near_switch(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	int first_call_count;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.shootable_segment[0] = 1;
	fixture.shootable_segment[3] = 1;
	fixture.center_x[0] = 100;
	fixture.center_x[1] = 200;
	fixture.center_x[2] = 300;
	fixture.center_x[3] = 390;
	Prepared.route_steps[1].activation_pos[0] = 100;
	Prepared.route_steps[1].aim_pos[0] = 400;
	fixture.child[0][2] = 1;
	fixture.child[1][2] = 0;
	fixture.child[1][3] = 2;
	fixture.child[2][3] = 1;
	fixture.child[2][4] = 3;
	fixture.child[3][4] = 2;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 3);
	assert(summary.reranked_firing_position);
	assert(!summary.firing_cache_hit);
	assert(summary.evaluated_firing_positions > 0);
	assert(summary.evaluated_firing_positions <= TEST_SEGMENTS + 1);
	assert(Live.route_steps[1].seg == 3);
	assert(Live.route_steps[1].activation_pos[0] == 390);
	assert(live_plan.first_pending_path_terminal_segment == 3);
	first_call_count = fixture.wall_shootable_calls;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 3);
	assert(summary.firing_cache_hit);
	assert(summary.evaluated_firing_positions == 0);
	assert(fixture.wall_shootable_calls - first_call_count == 1);
}

static void test_budgeted_certification_resumes_without_repeating_candidates(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	guidebot_route_certifier_budget budget;
	int pending_ticks = 0;
	int result;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.shootable_segment[0] = 1;
	fixture.shootable_segment[3] = 1;
	fixture.center_x[0] = 100;
	fixture.center_x[1] = 200;
	fixture.center_x[2] = 300;
	fixture.center_x[3] = 390;
	Prepared.route_steps[1].activation_pos[0] = 100;
	Prepared.route_steps[1].aim_pos[0] = 400;
	fixture.child[0][2] = 1;
	fixture.child[1][2] = 0;
	fixture.child[1][3] = 2;
	fixture.child[2][3] = 1;
	fixture.child[2][4] = 3;
	fixture.child[3][4] = 2;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = 1;
	guidebot_route_certifier_reset_job(&Workspace);
	do {
		int calls_before = fixture.wall_shootable_calls;

		result = guidebot_route_certify_current_state_budgeted(
		    &view, &Prepared, &prepared_plan, &Workspace, &Live,
		    &live_plan, &certificate, &summary, &budget);
		assert(fixture.wall_shootable_calls - calls_before <= 1);
		if (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING)
			pending_ticks++;
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING &&
	         pending_ticks < 700);
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(pending_ticks > 1);
	assert(summary.selected_segment == 3);
	assert(summary.evaluated_firing_positions > 0);
	assert(summary.evaluated_firing_positions <= TEST_SEGMENTS + 1);
}

static void test_budgeted_certification_keeps_start_while_companion_moves(void)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_scan_view view;
	route_planner_plan_summary live_plan;
	route_planner_plan_summary prepared_plan;
	int pending_ticks = 0;
	int result;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = 1;
	guidebot_route_certifier_reset_job(&Workspace);
	do {
		result = guidebot_route_certify_current_state_budgeted(
		    &view, &Prepared, &prepared_plan, &Workspace, &Live,
		    &live_plan, &certificate, &summary, &budget);
		if (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING) {
			pending_ticks++;
			view.start_segment = view.start_segment ? 0 : 1;
			assert(Workspace.job_start_segment == 0);
		}
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING &&
	         pending_ticks < 300);
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(pending_ticks > 1);
}

static void test_budgeted_certification_skips_trigger_completed_mid_scan(void)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_scan_view view;
	route_planner_plan_summary live_plan;
	route_planner_plan_summary prepared_plan;
	int pending_ticks = 0;
	int result;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.shootable_segment[0] = 1;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = 1;
	guidebot_route_certifier_reset_job(&Workspace);
	result = guidebot_route_certify_current_state_budgeted(
	    &view, &Prepared, &prepared_plan, &Workspace, &Live, &live_plan,
	    &certificate, &summary, &budget);
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	fixture.wall_open[0] = 1;
	do {
		result = guidebot_route_certify_current_state_budgeted(
		    &view, &Prepared, &prepared_plan, &Workspace, &Live,
		    &live_plan, &certificate, &summary, &budget);
		if (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING)
			pending_ticks++;
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING &&
	         pending_ticks < 300);
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(summary.selected_step == 2);
	assert(live_plan.first_pending_step == 2);
}

static void test_budgeted_unexplored_scan_publishes_complete_component(void)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	level_metadata_scan_view view;
	level_metadata_unexplored_route result;
	int pending_ticks = 0;
	int scan_result;
	int wall;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.explored[0] = 1;
	fixture.child[2][0] = -1;
	fixture.child[3][1] = -1;
	for (wall = 0; wall < TEST_WALLS; ++wall)
		fixture.wall_open[wall] = 1;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = 1;
	memset(&result, 0, sizeof(result));
	result.target_seg = -1;
	result.waypoint_seg = -1;
	guidebot_route_certifier_reset_job(&Workspace);
	do {
		scan_result = guidebot_route_find_unexplored_budgeted(
		    &view, &Workspace, &result, &budget);
		if (scan_result == GUIDEBOT_ROUTE_CERTIFIER_PENDING) {
			assert(result.target_seg == -1);
			pending_ticks++;
		}
	} while (scan_result == GUIDEBOT_ROUTE_CERTIFIER_PENDING &&
	         pending_ticks < 200);
	assert(scan_result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(pending_ticks > 1);
	assert(result.component_size == 2);
	assert(result.target_seg == 1);
	assert(result.waypoint_seg == 1);
	assert(result.direct_reachable);
}

static void test_unexplored_scan_prefers_larger_locked_component(void)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	level_metadata_scan_view view;
	level_metadata_unexplored_route result;
	int scan_result;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.explored[0] = 1;
	fixture.child[1][0] = -1;
	fixture.child[2][1] = -1;
	fixture.wall_open[0] = 1;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = 2;
	memset(&result, 0, sizeof(result));
	result.target_seg = -1;
	result.waypoint_seg = -1;
	guidebot_route_certifier_reset_job(&Workspace);
	do {
		scan_result = guidebot_route_find_unexplored_budgeted(
		    &view, &Workspace, &result, &budget);
	} while (scan_result == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(scan_result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(result.component_size == 3);
	assert(result.target_seg == 2);
	assert(result.waypoint_seg == 2);
	assert(!result.direct_reachable);
}

static void test_rejected_confirmed_switch_degrades_to_approximate_warning(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	memset(fixture.shootable_segment, 0, sizeof(fixture.shootable_segment));
	fixture.potentially_shootable_segment[0] = 1;
	fixture.potentially_shootable_segment[3] = 1;
	fixture.center_x[0] = 100;
	fixture.center_x[1] = 200;
	fixture.center_x[2] = 300;
	fixture.center_x[3] = 390;
	Prepared.route_steps[1].activation_pos[0] = 100;
	Prepared.route_steps[1].aim_pos[0] = 400;
	Prepared.route_steps[1].switch_shot_quality =
	    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	fixture.child[0][2] = 1;
	fixture.child[1][2] = 0;
	fixture.child[1][3] = 2;
	fixture.child[2][3] = 1;
	fixture.child[2][4] = 3;
	fixture.child[3][4] = 2;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 3);
	assert(summary.approximate_firing_position);
	assert(!summary.steep_firing_position);
	assert(Live.route_steps[1].switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE);
	assert(Live.route_steps[1].activation_pos[0] == 390);
}

static void test_steep_switch_position_loses_to_square_shot(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.shootable_segment[0] = 1;
	fixture.shootable_segment[3] = 1;
	fixture.center_x[0] = 250;
	fixture.center_x[1] = 200;
	fixture.center_x[2] = 300;
	fixture.center_x[3] = 390;
	fixture.incidence_cosine[3] = 1000;
	Prepared.route_steps[1].activation_pos[0] = 390;
	Prepared.route_steps[1].seg = 3;
	Prepared.route_steps[1].path_terminal_segment = 3;
	Prepared.route_steps[1].aim_pos[0] = 400;
	fixture.child[0][2] = 1;
	fixture.child[1][2] = 0;
	fixture.child[1][3] = 2;
	fixture.child[2][3] = 1;
	fixture.child[2][4] = 3;
	fixture.child[3][4] = 2;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 0);
	assert(!summary.steep_firing_position);
	assert(Live.route_steps[1].switch_shot_quality ==
	       LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);
}

static void test_nearby_detailed_switch_pose_avoids_minewide_scan(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.detailed_geometry = 1;
	fixture.detailed_shootable_segment = 3;
	fixture.shootable_segment[0] = 1;
	fixture.center_x[0] = 100;
	fixture.center_x[1] = 200;
	fixture.center_x[2] = 300;
	fixture.center_x[3] = 390;
	Prepared.route_steps[1].aim_pos[0] = 400;
	fixture.child[0][2] = 1;
	fixture.child[1][2] = 0;
	fixture.child[1][3] = 2;
	fixture.child[2][3] = 1;
	fixture.child[2][4] = 3;
	fixture.child[3][4] = 2;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 3);
	assert(summary.evaluated_firing_positions == 2);
	assert(fixture.wall_shootable_calls == 2);
}

static void test_detailed_switch_pose_excludes_aim_point(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.detailed_geometry = 1;
	fixture.detailed_shootable_segment = 3;
	fixture.shootable_segment[0] = 1;
	fixture.center_x[0] = 100;
	fixture.center_x[1] = 200;
	fixture.center_x[2] = 300;
	fixture.center_x[3] = 400;
	Prepared.route_steps[1].aim_pos[0] = 400;
	Prepared.route_steps[1].aim_pos[1] = 10;
	fixture.child[0][2] = 1;
	fixture.child[1][2] = 0;
	fixture.child[1][3] = 2;
	fixture.child[2][3] = 1;
	fixture.child[2][4] = 3;
	fixture.child[3][4] = 2;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_segment == 3);
	assert(memcmp(
	           Live.route_steps[1].activation_pos,
	           Live.route_steps[1].aim_pos,
	           sizeof(Live.route_steps[1].activation_pos)) != 0);
}

static void test_solid_illusion_wall_is_not_passable(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	fixture.wall_type[0] = view.wall_type_illusion;
	assert(!fixture.wall_open[0]);
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_open[0] = 1;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
}

static void test_visible_unlocked_triggered_door_is_physically_passable(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	level_metadata_route_step step;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	memset(&step, 0, sizeof(step));
	step.kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	step.wall_num = 0;
	assert(fixture.wall_type[0] == view.wall_type_door);
	assert(fixture.wall_key[0] == view.wall_key_none);
	assert(triggered_side_opener_count(&fixture, 0, 0) > 0);
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_extra_flags[0] = 0;
	fixture.wall_clip[0] = view.wall_clip_hidden;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.explored[0] = 1;
	fixture.explored[1] = 1;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	assert(!level_metadata_route_step_required_by_world_state(&view, &step));

	/* Maximum S5 opens a door from a remote firing segment */
	step.activation_pos_valid = 1;
	step.seg = 2;
	assert(level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.wall_open[0] = 1;
	assert(!level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.wall_open[0] = 0;
	step.seg = 1;
	assert(!level_metadata_route_step_required_by_world_state(&view, &step));

	/* A guided opening must be repeated when the discovered door closes */
	step.requires_guided_missile = 1;
	assert(level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.wall_open[0] = 1;
	assert(!level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.wall_open[0] = 0;
	assert(level_metadata_route_step_required_by_world_state(&view, &step));
}

static int compound_exit_action_types(void *user, int trigger, int types[LEVEL_METADATA_MAX_TRIGGER_ACTIONS])
{
	types[0] = trigger_type(user, trigger);
	if (trigger == 0) {
		types[1] = 3;
		types[2] = 4;
		return 3;
	}
	return 1;
}

static void test_alternative_exit_preserves_destination_type(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	level_metadata_route_step original, step;
	guidebot_route_certifier_summary summary;
	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.wall_trigger = wall_trigger;
	view.trigger_type_exit = 3;
	view.trigger_type_secret_exit = 4;
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	fixture.trigger_type[0] = view.trigger_type_exit;
	fixture.trigger_type[1] = view.trigger_type_secret_exit;
	memset(&original, 0, sizeof(original));
	original.kind = LEVEL_METADATA_ROUTE_EXIT;
	original.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
	original.trigger_type = view.trigger_type_exit;
	original.seg = original.path_terminal_segment = 3;
	original.wall_num = 3;
	memset(&summary, 0, sizeof(summary));
	step = original;
	assert(guidebot_route_prepare_compiled_step_current(&view, &step, &summary));
	assert(step.seg == 0 && step.wall_num == 0 && step.trigger_num == 0);
	assert(step.trigger_type == view.trigger_type_exit);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	step = original;
	assert(guidebot_route_prepare_compiled_step_current(&view, &step, &summary));
	assert(step.wall_num == original.wall_num);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_type[0] = view.trigger_type_secret_exit;
	step = original;
	assert(guidebot_route_prepare_compiled_step_current(&view, &step, &summary));
	assert(step.wall_num == original.wall_num);
	original.trigger_type = view.trigger_type_secret_exit;
	step = original;
	assert(guidebot_route_prepare_compiled_step_current(&view, &step, &summary));
	assert(step.wall_num == 0 && step.trigger_type == view.trigger_type_secret_exit);
	/* The candidate's first action is a door, but both exit actions survive */
	view.trigger_action_types = compound_exit_action_types;
	fixture.trigger_type[0] = view.trigger_type_open_door;
	original.trigger_type = view.trigger_type_exit;
	step = original;
	assert(guidebot_route_prepare_compiled_step_current(&view, &step, &summary));
	assert(step.wall_num == 0 && step.trigger_type == view.trigger_type_exit);
	original.trigger_type = view.trigger_type_secret_exit;
	step = original;
	assert(guidebot_route_prepare_compiled_step_current(&view, &step, &summary));
	assert(step.wall_num == 0 && step.trigger_type == view.trigger_type_secret_exit);
}

static void test_restoring_wall_blocks_new_paths(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.wall_is_restoring = wall_is_restoring;
	fixture.wall_open[0] = 1;
	fixture.wall_type[0] = view.wall_type_open;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_restoring[0] = 1;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	/* A wall on only the reverse face must also block a currently flyable side */
	fixture.wall[0][0] = -1;
	fixture.wall[1][1] = 0;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	fixture.wall_restoring[0] = 0;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
}

static void test_open_locked_door_is_currently_passable(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[0] =
	    view.wall_flag_door_opened | view.wall_flag_door_locked;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	fixture.wall_extra_flags[0] = view.wall_flag_door_opened;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
}

static void test_keyed_buddy_proof_door_keeps_objective_reachable(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall_key[0] = view.wall_key_blue;
	fixture.hard_blocked[0] = 1;
	fixture.position_sensitive_wall = 0;
	fixture.shootable_segment[1] = 1;
	Prepared.route_steps[1].seg = 1;
	Prepared.route_steps[1].path_terminal_segment = 1;

	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 1);

	view.initial_key_mask = 0;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.blocking_step == 1);
}

static void test_zero_key_door_needs_player_contact(void)
{
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	/* Native files can use a zero byte instead of the KEY_NONE bit. */
	view.wall_key_none = 1;
	view.wall_key_blue = 2;
	view.wall_key_red = 4;
	view.wall_key_gold = 8;
	fixture.wall_key[0] = 0;
	view.triggered_side_opener_count = NULL;
	assert(guidebot_route_gate_player_accessible(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(guidebot_route_segment_has_player_openable_door(&view, 0));
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	assert(!guidebot_route_gate_player_accessible(&view, 0, 0));
	assert(!guidebot_route_segment_has_player_openable_door(&view, 0));
	fixture.wall_extra_flags[0] = 0;
	fixture.wall_clip[0] = view.wall_clip_hidden;
	assert(!guidebot_route_gate_player_accessible(&view, 0, 0));
	fixture.explored[0] = fixture.explored[1] = 1;
	assert(guidebot_route_gate_player_accessible(&view, 0, 0));
	fixture.wall_open[0] = 1;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_open[0] = 0;
	fixture.wall_key[0] = 3;
	assert(!guidebot_route_gate_player_accessible(&view, 0, 0));
	fixture.wall_key[0] = view.wall_key_none;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
}

static void test_keyed_door_blocks_objective_route_but_not_player_progress(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall_key[0] = view.wall_key_blue;
	assert(!fixture.hard_blocked[0]);
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(guidebot_route_segment_has_player_openable_door(&view, 0));
	fixture.wall_clip[0] = view.wall_clip_hidden;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(guidebot_route_segment_has_player_openable_door(&view, 0));
	view.initial_key_mask = 0;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_segment_has_player_openable_door(&view, 0));
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_segment_has_player_openable_door(&view, 0));
	fixture.wall_extra_flags[0] = 0;
	fixture.wall_open[0] = 1;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
}

static void test_reverse_side_keyed_buddy_proof_door_is_player_reachable(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall[1][1] = 1;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.hard_blocked[1] = 1;

	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(guidebot_route_segment_has_player_openable_door(&view, 0));
	/* Reverse-face permissions do not unlock the approached face */
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_segment_has_player_openable_door(&view, 0));
	/* Opening the shared door from the reverse face is already in progress */
	fixture.wall_opening[0] = fixture.wall_opening[1] = 1;
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	fixture.wall_opening[0] = fixture.wall_opening[1] = 0;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	fixture.wall_extra_flags[0] = 0;
	/* An unkeyed Buddy-proof door still needs player assistance */
	fixture.wall_key[1] = view.wall_key_none;
	fixture.wall_extra_flags[1] = view.wall_flag_buddy_proof;
	view.initial_key_mask = 0;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	/* The authored entrance has no trigger prerequisite */
	view.triggered_side_opener_count = NULL;
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(guidebot_route_segment_has_player_openable_door(&view, 0));
	fixture.wall_extra_flags[1] |= view.wall_flag_door_locked;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_segment_has_player_openable_door(&view, 0));
	/* A trigger has already started opening this locked, keyless door */
	fixture.wall_opening[0] = fixture.wall_opening[1] = 1;
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_opening[0] = fixture.wall_opening[1] = 0;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	fixture.wall_extra_flags[1] = view.wall_flag_buddy_proof;
	fixture.wall_key[1] = view.wall_key_blue;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_segment_has_player_openable_door(&view, 0));
}

static void test_physical_frontier_follows_strategic_route(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.hard_blocked[1] = 1;
	fixture.wall_open[0] = 1;
	fixture.wall_open[2] = 1;
	fixture.child[3][0] = -1;
	fixture.wall[3][0] = -1;
	fixture.child[4][1] = -1;
	fixture.wall[4][1] = -1;
	fixture.child[0][2] = 4;
	fixture.wall[0][2] = 3;
	fixture.child[4][3] = 0;
	fixture.wall[4][3] = 3;
	fixture.wall_open[3] = 1;

	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 1);
	assert(guidebot_route_segment_has_player_openable_door(&view, 1));
	/* Center estimates cannot replace the useful keyed-door frontier with a
	 * physically reachable dead end that happens to be closer to the goal */
	fixture.narrow_wall = 0;
	fixture.narrow_clearance = view.navigator_radius - 1;
	assert(guidebot_route_best_physical_frontier(
	           &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 1);
	fixture.narrow_wall = -1;
	fixture.wall_open[1] = 1;
	assert(!guidebot_route_segment_has_player_openable_door(&view, 1));
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 3);
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, 1, 2, -1, -1, &Workspace) == 1);
	fixture.wall_open[1] = 0;
	view.initial_key_mask = 0;
	assert(!guidebot_route_segment_has_player_openable_door(&view, 1));
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 4);
}

static void test_exit_projection_skips_only_countdown_steps(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	level_metadata_route_step selected;
	int selected_index;
	int selected_segment;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	fixture.wall_open[0] = 1;
	Prepared.route_steps[2].kind = LEVEL_METADATA_ROUTE_REACTOR;
	Prepared.route_steps[2].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR;
	Prepared.route_steps[3].kind = LEVEL_METADATA_ROUTE_TRIGGER;
	Prepared.route_steps[3].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	Prepared.route_steps[3].trigger_num = 1;
	Prepared.route_steps[3].wall_num = 1;
	Prepared.route_steps[3].seg = 1;
	Prepared.route_steps[3].path_terminal_segment = 1;
	Prepared.route_steps[3].opened_link_count = 1;
	Prepared.route_steps[3].opened_link_wall[0] = 1;

	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, NULL, &selected, &selected_index, &selected_segment));
	assert(selected_index == 3);
	assert(selected.kind == LEVEL_METADATA_ROUTE_TRIGGER);
	assert(selected_segment == 1);

	fixture.wall_open[1] = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, NULL, &selected, &selected_index, &selected_segment));
	assert(selected_index == 4);
	assert(selected.kind == LEVEL_METADATA_ROUTE_EXIT);
	assert(selected_segment == 3);

	Prepared.route_steps[2].kind = LEVEL_METADATA_ROUTE_BOSS;
	Prepared.route_steps[2].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, NULL, &selected, &selected_index, &selected_segment));
	assert(selected_index == 4);
}

static int alternate_exit(void *user, int room, int side)
{
	(void) user;
	return room == 1 && side == 5;
}

static int projected_exit_target(level_metadata_scan_view *view, const route_planner_plan_summary *plan)
{
	level_metadata_route_step step;
	int index, destination;
	assert(guidebot_route_select_exit_step_current_state(view, &Prepared, plan, &step, &index, &destination));
	assert(destination == step.seg && index >= 0 && step.kind == Prepared.route_steps[index].kind);
	return destination;
}

static void test_exit_corridor_requires_reactor(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.control_center_link[2] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	Prepared.route_steps[4].seg = Prepared.route_steps[4].path_terminal_segment = 4;
	Prepared.route_steps[4].side = 5;
	plan.first_pending_step = 3;
	plan.first_pending_path_terminal_segment = 2;
	/* The reactor is in room 2, the locked door leads to 3 and the
	 * normal exit is in 4. Require both approach and escape. */
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.narrow_wall = 0;
	fixture.narrow_clearance = 1;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.narrow_wall = 3;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.narrow_wall = -1;

	fixture.child[1][2] = 4;
	fixture.child[4][3] = 1;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.child[1][2] = fixture.child[4][3] = -1;
	view.side_has_exit_trigger = alternate_exit;
	assert(projected_exit_target(&view, &plan) == 4);
	view.side_has_exit_trigger = NULL;
	assert(projected_exit_target(&view, &plan) == 2);

	fixture.control_center_link[2] = 0;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.control_center_link[2] = 1;
	fixture.wall_opening[2] = 1;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.wall_opening[2] = 0;
	fixture.wall_open[2] = 1;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.wall_open[2] = 0;
	view.initial_control_center_destroyed = 1;
	assert(projected_exit_target(&view, &plan) == 4);
}

static int check_reactor_laser(void *user, int room, int reactor, int stance[3], int aim[3])
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	assert(reactor == 0 && room == 2);
	stance[0] = 300;
	aim[0] = 500;
	return fixture->object_segment == 5 && !fixture->reactor_shot_blocked;
}

static void test_exit_requires_reactor_firing_room(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	fixture.num_segments = 6;
	for (int i = 0; i < LEVEL_METADATA_MAX_SIDES; ++i) {
		fixture.child[5][i] = -1;
		fixture.wall[5][i] = -1;
	}
	fixture.object_segment = 5;
	level_metadata_scan_view view = make_view(&fixture);
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.control_center_link[2] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	Prepared.route_steps[4].seg = Prepared.route_steps[4].path_terminal_segment = 4;
	Prepared.route_steps[4].side = 5;
	plan.first_pending_step = 3;
	plan.first_pending_path_terminal_segment = 2;
	level_metadata_route_step *core = &Prepared.route_steps[3];
	core->seg = 5;
	core->activation_pos_valid = core->aim_pos_valid = 1;
	assert(projected_exit_target(&view, &plan) == 4);

	view.reactor_shot_in_room = check_reactor_laser;
	level_metadata_route_step selected;
	int index, room;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, &index, &room));
	assert(index == 3 && room == 2 && selected.seg == 5 && selected.key_carrier_objnum == 0);
	assert(selected.activation_pos[0] == 300 && selected.aim_pos[0] == 500);
	assert(!core->activation_pos[0] && !core->aim_pos[0]);

	fixture.reactor_shot_blocked = 1;
	assert(projected_exit_target(&view, &plan) == 4);
	fixture.reactor_shot_blocked = 0;
	core->aim_pos_valid = 0;
	assert(projected_exit_target(&view, &plan) == 4);
	core->aim_pos_valid = 1;
	plan.first_pending_path_terminal_segment = 1;
	assert(projected_exit_target(&view, &plan) == 4);
	plan.first_pending_path_terminal_segment = 2;
	view.side_has_exit_trigger = alternate_exit;
	assert(projected_exit_target(&view, &plan) == 4);
}

static void test_automatic_door_before_locked_exit(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	fixture.num_segments = 6;
	for (int i = 0; i < LEVEL_METADATA_MAX_SIDES; ++i) {
		fixture.child[5][i] = -1;
		fixture.wall[5][i] = -1;
	}
	fixture.object_segment = 5;
	level_metadata_scan_view view = make_view(&fixture);
	view.reactor_shot_in_room = check_reactor_laser;
	view.wall_trigger = wall_trigger;
	view.wall_flag_door_auto = 16;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_auto;
	fixture.wall_clip[2] = view.wall_clip_hidden;
	fixture.wall_trigger[2] = -1;
	fixture.control_center_link[3] = 1;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	plan.first_pending_step = 3;
	plan.first_pending_path_terminal_segment = 2;
	Prepared.route_steps[3].seg = 5;
	Prepared.route_steps[3].activation_pos_valid = Prepared.route_steps[3].aim_pos_valid = 1;
	Prepared.route_step_count = plan.route_step_count = 6;
	Prepared.route_steps[5] = Prepared.route_steps[4];
	Prepared.route_steps[5].wall_num = 3;
	level_metadata_route_step *door = &Prepared.route_steps[4];
	memset(door, 0, sizeof(*door));
	door->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	door->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	door->seg = door->path_terminal_segment = door->wall_num = 2;
	door->trigger_num = -1;

	/* Closed automatic door, then an exit unlocked by the reactor.
	 * Present the reachable shot first, without changing the plan. */
	level_metadata_route_step chosen;
	int index, room;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &chosen, &index, &room));
	assert(index == 3 && room == 2 && chosen.kind == LEVEL_METADATA_ROUTE_REACTOR);
	assert(chosen.activation_pos[0] == 300 && chosen.aim_pos[0] == 500);
	assert(!Prepared.route_steps[3].activation_pos[0] && !Prepared.route_steps[3].aim_pos[0]);

	fixture.reactor_shot_blocked = 1;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.reactor_shot_blocked = 0;
	fixture.child[0][0] = -1;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.child[0][0] = 1;
	fixture.wall_extra_flags[2] = 0;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.wall_extra_flags[2] = view.wall_flag_door_auto;
	fixture.wall_trigger[2] = 1;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.wall_trigger[2] = -1;
	fixture.wall_clip[2] = 0;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.wall_clip[2] = view.wall_clip_hidden;
	fixture.wall_key[2] = 1;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.wall_key[2] = view.wall_key_none;
	fixture.control_center_link[3] = 0;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.control_center_link[3] = 1;
	fixture.wall_open[3] = 1;
	view.initial_control_center_destroyed = 1;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.wall_open[2] = 1;
	assert(projected_exit_target(&view, &plan) == 3);
}

static int countdown_key_object(void *user, int number)
{
	/* The second object is the blue powerup in make_view. */
	return number ? 2 : object_type(user, number);
}

static int countdown_key_room(void *user, int number)
{
	return number ? 3 : object_segment(user, number);
}

static void test_countdown_before_escape_key(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	fixture.required_countdown_objects = 2;
	fixture.object_id = view.powerup_key_blue;
	view.object_type = countdown_key_object;
	view.object_segment = countdown_key_room;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.control_center_link[2] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	plan.first_pending_step = 3;
	plan.first_pending_path_terminal_segment = 2;
	Prepared.route_steps[5] = Prepared.route_steps[4];
	Prepared.route_steps[5].seg = Prepared.route_steps[5].path_terminal_segment = 4;
	Prepared.route_steps[5].side = 5;
	plan.route_step_count = Prepared.route_step_count = 6;
	level_metadata_route_step *key = &Prepared.route_steps[4];
	key->kind = LEVEL_METADATA_ROUTE_KEY;
	key->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
	key->key_index = 0;
	key->key_carrier_objnum = -1;
	assert(projected_exit_target(&view, &plan) == 2);
	fixture.child[1][2] = 3;
	fixture.child[3][3] = 1;
	assert(projected_exit_target(&view, &plan) == 3);
	fixture.child[1][2] = fixture.child[3][3] = -1;
	fixture.wall_open[2] = 1;
	assert(projected_exit_target(&view, &plan) == 3);
}

static void test_exit_projection_uses_certified_reactor_for_closed_exit(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary plan;
	level_metadata_route_step selected;
	int selected_index;
	int selected_segment;

	initialize_fixture(&fixture);
	initialize_plan(&plan);
	view = make_view(&fixture);
	fixture.wall_open[0] = 1;
	fixture.wall[3][0] = 3;
	fixture.control_center_link[3] = 1;
	fixture.object_type = view.obj_type_control_center;
	fixture.object_segment = 2;
	Prepared.route_steps[4].side = 0;
	plan.first_pending_step = 3;
	plan.first_pending_path_terminal_segment = 2;

	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 2 && selected.kind == LEVEL_METADATA_ROUTE_TRIGGER);

	fixture.wall_open[1] = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 3 && selected.kind == LEVEL_METADATA_ROUTE_REACTOR && selected_segment == 2);

	fixture.wall_open[3] = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 4 && selected.kind == LEVEL_METADATA_ROUTE_EXIT);

	fixture.wall_open[3] = 0;
	view.initial_control_center_destroyed = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 4 && selected.kind == LEVEL_METADATA_ROUTE_EXIT);
}

static int robot_removal_countdown_seconds(void *user, int object)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	return object == 0 ? fixture->removal_seconds : 0;
}

static void test_partial_exit_checks_carrier_countdown(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	level_metadata_route_step selected;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.visit_level_objectives = visit_countdown_objects;
	view.robot_removal_countdown_seconds = robot_removal_countdown_seconds;
	fixture.object_type = view.obj_type_robot;
	Prepared.route_status = LEVEL_METADATA_ROUTE_PARTIAL;
	Prepared.route_step_count = 2;
	level_metadata_route_step *key = &Prepared.route_steps[1];
	key->kind = LEVEL_METADATA_ROUTE_KEY;
	key->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER;
	key->key_index = 0;
	key->key_carrier_objnum = 0;

	fixture.required_countdown_objects = 1;
	assert(!guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	Prepared.route_status = LEVEL_METADATA_ROUTE_OK;
	Prepared.route_steps[2] = Prepared.route_steps[4];
	Prepared.route_step_count = 3;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	assert(selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER);
	Prepared.route_status = LEVEL_METADATA_ROUTE_PARTIAL;
	Prepared.route_step_count = 2;
	fixture.required_countdown_objects = 2;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	fixture.removal_seconds = 30;
	assert(!guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	fixture.removal_seconds = 0;
	fixture.required_countdown_objects = 0;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 2;
	assert(guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
	assert(selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY && selected.seg == 2);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(!guidebot_route_select_exit_step_current_state(&view, &Prepared, &plan, &selected, NULL, NULL));
}

static void test_exit_projection_prefers_required_boss_to_unconfirmed_escape(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	level_metadata_route_step selected;
	int selected_index;
	int selected_segment;

	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.object_is_boss = object_is_boss;
	view.visit_level_objectives = visit_countdown_objects;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 2;
	fixture.required_countdown_objects = 2;
	fixture.wall_open[0] = 1;
	fixture.wall[3][0] = 3;
	fixture.control_center_link[3] = 1;
	Prepared.route_steps[4].side = 0;
	Prepared.route_steps[3] = Prepared.route_steps[2];
	Prepared.route_steps[2].kind = LEVEL_METADATA_ROUTE_BOSS;
	Prepared.route_steps[2].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS;
	Prepared.route_steps[2].key_carrier_objnum = 0;
	Prepared.route_steps[2].seg = 2;
	Prepared.route_steps[2].path_terminal_segment = 2;
	plan.first_pending_step = 2;
	plan.first_pending_path_terminal_segment = 2;

	Prepared.route_steps[3].switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 3 && selected.kind == LEVEL_METADATA_ROUTE_TRIGGER);

	Prepared.route_steps[3].switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	fixture.position_sensitive_wall = 1;
	fixture.shootable_segment[1] = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 3 && selected.switch_shot_quality != LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE);

	fixture.shootable_segment[1] = 0;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 2 && selected.kind == LEVEL_METADATA_ROUTE_BOSS && selected_segment == 2);

	fixture.required_countdown_objects = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 3 && selected.kind == LEVEL_METADATA_ROUTE_TRIGGER);

	fixture.wall_open[1] = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 2 && selected.kind == LEVEL_METADATA_ROUTE_BOSS);

	fixture.required_countdown_objects = 0;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 4 && selected.kind == LEVEL_METADATA_ROUTE_EXIT);
}

static void visit_gate_robot_opening(void *user, void (*visit)(void *, int, int, int), void *context)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	if (fixture->gate_robot_bound)
		visit(context, 0, 1, 9);
}

static void visit_robot_unlock(void *user, void (*visit)(void *, int, int, int), void *context)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	if (fixture->gate_robot_bound)
		visit(context, 0, 1, 10);
}

static void test_conditional_lane_requires_live_owner_and_matching_lock(void)
{
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.obj_type_robot = 4;
	view.visit_object_removal_openings = visit_robot_unlock;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 2;
	fixture.gate_robot_bound = 1;
	fixture.wall_type[1] = view.wall_type_door;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;

	level_metadata_route_step step = { 0 };
	step.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_CHECK_ROBOT_FIRING_LANE;
	step.seg = 2;
	step.trigger_num = -1;
	step.path_terminal_segment = 1;
	step.opened_link_count = 1;
	step.opened_link_wall[0] = 1;
	assert(level_metadata_route_step_required_by_world_state(&view, &step));
	assert(guidebot_route_gate_robot_available(&view, &step));
	fixture.object_segment = 1;
	assert(!level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.object_segment = 2;
	fixture.object_type = view.obj_type_powerup;
	assert(!guidebot_route_gate_robot_available(&view, &step));
	fixture.object_type = view.obj_type_robot;
	fixture.gate_robot_bound = 0;
	assert(!guidebot_route_gate_robot_available(&view, &step));
	fixture.gate_robot_bound = 1;
	fixture.wall_extra_flags[1] = 0;
	assert(!level_metadata_route_step_required_by_world_state(&view, &step));
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	step.opened_link_wall[0] = 0;
	assert(!guidebot_route_gate_robot_available(&view, &step));
}

static void test_exit_projection_checks_live_robot_gate(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	level_metadata_route_step selected;
	int selected_index;
	int selected_segment;

	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.wall_type_closed = 5;
	view.visit_object_removal_openings = visit_gate_robot_opening;
	fixture.wall_open[0] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.gate_robot_bound = 1;
	fixture.object_segment = 2;
	Prepared.route_steps[2].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT;
	Prepared.route_steps[2].trigger_num = -1;
	Prepared.route_steps[2].trigger_type = -1;
	Prepared.route_steps[2].wall_num = -1;
	Prepared.route_steps[2].key_carrier_objnum = 0;
	Prepared.route_steps[3] = Prepared.route_steps[4];
	Prepared.route_step_count = 4;

	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected_index == 2 && selected_segment == 2);
	assert(selected.activation_pos_valid && selected.activation_pos[0] == 20);
	fixture.gate_robot_bound = 0;
	assert(!guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	fixture.wall_open[1] = 1;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_EXIT && selected_index == 3);

	Prepared.route_steps[2].kind = LEVEL_METADATA_ROUTE_BOSS;
	Prepared.route_steps[2].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS;
	Prepared.route_steps[2].seg = 2;
	Prepared.route_steps[2].path_terminal_segment = 2;
	plan.first_pending_step = 2;
	plan.first_pending_path_terminal_segment = 2;
	view.object_is_boss = object_is_boss;
	view.visit_level_objectives = visit_countdown_objects;
	fixture.object_type = view.obj_type_robot;
	fixture.gate_robot_bound = 1;
	fixture.required_countdown_objects = 1;
	fixture.wall_open[1] = 0;
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_BOSS && selected_index == 2 && selected_segment == 2);
	fixture.required_countdown_objects = 0;
	assert(!level_metadata_route_step_required_by_world_state(&view, &Prepared.route_steps[2]));
	assert(guidebot_route_select_exit_step_current_state(
	    &view, &Prepared, &plan, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_EXIT && selected_index == 3);
}

static void visit_timed_gate(void *user, void (*visit)(void *, int, int, int, const int *, int), void *context)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	const int owner = 0;
	if (!fixture->wall_open[1])
		visit(context, 0, 0, 1, &owner, fixture->gate_robot_bound);
}

static int delayed_child(void *user, int root, int *pending)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	if (root != 0)
		return -1;
	if (pending)
		*pending = fixture->wall_opening[1] || fixture->wall_open[1];
	return 1;
}

static void test_shot_hands_off_to_child_clock(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.timed_contact_opening_child = delayed_child;
	level_metadata_route_step *shot = &Prepared.route_steps[1];
	level_metadata_route_step *wait = &Prepared.route_steps[2];
	shot->opened_link_count = 0;
	wait->trigger_num = shot->trigger_num;
	wait->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING;
	wait->opened_link_seg[0] = 1;
	wait->opened_link_side[0] = 0;
	assert(level_metadata_route_step_required_by_world_state(&view, shot));
	assert(!level_metadata_route_step_required_by_world_state(&view, wait));
	fixture.wall_opening[1] = 1;
	assert(!level_metadata_route_step_required_by_world_state(&view, shot));
	assert(level_metadata_route_step_required_by_world_state(&view, wait));
	fixture.wall_open[1] = 1;
	fixture.wall_opening[1] = 0;
	assert(!level_metadata_route_step_required_by_world_state(&view, shot));
	assert(!level_metadata_route_step_required_by_world_state(&view, wait));
}

static void test_timed_shot_after_paid_key(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	level_metadata_route_step selected;
	int index;
	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.timed_contact_opening_child = delayed_child;
	level_metadata_route_step *step = Prepared.route_steps;
	step[3] = step[1];
	step[3].seg = step[3].path_terminal_segment = 2;
	step[3].wall_num = 2;
	step[3].opened_link_count = 0;
	fixture.wall_trigger[2] = 0;
	step[4] = step[3];
	step[4].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING;
	step[4].opened_link_count = 1;
	step[4].opened_link_seg[0] = 1;
	step[4].opened_link_side[0] = 0;
	step[1].kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	step[1].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	fixture.wall_clip[0] = view.wall_clip_hidden;
	step[2].kind = LEVEL_METADATA_ROUTE_KEY;
	step[2].key_index = 0;
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(!guidebot_route_find_progress_past_hidden_door(&view, &Prepared, 1, 1, &Workspace, &selected, &index, NULL));
	fixture.child[0][2] = 2;
	fixture.child[2][3] = 0;
	assert(guidebot_route_find_progress_past_hidden_door(&view, &Prepared, 1, 1, &Workspace, &selected, &index, NULL));
	assert(index == 3 && selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	fixture.wall_opening[1] = 1;
	assert(guidebot_route_find_progress_past_hidden_door(&view, &Prepared, 1, 1, &Workspace, &selected, &index, NULL));
	assert(index == 4 && selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING);
	fixture.wall_open[1] = 1;
	assert(!guidebot_route_find_progress_past_hidden_door(&view, &Prepared, 1, 1, &Workspace, &selected, &index, NULL));
}

static void test_timed_gate_waits_before_approaching_reactor(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary compiled_plan, live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_route_step selected;
	int selected_index;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.wall_type_closed = 5;
	view.visit_counted_gate_openings = visit_timed_gate;
	fixture.wall_open[0] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.gate_robot_bound = 1;
	fixture.object_segment = 1;
	Prepared.route_steps[1].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT;
	Prepared.route_steps[1].key_carrier_objnum = 0;
	Prepared.route_steps[2].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING;
	Prepared.route_steps[3].key_carrier_objnum = -1;
	assert(certify(&view, &compiled_plan, &live_plan, &certificate, &summary) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(live_plan.first_pending_step == 1);
	assert(!level_metadata_route_step_required_by_world_state(&view, &Prepared.route_steps[2]));

	fixture.gate_robot_bound = 0;
	assert(certify(&view, &compiled_plan, &live_plan, &certificate, &summary) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(live_plan.first_pending_step == 2 && certificate.source_wall == 1);

	fixture.wall_opening[1] = 1;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(guidebot_route_select_exit_step_current_state(&view, &Live, &live_plan, &selected, &selected_index, NULL));
	assert(selected_index == 2 && selected.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_WAIT_FOR_GATE_OPENING);
	assert(selected.seg == 1);

	fixture.wall_open[1] = 1;
	fixture.wall_opening[1] = 0;
	assert(certify(&view, &compiled_plan, &live_plan, &certificate, &summary) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(live_plan.first_pending_step == 3 && live_plan.first_pending_path_terminal_segment == 2);
}

static void test_hidden_door_alternative_requires_live_access(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	level_metadata_route_step selected;
	int selected_index, selected_segment;

	initialize_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	level_metadata_route_step *hidden = &Prepared.route_steps[1];
	hidden->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	hidden->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	hidden->seg = 0;
	hidden->wall_num = 0;
	fixture.wall_clip[0] = view.wall_clip_hidden;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 2;
	Prepared.route_steps[2].kind = LEVEL_METADATA_ROUTE_KEY;
	Prepared.route_steps[2].key_index = 0;
	Prepared.route_steps[2].key_carrier_objnum = 0;

	assert(!guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	fixture.child[0][2] = 2;
	fixture.child[2][3] = 0;
	assert(guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_KEY && selected_index == 2 && selected_segment == 2);
	assert(selected.path_segment_count == 2);
	assert(!guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 1, &Workspace, &selected, &selected_index, &selected_segment));

	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	view.visit_level_objectives = visit_countdown_objects;
	fixture.required_countdown_objects = 1;
	fixture.object_type = view.obj_type_control_center;
	Prepared.route_steps[4].side = 0;
	Prepared.route_steps[4].wall_num = 3;
	assert(!guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	fixture.control_center_link[3] = 1;
	assert(guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_REACTOR && selected_index == 3 && selected_segment == 2);
	assert(guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 1, &Workspace, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_REACTOR && selected_index == 3 && selected_segment == 2);
	fixture.child[0][2] = -1;
	assert(!guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 1, &Workspace, &selected, &selected_index, &selected_segment));
	fixture.child[0][2] = 2;
	Prepared.route_steps[5] = Prepared.route_steps[4];
	Prepared.route_steps[4].kind = LEVEL_METADATA_ROUTE_TRIGGER;
	Prepared.route_steps[4].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER;
	Prepared.route_steps[4].trigger_num = 1;
	Prepared.route_step_count = 6;
	assert(!guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	Prepared.route_steps[4] = Prepared.route_steps[5];
	Prepared.route_step_count = 5;

	view.initial_control_center_destroyed = 1;
	assert(!guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	fixture.wall_opening[3] = 1;
	assert(guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_EXIT && selected_index == 4 && selected_segment == 3);

	fixture.control_center_link[3] = 0;
	fixture.wall_opening[3] = 0;
	fixture.wall_open[3] = 1;
	assert(guidebot_route_find_progress_past_hidden_door(
	    &view, &Prepared, 1, 0, &Workspace, &selected, &selected_index, &selected_segment));
	assert(selected.kind == LEVEL_METADATA_ROUTE_EXIT && selected_index == 4 && selected_segment == 3);
}

static void test_deferred_countdown_frontier_stops_before_closed_link(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	fixture.wall_open[0] = 1;
	fixture.control_center_link[1] = 1;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	fixture.wall_open[2] = 1;

	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 1);
	assert(
	    guidebot_route_best_deferred_countdown_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 1);
	view.initial_control_center_destroyed = 1;
	fixture.wall_opening[1] = 1;
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 3);
	fixture.wall_opening[1] = 0;
	fixture.wall_open[1] = 1;
	assert(guidebot_route_gate_player_accessible(&view, 1, 0));
	fixture.wall_open[1] = 0;
	assert(!guidebot_route_gate_player_accessible(&view, 1, 0));
	assert(guidebot_route_best_physical_frontier(&view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 1);
}

static void test_reverse_countdown_link_preserves_ordinary_door_access(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	fixture.wall[1][1] = 3;
	fixture.control_center_link[3] = 1;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	assert(!guidebot_route_side_passable_current(&view, 1, 1));
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	fixture.wall_extra_flags[0] = 0;
	fixture.wall_key[0] = view.wall_key_blue;
	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	view.initial_control_center_destroyed = 1;
	fixture.wall_opening[3] = 1;
	assert(guidebot_route_side_passable_current(&view, 1, 1));
	fixture.wall_opening[3] = 0;
	assert(!guidebot_route_side_passable_current(&view, 1, 1));
	assert(guidebot_route_side_progress_reachable_current(&view, 0, 0));
}

static int side_is_narrow_portal(void *user, int segment, int side)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	return fixture->wall[segment][side] == fixture->narrow_wall;
}

static void test_physical_frontier_can_plan_toward_triggered_link(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 3);
	fixture.wall_open[0] = 1;
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 3);
}

static void test_physical_frontier_matches_engine_across_narrow_portal(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;

	initialize_fixture(&fixture);
	view = make_view(&fixture);
	fixture.narrow_wall = 0;
	fixture.narrow_clearance = view.navigator_radius - 1;

	assert(!guidebot_route_side_progress_reachable_current(&view, 0, 0));
	assert(guidebot_route_side_passable_current(&view, 0, 0));
	assert(
	    guidebot_route_best_physical_frontier(
	        &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 3);
	/* A bad center estimate can remain usable, but an explicit portal
	 * constraint must also stop the live frontier from selecting that edge */
	view.side_is_narrow_portal = side_is_narrow_portal;
	assert(!guidebot_route_side_passable_current(&view, 0, 0));
	assert(guidebot_route_best_physical_frontier(
	           &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) != 3);
}

static void test_unreachable_switch_uses_physical_frontier(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.shootable_segment[1] = 1;
	Prepared.route_steps[1].seg = 1;
	Prepared.route_steps[1].path_terminal_segment = 1;
	Prepared.route_steps[3].kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	Prepared.route_steps[3].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	Prepared.route_steps[3].wall_num = 2;
	Prepared.route_steps[3].seg = 0;
	Prepared.route_steps[3].path_terminal_segment = 0;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 0);
	assert(summary.approximate_firing_position);
	assert(Live.route_steps[1].seg == 0);
	assert(live_plan.first_pending_path_terminal_segment == 0);
}

static void test_switch_frontier_prefers_square_nearby_approach(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.wall_open[0] = 1;
	fixture.wall_open[2] = 1;
	fixture.incidence_cosine[0] = LEVEL_METADATA_SHOT_COSINE_ONE;
	fixture.incidence_cosine[1] = 1000;
	Prepared.route_steps[1].opened_link_count = 0;
	Prepared.route_steps[1].seg = 3;
	Prepared.route_steps[1].path_terminal_segment = 3;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(summary.selected_step == 1);
	assert(summary.selected_segment == 0);
	assert(summary.approximate_firing_position);
}

static void test_reclosed_hidden_door_behind_start_does_not_regress_route(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary prepared_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_fixture(&fixture);
	initialize_plan(&prepared_plan);
	view = make_view(&fixture);
	view.start_segment = 2;
	Prepared.route_steps[1].kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	Prepared.route_steps[1].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	Prepared.route_steps[1].wall_num = 1;
	Prepared.route_steps[1].seg = 1;
	Prepared.route_steps[1].path_terminal_segment = 1;
	Prepared.route_steps[2].wall_num = 2;
	Prepared.route_steps[2].opened_link_wall[0] = 2;
	Prepared.route_steps[2].seg = 2;
	Prepared.route_steps[2].path_terminal_segment = 2;

	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_step == 2);
	assert(summary.selected_segment == 2);
	assert(certificate.source_trigger == 1);
}

typedef struct certifier_benchmark_result {
	unsigned int slices;
	unsigned int evaluated_edges;
	unsigned int evaluated_firing_positions;
	unsigned int wall_shootable_calls;
	unsigned int segment_child_calls;
	unsigned int segment_center_calls;
	unsigned int max_callbacks_per_slice;
	double wall_us;
} certifier_benchmark_result;

static double benchmark_wall_us(void)
{
#ifdef _WIN32
	LARGE_INTEGER now;
	LARGE_INTEGER frequency;

	assert(QueryPerformanceFrequency(&frequency));
	assert(QueryPerformanceCounter(&now));
	return (double) now.QuadPart * 1000000.0 / (double) frequency.QuadPart;
#else
	struct timespec now;

	timespec_get(&now, TIME_UTC);
	return (double) now.tv_sec * 1000000.0 +
	       (double) now.tv_nsec / 1000.0;
#endif
}

static void initialize_benchmark_fixture(certifier_fixture *fixture)
{
	int segment;
	int side;

	initialize_fixture(fixture);
	fixture->num_segments = BENCHMARK_SEGMENTS;
	fixture->detailed_geometry = 1;
	for (segment = 0; segment < BENCHMARK_SEGMENTS; ++segment) {
		fixture->center_x[segment] = segment * 100;
		fixture->incidence_cosine[segment] =
		    LEVEL_METADATA_SHOT_COSINE_ONE;
		fixture->explored[segment] = segment < BENCHMARK_SEGMENTS / 2;
		for (side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			fixture->child[segment][side] = -1;
			fixture->wall[segment][side] = -1;
		}
		if (segment + 1 < BENCHMARK_SEGMENTS)
			fixture->child[segment][0] = segment + 1;
		if (segment > 0)
			fixture->child[segment][1] = segment - 1;
	}
}

static void test_nearby_frontier_stops_reverse_search(void)
{
	certifier_fixture fixture;
	initialize_benchmark_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.wall[1][0] = fixture.wall[2][1] = 1;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.hard_blocked[1] = 1;

	/* A nearby goal in a long corridor only needs the first few
	 * rooms. Keep the downhill edge to the closed door visible. */
	assert(guidebot_route_best_physical_frontier(
	           &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 1);
	assert(guidebot_route_frontier_has_player_openable_door(&view, 1, 3, &Workspace));
	assert(fixture.segment_child_calls < 100);

	fixture.segment_child_calls = 0;
	fixture.wall_open[1] = 1;
	assert(guidebot_route_best_deferred_countdown_frontier(
	           &view, 0, 3, 200, -1, -1, -1, -1, &Workspace) == 3);
	assert(fixture.segment_child_calls < 100);

	fixture.segment_child_calls = 0;
	assert(guidebot_route_best_physical_frontier(
	           &view, 0, 0, 200, -1, -1, -1, -1, &Workspace) == 0);
	assert(!fixture.segment_child_calls);
}

static void test_remote_door_progress_uses_one_search(void)
{
	certifier_fixture fixture;
	route_planner_plan_summary plan;
	initialize_benchmark_fixture(&fixture);
	initialize_plan(&plan);
	level_metadata_scan_view view = make_view(&fixture);
	view.start_segment = 2;
	/* The remote shot in room 0 opens the door between rooms 1 and 2.
	 * Block both faces even while the passage still looks flyable. */
	fixture.wall[1][0] = fixture.wall[2][1] = 1;
	fixture.wall_open[1] = 1;
	level_metadata_route_step *door = &Prepared.route_steps[1];
	door->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	door->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	door->wall_num = 1;
	door->side = -1;
	level_metadata_route_step *key = &Prepared.route_steps[2];
	Prepared.route_steps[3] = *key;
	key->kind = LEVEL_METADATA_ROUTE_KEY;
	key->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
	key->key_index = 0;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = BENCHMARK_SEGMENTS - 1;

	level_metadata_route_step selected = *door;
	assert(guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected) == 1);
	assert(selected.kind == LEVEL_METADATA_ROUTE_KEY && selected.path_terminal_segment == fixture.object_segment);
	assert(selected.path_segment_count == BENCHMARK_SEGMENTS - view.start_segment);
	const unsigned int calls = fixture.segment_child_calls;
	assert(!Workspace.job_active);

	/* Invalid input must not reuse the previous search. A key that moved
	 * back across the door must not be reachable through its reverse face. */
	selected = *door;
	view.start_segment = -1;
	assert(!guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected));
	view.start_segment = 2;
	fixture.object_segment = 1;
	assert(!guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected));
	assert(selected.kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR);

	/* A route around the door keeps the shot first, even with a nearer key. */
	fixture.object_segment = view.start_segment;
	fixture.child[2][2] = 0;
	fixture.child[0][2] = 2;
	fixture.segment_child_calls = 0;
	assert(!guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected));
	assert(fixture.segment_child_calls < 3 * LEVEL_METADATA_MAX_SIDES);
	fixture.child[2][2] = fixture.child[0][2] = -1;
	assert(guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected) == 1);
	assert(selected.path_segment_count == 1);

	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	level_metadata_route_step *shot = &Prepared.route_steps[3];
	shot->wall_num = 2;
	shot->seg = 2;
	shot->path_terminal_segment = 3;
	shot->opened_link_wall[0] = 3;
	fixture.wall[3][0] = 3;
	selected = *door;
	assert(guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected) == 2);
	assert(selected.kind == LEVEL_METADATA_ROUTE_TRIGGER && selected.path_terminal_segment == 3);
	assert(selected.path_segment_count == 2);

	/* Once that switch has opened its linked wall, the next key wins. */
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 3;
	fixture.wall_type[3] = view.wall_type_open;
	Prepared.route_steps[4] = *key;
	Prepared.route_steps[4].key_index = 1;
	fixture.object_id = view.powerup_key_red;
	fixture.object_segment = 4;
	selected = *door;
	assert(guidebot_route_progress_beyond_remote_door(&view, &Prepared, 1, &Workspace, &selected) == 3);
	assert(selected.kind == LEVEL_METADATA_ROUTE_KEY && selected.path_terminal_segment == 4);
	assert(selected.path_segment_count == 3);

	/* One child read per side and two extra reads per new portal to
	 * confirm the forward and reverse links. */
	printf("Remote door search used %u child lookups for %d segments\n", calls, BENCHMARK_SEGMENTS);
	fflush(stdout);
	assert(calls <= BENCHMARK_SEGMENTS * (LEVEL_METADATA_MAX_SIDES + 2));
}

static void initialize_benchmark_plan(
    route_planner_plan_summary *plan, int shoot_switch)
{
	initialize_plan(plan);
	Prepared.route_step_count = 2;
	Prepared.route_steps[1].seg = BENCHMARK_SEGMENTS - 1;
	Prepared.route_steps[1].path_terminal_segment = BENCHMARK_SEGMENTS - 1;
	Prepared.route_steps[1].path_segment_count = BENCHMARK_SEGMENTS;
	Prepared.route_steps[1].activation_pos[0] =
	    (BENCHMARK_SEGMENTS - 1) * 100;
	Prepared.route_steps[1].aim_pos[0] = BENCHMARK_SEGMENTS * 100;
	Prepared.route_steps[1].opened_link_count = 0;
	if (!shoot_switch) {
		Prepared.route_steps[1].kind = LEVEL_METADATA_ROUTE_REACTOR;
		Prepared.route_steps[1].activation_kind =
		    LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR;
		Prepared.route_steps[1].wall_num = -1;
		Prepared.route_steps[1].trigger_num = -1;
	}
	plan->route_step_count = Prepared.route_step_count;
	plan->first_pending_path_segment_count = BENCHMARK_SEGMENTS;
	plan->first_pending_path_terminal_segment = BENCHMARK_SEGMENTS - 1;
}

static void test_compiled_selector_stops_at_reachable_key(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan, live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;

	initialize_benchmark_fixture(&fixture);
	initialize_benchmark_plan(&compiled_plan, 0);
	view = make_view(&fixture);
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_gold;
	fixture.object_segment = 1;
	Prepared.route_steps[1].kind = LEVEL_METADATA_ROUTE_KEY;
	Prepared.route_steps[1].activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
	Prepared.route_steps[1].key_index = 2;

	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_path_terminal_segment == 1);
	assert(Prepared.route_steps[1].seg == BENCHMARK_SEGMENTS - 1);
	assert(summary.visited_segments == 1 && summary.evaluated_edges == 1);

	/* The companion needs help with a reclosed keyed door. Once the
	 * player can reach the key, the rest of the mine is irrelevant */
	fixture.wall[0][0] = fixture.wall[1][1] = 0;
	fixture.wall_key[0] = view.wall_key_blue;
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	fixture.segment_child_calls = 0;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_path_terminal_segment == 1);
	assert(summary.evaluated_edges == LEVEL_METADATA_MAX_SIDES);
	assert(fixture.segment_child_calls < 3 * LEVEL_METADATA_MAX_SIDES);

	fixture.wall_open[0] = 1;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_path_terminal_segment == 1);
	assert(summary.evaluated_edges == 1);

	fixture.object_segment = view.start_segment;
	assert(select_compiled(&view, &compiled_plan, &live_plan, &certificate, &summary));
	assert(live_plan.first_pending_path_terminal_segment == view.start_segment);
	assert(!summary.visited_segments && !summary.evaluated_edges);
}

static certifier_benchmark_result run_certifier_benchmark_once(
    int shoot_switch, int detailed_success, int blocked_frontier,
    unsigned int work_limit)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_scan_view view;
	route_planner_plan_summary live_plan;
	route_planner_plan_summary prepared_plan;
	certifier_benchmark_result metrics;
	double started;
	int result;

	memset(&metrics, 0, sizeof(metrics));
	initialize_benchmark_fixture(&fixture);
	initialize_benchmark_plan(&prepared_plan, shoot_switch);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.detailed_shootable_segment =
	    detailed_success ? BENCHMARK_SEGMENTS - 1 : -1;
	if (blocked_frontier) {
		const int segment = BENCHMARK_SEGMENTS / 2 - 1;
		fixture.wall[segment][0] = 0;
		fixture.wall[segment + 1][1] = 0;
	}
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = work_limit;
	guidebot_route_certifier_reset_job(&Workspace);
	started = benchmark_wall_us();
	do {
		const unsigned int callbacks_before =
		    fixture.segment_child_calls + fixture.segment_center_calls +
		    (unsigned int) fixture.wall_shootable_calls;
		unsigned int callbacks;

		result = guidebot_route_certify_current_state_budgeted(
		    &view, &Prepared, &prepared_plan, &Workspace, &Live, &live_plan,
		    &certificate, &summary, work_limit ? &budget : NULL);
		metrics.slices++;
		callbacks = fixture.segment_child_calls +
		            fixture.segment_center_calls +
		            (unsigned int) fixture.wall_shootable_calls -
		            callbacks_before;
		if (callbacks > metrics.max_callbacks_per_slice)
			metrics.max_callbacks_per_slice = callbacks;
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING &&
	         metrics.slices < 10000);
	metrics.wall_us = benchmark_wall_us() - started;
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	metrics.evaluated_edges = summary.evaluated_edges;
	metrics.evaluated_firing_positions =
	    summary.evaluated_firing_positions;
	metrics.wall_shootable_calls = fixture.wall_shootable_calls;
	metrics.segment_child_calls = fixture.segment_child_calls;
	metrics.segment_center_calls = fixture.segment_center_calls;
	return metrics;
}

static certifier_benchmark_result run_certifier_benchmark(
    int shoot_switch, int detailed_success, int blocked_frontier,
    unsigned int work_limit)
{
	certifier_benchmark_result metrics;
	double total_us = 0.0;
	int iteration;

	for (iteration = 0; iteration < 100; ++iteration) {
		metrics = run_certifier_benchmark_once(
		    shoot_switch, detailed_success, blocked_frontier, work_limit);
		total_us += metrics.wall_us;
	}
	metrics.wall_us = total_us / 100.0;
	return metrics;
}

static certifier_benchmark_result run_cached_certifier_benchmark_once(void)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	level_metadata_scan_view view;
	route_planner_plan_summary live_plan;
	route_planner_plan_summary prepared_plan;
	certifier_benchmark_result metrics;
	double started;
	int result;

	memset(&metrics, 0, sizeof(metrics));
	initialize_benchmark_fixture(&fixture);
	initialize_benchmark_plan(&prepared_plan, 1);
	view = make_view(&fixture);
	view.start_segment = 0;
	fixture.position_sensitive_wall = 0;
	fixture.detailed_shootable_segment = BENCHMARK_SEGMENTS - 1;
	assert(certify(
	    &view, &prepared_plan, &live_plan, &certificate, &summary));
	fixture.wall_shootable_calls = 0;
	fixture.segment_child_calls = 0;
	fixture.segment_center_calls = 0;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = 512;
	started = benchmark_wall_us();
	do {
		const unsigned int callbacks_before =
		    fixture.segment_child_calls + fixture.segment_center_calls +
		    (unsigned int) fixture.wall_shootable_calls;
		unsigned int callbacks;

		result = guidebot_route_certify_current_state_budgeted(
		    &view, &Prepared, &prepared_plan, &Workspace, &Live, &live_plan,
		    &certificate, &summary, &budget);
		metrics.slices++;
		callbacks = fixture.segment_child_calls +
		            fixture.segment_center_calls +
		            (unsigned int) fixture.wall_shootable_calls -
		            callbacks_before;
		if (callbacks > metrics.max_callbacks_per_slice)
			metrics.max_callbacks_per_slice = callbacks;
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	metrics.wall_us = benchmark_wall_us() - started;
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(summary.firing_cache_hit);
	metrics.evaluated_edges = summary.evaluated_edges;
	metrics.evaluated_firing_positions =
	    summary.evaluated_firing_positions;
	metrics.wall_shootable_calls = fixture.wall_shootable_calls;
	metrics.segment_child_calls = fixture.segment_child_calls;
	metrics.segment_center_calls = fixture.segment_center_calls;
	return metrics;
}

static certifier_benchmark_result run_cached_certifier_benchmark(void)
{
	certifier_benchmark_result metrics;
	double total_us = 0.0;
	int iteration;

	for (iteration = 0; iteration < 100; ++iteration) {
		metrics = run_cached_certifier_benchmark_once();
		total_us += metrics.wall_us;
	}
	metrics.wall_us = total_us / 100.0;
	return metrics;
}

static certifier_benchmark_result run_unexplored_benchmark_once(
    unsigned int work_limit)
{
	certifier_fixture fixture;
	guidebot_route_certifier_budget budget;
	certifier_benchmark_result metrics;
	level_metadata_scan_view view;
	level_metadata_unexplored_route route;
	double started;
	int result;

	memset(&metrics, 0, sizeof(metrics));
	initialize_benchmark_fixture(&fixture);
	view = make_view(&fixture);
	view.start_segment = 0;
	memset(&budget, 0, sizeof(budget));
	budget.work_limit = work_limit;
	memset(&route, 0, sizeof(route));
	route.target_seg = -1;
	route.waypoint_seg = -1;
	guidebot_route_certifier_reset_job(&Workspace);
	started = benchmark_wall_us();
	do {
		const unsigned int callbacks_before = fixture.segment_child_calls;
		const unsigned int centers_before = fixture.segment_center_calls;
		unsigned int callbacks;

		result = guidebot_route_find_unexplored_budgeted(
		    &view, &Workspace, &route, &budget);
		metrics.slices++;
		callbacks = fixture.segment_child_calls - callbacks_before +
		            fixture.segment_center_calls - centers_before;
		if (callbacks > metrics.max_callbacks_per_slice)
			metrics.max_callbacks_per_slice = callbacks;
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING &&
	         metrics.slices < 10000);
	metrics.wall_us = benchmark_wall_us() - started;
	assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.component_size == BENCHMARK_SEGMENTS / 2);
	metrics.segment_child_calls = fixture.segment_child_calls;
	metrics.segment_center_calls = fixture.segment_center_calls;
	return metrics;
}

static certifier_benchmark_result run_unexplored_benchmark(
    unsigned int work_limit)
{
	certifier_benchmark_result metrics;
	double total_us = 0.0;
	int iteration;

	for (iteration = 0; iteration < 100; ++iteration) {
		metrics = run_unexplored_benchmark_once(work_limit);
		total_us += metrics.wall_us;
	}
	metrics.wall_us = total_us / 100.0;
	return metrics;
}

static certifier_benchmark_result run_compiled_selector_benchmark(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	certifier_benchmark_result metrics;
	double started;
	int iteration;
	int step;

	initialize_fixture(&fixture);
	initialize_plan(&compiled_plan);
	view = make_view(&fixture);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_GOLD;
	Prepared.route_step_count = LEVEL_METADATA_MAX_ROUTE_STEPS;
	compiled_plan.route_step_count = Prepared.route_step_count;
	for (step = 1; step + 1 < Prepared.route_step_count; ++step) {
		Prepared.route_steps[step].kind = LEVEL_METADATA_ROUTE_KEY;
		Prepared.route_steps[step].activation_kind =
		    LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY;
		Prepared.route_steps[step].key_index = 2;
		Prepared.route_steps[step].seg = 1;
		Prepared.route_steps[step].path_terminal_segment = 1;
	}
	Prepared.route_steps[Prepared.route_step_count - 1].kind =
	    LEVEL_METADATA_ROUTE_EXIT;
	Prepared.route_steps[Prepared.route_step_count - 1].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_EXIT;
	Prepared.route_steps[Prepared.route_step_count - 1].seg = 4;
	Prepared.route_steps[Prepared.route_step_count - 1]
	    .path_terminal_segment = 4;
	memset(&metrics, 0, sizeof(metrics));
	for (iteration = 0; iteration < 100; ++iteration)
		assert(select_compiled(
		    &view, &compiled_plan, &live_plan, &certificate, &summary));
	fixture.segment_child_calls = 0;
	fixture.segment_center_calls = 0;
	fixture.wall_shootable_calls = 0;
	started = benchmark_wall_us();
	for (iteration = 0; iteration < 10000; ++iteration)
		assert(select_compiled(
		    &view, &compiled_plan, &live_plan, &certificate, &summary));
	metrics.wall_us = (benchmark_wall_us() - started) / 10000.0;
	metrics.evaluated_edges = summary.evaluated_edges;
	metrics.segment_child_calls = fixture.segment_child_calls / 10000;
	metrics.segment_center_calls = fixture.segment_center_calls / 10000;
	metrics.wall_shootable_calls = fixture.wall_shootable_calls / 10000;
	return metrics;
}

static certifier_benchmark_result run_compiled_switch_benchmark(void)
{
	certifier_fixture fixture;
	level_metadata_scan_view view;
	route_planner_plan_summary compiled_plan;
	route_planner_plan_summary live_plan;
	guidebot_route_validity_certificate certificate;
	guidebot_route_certifier_summary summary;
	certifier_benchmark_result metrics;
	level_metadata_route_step *step;
	double started;
	int candidate;
	int iteration;

	initialize_benchmark_fixture(&fixture);
	initialize_benchmark_plan(&compiled_plan, 1);
	view = make_view(&fixture);
	view.start_segment = 0;
	step = &Prepared.route_steps[1];
	step->switch_guidance_candidate_count =
	    LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES;
	for (candidate = 0;
	     candidate < LEVEL_METADATA_MAX_SWITCH_GUIDANCE_CANDIDATES;
	     ++candidate) {
		step->switch_guidance_candidate_seg[candidate] =
		    BENCHMARK_SEGMENTS - 1 - candidate * 10;
		step->switch_guidance_candidate_quality[candidate] =
		    LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
		step->switch_guidance_candidate_incidence[candidate] =
		    LEVEL_METADATA_SHOT_COSINE_ONE - candidate * 1000;
	}
	for (iteration = 0; iteration < 10; ++iteration)
		assert(select_compiled(
		    &view, &compiled_plan, &live_plan, &certificate, &summary));
	fixture.segment_child_calls = 0;
	memset(&metrics, 0, sizeof(metrics));
	started = benchmark_wall_us();
	for (iteration = 0; iteration < 1000; ++iteration)
		assert(select_compiled(
		    &view, &compiled_plan, &live_plan, &certificate, &summary));
	metrics.wall_us = (benchmark_wall_us() - started) / 1000.0;
	metrics.evaluated_edges = summary.evaluated_edges;
	metrics.segment_child_calls = fixture.segment_child_calls / 1000;
	metrics.segment_center_calls = fixture.segment_center_calls;
	metrics.wall_shootable_calls = fixture.wall_shootable_calls;
	return metrics;
}

static void print_benchmark_case(
    const char *name, const certifier_benchmark_result *result, int last)
{
	printf(
	    "  \"%s\": {\"wall_us\": %.0f, \"slices\": %u, "
	    "\"evaluated_edges\": %u, \"evaluated_firing_positions\": %u, "
	    "\"shootability_calls\": %u, \"segment_child_calls\": %u, "
	    "\"segment_center_calls\": %u, \"max_callbacks_per_slice\": %u}%s\n",
	    name, result->wall_us, result->slices, result->evaluated_edges,
	    result->evaluated_firing_positions, result->wall_shootable_calls,
	    result->segment_child_calls, result->segment_center_calls,
	    result->max_callbacks_per_slice, last ? "" : ",");
}

static int run_benchmarks(void)
{
	const certifier_benchmark_result ordinary =
	    run_certifier_benchmark(0, 0, 0, 512);
	const certifier_benchmark_result detailed =
	    run_certifier_benchmark(1, 1, 0, 512);
	const certifier_benchmark_result cached =
	    run_cached_certifier_benchmark();
	const certifier_benchmark_result frontier =
	    run_certifier_benchmark(1, 0, 1, 512);
	const certifier_benchmark_result unsliced_frontier =
	    run_certifier_benchmark(1, 0, 1, 0);
	const certifier_benchmark_result unexplored =
	    run_unexplored_benchmark(512);
	const certifier_benchmark_result compiled =
	    run_compiled_selector_benchmark();
	const certifier_benchmark_result compiled_switch =
	    run_compiled_switch_benchmark();

	assert(ordinary.max_callbacks_per_slice <= 1024);
	assert(detailed.wall_shootable_calls <= 64);
	assert(detailed.max_callbacks_per_slice <= 1024);
	assert(cached.wall_shootable_calls == 1);
	assert(cached.evaluated_firing_positions == 0);
	assert(cached.max_callbacks_per_slice <= 1024);
	assert(frontier.slices > 1);
	assert(frontier.max_callbacks_per_slice <= 4096);
	assert(unexplored.max_callbacks_per_slice <= 1024);
	assert(compiled.evaluated_edges <= TEST_SEGMENTS * LEVEL_METADATA_MAX_SIDES);
	assert(compiled.segment_center_calls == 0);
	assert(compiled.wall_shootable_calls == 0);
	assert(compiled_switch.evaluated_edges <= BENCHMARK_SEGMENTS *
	                                              LEVEL_METADATA_MAX_SIDES);
	assert(compiled_switch.wall_shootable_calls == 0);
	assert(compiled_switch.segment_center_calls == 0);

	printf("{\n  \"schema\": \"dxx-guidebot-live-calculation-benchmark-v3\",\n");
	printf("  \"segments\": %d,\n  \"cases\": {\n", BENCHMARK_SEGMENTS);
	print_benchmark_case("ordinary_certification", &ordinary, 0);
	print_benchmark_case("detailed_switch_search", &detailed, 0);
	print_benchmark_case("cached_switch_reuse", &cached, 0);
	print_benchmark_case("unreachable_switch_frontier", &frontier, 0);
	print_benchmark_case("unreachable_switch_frontier_unsliced", &unsliced_frontier, 0);
	print_benchmark_case("largest_unexplored_area", &unexplored, 0);
	print_benchmark_case("compiled_action_selection", &compiled, 0);
	print_benchmark_case("compiled_switch_guidance", &compiled_switch, 1);
	printf("  }\n}\n");
	return 0;
}

static int segment_special(void *user, int segment)
{
	return ((certifier_fixture *) user)->special[segment];
}

static int search_for_center(const level_metadata_scan_view *view, guidebot_goal_search *search, guidebot_requested_route *route)
{
	guidebot_route_certifier_budget one = { 0 };
	one.work_limit = 1;
	int result;
	int slices = 0;
	do {
		result = guidebot_find_facility(view, view->segment_special_fuelcen, search, route, &one);
		++slices;
		assert(slices < 10000);
	} while (result == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search->evaluated_edges <= (unsigned int) view->num_segments * LEVEL_METADATA_MAX_SIDES);
	assert(search->evaluated_edges + search->examined_objects + search->examined_doors + search->examined_openers + search->remote.work < (unsigned int) slices);
	return result;
}

static int center_opener(void *user, int room, int side, int *cursor)
{
	int index = (*cursor)++;
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	for (int source = 0; source < TEST_WALLS; ++source) {
		const int trigger = fixture->wall_trigger[source];
		if (trigger < 0 || trigger >= TEST_TRIGGERS)
			continue;
		for (int i = 0; i < fixture->trigger_link_count[trigger]; ++i)
			if (fixture->trigger_link_segment[trigger][i] == room &&
			    fixture->trigger_link_side[trigger][i] == side && index-- == 0)
				return source;
	}
	return -1;
}

static int robot_unlock_owners(void *user, int wall, int *owners, int capacity)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	if (wall != 1 || !fixture->gate_robot_bound || capacity < 1)
		return 0;
	if (fixture->gate_robot_bound < 0)
		return -1;
	if (fixture->gate_robot_bound > capacity)
		return 0;
	for (int i = 0; i < fixture->gate_robot_bound; ++i)
		owners[i] = i;
	return fixture->gate_robot_bound;
}

static int gate_robot_segment(void *user, int object)
{
	return object ? object_segment(user, object) : 1;
}

static void test_energy_center_robot_unlock(void)
{
	static guidebot_goal_search search;
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.obj_type_robot = 4;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.robot_unlock_owners = robot_unlock_owners;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 1;
	fixture.gate_robot_bound = 1;
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.seg == 1);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT);
	assert(route.prerequisite.key_carrier_objnum == 0 && route.prerequisite.opened_link_wall[0] == 1);
	assert(search.examined_objects == 0 && (search.observed_robot[0] & 1));
	/* A second required robot behind the very gate it opens cannot
	 * justify a route, even with the first robot in reach. */
	fixture.required_countdown_objects = fixture.gate_robot_bound = 2;
	view.object_segment = gate_robot_segment;
	fixture.object_segment = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert((search.observed_robot[0] & 3) == 3);
	fixture.object_segment = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.key_carrier_objnum == 0);
	assert((search.observed_robot[0] & 3) == 3);
	/* Final removal only queues the opening. Never cross early. */
	fixture.gate_robot_bound = -1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.waiting_for_opening);
	fixture.wall_open[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite);
	fixture.wall_open[1] = 0;
	fixture.gate_robot_bound = 1;
	fixture.required_countdown_objects = 0;
	view.object_segment = object_segment;
	fixture.object_segment = 1;
	/* Accept both unkeyed encodings, leaving colored locks to key planning */
	view.wall_key_none = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT);
	fixture.wall_key[1] = view.wall_key_red;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_key[1] = view.wall_key_none;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.wall_key[1] = view.wall_key_none = 0;
	fixture.object_dead = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.object_dead = 0;
	fixture.gate_robot_bound = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.gate_robot_bound = 1;
	fixture.object_segment = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	/* Reaching the robot through a separate switch wakes the waiting door */
	view.next_linked_trigger_wall = center_opener;
	fixture.child[2][0] = -1;
	fixture.child[1][2] = 3;
	fixture.child[3][1] = 1;
	fixture.wall[1][2] = 2;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	fixture.trigger_link_side[0][0] = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.trigger_num == 0);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(search.link_count == 1);
	/* Repeat with only the final one-based slot available. Its index
	 * exceeds the signed 16-bit range in XL mines. The door must wake
	 * after the switch grants access to the robot's room. */
	guidebot_route_certifier_budget one = { 0 };
	one.work_limit = 1;
	assert(guidebot_find_facility(&view, view.segment_special_fuelcen, &search, &route, &one) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.link_count == 0);
	const int capacity = (int) (sizeof(search.links) / sizeof(search.links[0]));
	search.link_count = capacity - 1;
	assert(guidebot_find_facility(&view, view.segment_special_fuelcen, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.link_count == capacity && !search.ready);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.trigger_num == 0);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	fixture.wall_extra_flags[2] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.seg == 3);
	fixture.wall_extra_flags[1] = 0;
	fixture.object_dead = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && search.examined_openers == 0);
}

static int live_contact_destination(void *user, int wall, unsigned char *observed_trigger)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	if (wall != 2)
		return -1;
	observed_trigger[0] = 1;
	return fixture->live_landing;
}

static void test_energy_center_robot_and_teleport(void)
{
	static guidebot_goal_search search;
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.obj_type_robot = 4;
	view.wall_type_closed = 5;
	view.wall_trigger = wall_trigger;
	view.robot_unlock_owners = robot_unlock_owners;
	view.live_contact_destination = live_contact_destination;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 1;
	fixture.gate_robot_bound = 1;
	fixture.wall_open[0] = fixture.wall_open[2] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_type[2] = view.wall_type_open;
	fixture.wall_trigger[0] = fixture.wall_trigger[1] = -1;
	fixture.wall_trigger[2] = 0;
	fixture.wall_shootable[2] = 0;
	fixture.trigger_type[0] = 14;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	fixture.live_landing = 4;
	const level_metadata_route_step *step = &route.prerequisite;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.has_prerequisite && step->seg == 1);
	assert(step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_GATE_ROBOT);
	assert(step->trigger_type == view.trigger_type_open_wall && step->opened_link_wall[0] == 1);
	assert(step->key_carrier_objnum == 0 && (search.observed_robot[0] & 1));
	fixture.object_dead = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_opening[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.wall_opening[1] = 0;
	fixture.wall_open[1] = 1;
	fixture.wall_type[1] = view.wall_type_open;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.has_prerequisite && step->seg == 2);
	assert(step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT);
	assert(step->trigger_num == 0 && step->wall_num == 2 && !step->opened_link_count);
	assert(step->trigger_type == fixture.trigger_type[0]);
	assert(search.observed_wall[2] && search.observed_trigger[0]);
	/* Ordinary crossings drain before the portal, even at a greater distance. */
	fixture.child[2][2] = 3;
	fixture.child[3][2] = 2;
	fixture.wall_extra_flags[3] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && !route.has_prerequisite);
	fixture.child[2][2] = fixture.child[3][2] = -1;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	/* Neither the random landing nor the ordinary child can be assumed. */
	fixture.live_landing = -2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.special[3] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_open[2] = 0;
	fixture.wall_type[2] = view.wall_type_door;
	fixture.wall_key[2] = view.wall_key_red;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_red;
	fixture.object_dead = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.live_landing = -1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && route.has_prerequisite && step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_RED;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && !route.has_prerequisite);
}

static int trigger_is_pending(void *user, int trigger)
{
	return ((certifier_fixture *) user)->trigger_pending[trigger];
}

static int remote_door_calls, remote_door_available, remote_door_room, remote_door_moved;
static int remote_door_laser;
static const level_metadata_route_step *test_door_approach(int wall, unsigned char *observed, int *missed, int *laser)
{
	static level_metadata_route_step step;
	assert(wall == 3);
	assert(laser && !*laser);
	*laser = remote_door_laser;
	observed[0] = 1;
	if (++remote_door_calls > remote_door_available) {
		*missed = remote_door_available >= 0;
		return NULL;
	}
	step.kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	step.seg = step.path_terminal_segment = remote_door_room;
	step.wall_num = wall;
	step.side = step.trigger_num = -1;
	step.activation_pos_valid = step.aim_pos_valid = 1;
	step.activation_pos[0] = 10 + (remote_door_moved && remote_door_calls > 1);
	step.aim_pos[0] = 30;
	return &step;
}

static int reversed_wall_side(void *user, int wall)
{
	return wall == 3 ? 1 : wall_side(user, wall);
}

static void test_energy_center_one_way_door(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	fixture.num_segments = 4;
	level_metadata_scan_view view = make_view(&fixture);
	guidebot_requested_route route = { 0 };
	view.start_segment = 2;
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_key_none = 8;
	view.wall_trigger = wall_trigger;
	view.wall_side = reversed_wall_side;
	fixture.special[3] = view.segment_special_fuelcen;
	fixture.wall[3][1] = 3;
	fixture.wall_key[2] = fixture.wall_key[3] = view.wall_key_none;
	fixture.wall_trigger[2] = fixture.wall_trigger[3] = -1;
	fixture.wall_extra_flags[3] = view.wall_flag_buddy_proof | view.wall_flag_door_locked;
	fixture.hard_blocked[3] = 1;

	assert(guidebot_route_side_passable_current(&view, 2, 0));
	assert(guidebot_route_gate_player_accessible(&view, 2, 0));
	assert(guidebot_route_side_progress_reachable_current(&view, 2, 0));
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && !route.has_prerequisite);
	assert(search.observed_wall[2] && search.observed_wall[3]);
	assert(!guidebot_route_side_passable_current(&view, 3, 1));
	assert(!guidebot_route_gate_player_accessible(&view, 3, 1));
	view.start_segment = 3;
	fixture.special[3] = 0;
	fixture.special[2] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	/* An unlocked return allows the player back, but not the companion.
	 * A switch may unlock just the forward face while the player waits. */
	fixture.wall_extra_flags[3] = view.wall_flag_buddy_proof;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	assert(!guidebot_route_side_passable_current(&view, 2, 0));
	assert(!guidebot_route_gate_player_accessible(&view, 2, 0));
	fixture.wall_extra_flags[2] = 0;
	assert(guidebot_route_side_passable_current(&view, 2, 0));
	assert(guidebot_route_gate_player_accessible(&view, 2, 0));
	assert(!guidebot_route_side_passable_current(&view, 3, 1));
	assert(guidebot_route_gate_player_accessible(&view, 3, 1));
	fixture.wall_extra_flags[3] |= view.wall_flag_door_locked;

	/* The exception needs a complete pair of plain door faces. */
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	assert(!guidebot_route_gate_player_accessible(&view, 2, 0));
	fixture.wall_extra_flags[2] = 0;
	fixture.wall_clip[2] = view.wall_clip_hidden;
	assert(!guidebot_route_side_passable_current(&view, 2, 0));
	fixture.wall_clip[2] = 0;
	fixture.wall_trigger[3] = 0;
	assert(!guidebot_route_gate_player_accessible(&view, 2, 0));
	fixture.wall_trigger[3] = -1;
	fixture.wall[2][0] = -1;
	/* With no local face this fixture reports an already flyable
	 * portal. Without that proof the missing face cannot grant access. */
	assert(guidebot_route_side_passable_current(&view, 2, 0));
	view.side_is_flyable = NULL;
	assert(!guidebot_route_side_passable_current(&view, 2, 0));
	view.side_is_flyable = side_is_flyable;
	fixture.wall[2][0] = 2;

	/* A key on either face still needs its existing access check. */
	fixture.wall_key[2] = view.wall_key_blue;
	assert(!guidebot_route_gate_player_accessible(&view, 2, 0));
	fixture.wall_key[2] = view.wall_key_none;
	fixture.wall_key[3] = view.wall_key_blue;
	fixture.wall_extra_flags[3] = view.wall_flag_buddy_proof;
	assert(!guidebot_route_gate_player_accessible(&view, 2, 0));
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(guidebot_route_gate_player_accessible(&view, 2, 0));
	assert(!guidebot_route_side_passable_current(&view, 2, 0));
}

static const level_metadata_route_step *test_unlock_door(int wall, int source, unsigned char *observed)
{
	int missed;
	assert(source == 1);
	int laser = 0;
	return test_door_approach(wall, observed, &missed, &laser);
}

static int reverse_center_hit(void *user, int room, const int position[3], int source, unsigned char *observed)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	assert(room == 1 && source == 1 && position[0] == fixture->center_x[room]);
	observed[3] = 1;
	return fixture->shootable_segment[room];
}

static void test_energy_center_reversed_door(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	guidebot_requested_route route = { 0 };
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_side = reversed_wall_side;
	fixture.special[3] = view.segment_special_fuelcen;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.wall[3][1] = 3;
	search.door_approach = test_door_approach;
	remote_door_room = 1;

	/* Preparation is pending, or the launch becomes blocked before publication */
	for (int hits = -1; hits < 2; ++hits) {
		remote_door_calls = 0;
		remote_door_available = hits;
		assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
		assert(remote_door_calls == (hits > 0 ? 2 : 1) && search.door_trials == 1);
		assert(guidebot_goal_missed_face(&search, 3) == (hits >= 0));
		assert((search.remote_approach[3] == GUIDEBOT_MISSED_REMOTE_DOOR) == (hits >= 0));
	}
	remote_door_calls = 0;
	remote_door_available = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 3);
	assert(!guidebot_goal_missed_face(&search, 3));
	assert(route.prerequisite.wall_num == 3 && route.prerequisite.seg == 1);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR);
	assert(guidebot_goal_switch_position(&search, 3, 1)[0] == 10);
	assert(search.observed_wall[2] && search.observed_wall[3] && search.observed_wall[0]);

	/* The supply watch survives a miss and is refreshed at publication. */
	remote_door_calls = 0;
	remote_door_laser = -1;
	remote_door_available = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.door_laser == -1);
	remote_door_calls = 0;
	remote_door_laser = 1;
	remote_door_available = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.door_laser == 1 && route.prerequisite.wall_num == 3);
	remote_door_laser = 0;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!search.door_laser);

	/* A previous approach must not be published with a replacement pose. */
	remote_door_moved = 1;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(remote_door_calls == 2 && !guidebot_goal_missed_face(&search, 3));
	remote_door_moved = 0;

	/* A shared key comes first. Recheck the launch after picking it
	 * up, and never offer the door while its approach is blocked. */
	fixture.wall_open[0] = 0;
	fixture.wall_key[0] = view.wall_key_blue;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY);
	assert(route.prerequisite.key_index == 0 && remote_door_calls == 1 && !search.remote_approach[3]);
	assert((search.observed_keys & LEVEL_METADATA_KEY_MASK_BLUE) && search.observed_wall[3]);
	remote_door_calls = 0;
	remote_door_available = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(remote_door_calls == 1 && guidebot_goal_missed_face(&search, 3));
	remote_door_available = 2;
	fixture.object_segment = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 3 && remote_door_calls == 2);
	view.initial_key_mask = 0;
	fixture.object_segment = 0;
	remote_door_room = 3;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(remote_door_calls == 1);
	remote_door_room = 1;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY && route.prerequisite.key_index == 0);
	fixture.wall_open[0] = 1;
	fixture.wall_key[0] = view.wall_key_none;

	/* The firing room cannot bootstrap itself through the locked door */
	remote_door_room = 3;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(remote_door_calls == 1);
	remote_door_room = 1;
	remote_door_calls = 0;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(remote_door_calls == 0);
	/* A switch unlocks only the far face. Both the switch and
	 * its later door shot must work from the currently open side. */
	view.live_switch_center_hit = reverse_center_hit;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.trigger_is_pending = trigger_is_pending;
	fixture.trigger_type[1] = view.trigger_type_unlock_door;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 3;
	fixture.trigger_link_side[1][0] = 1;
	search.unlock_door = test_unlock_door;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.shootable_segment[1] = 1;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.trigger_num == 1);
	assert(search.observed_trigger[1] && search.observed_wall[3] && remote_door_calls == 1);
	remote_door_calls = 0;
	remote_door_room = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	remote_door_room = 1;
	fixture.trigger_pending[1] = 1;
	remote_door_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !remote_door_calls);
	fixture.trigger_pending[1] = 0;
	fixture.trigger_link_count[1] = 0;
	search.unlock_door = NULL;
	fixture.wall_extra_flags[3] = 0;
	fixture.wall_key[3] = view.wall_key_blue;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(remote_door_calls == 0);
	fixture.wall_key[3] = view.wall_key_none;
	fixture.wall_open[2] = fixture.wall_open[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 3 && !search.door_trials);
}

static int guided_hostage_supply, guided_hostage_pack, guided_hostage_calls;
static int guided_hostage_last_check;

static int no_portal_rescue(int from, int side, int object)
{
	(void) from;
	(void) side;
	(void) object;
	return 0;
}

static const level_metadata_route_step *certify_guided_hostage_door(int source, int gate,
                                                                    unsigned char *observed, int *room, int *supply)
{
	static level_metadata_route_step step;
	assert(source == 3 && gate == 2);
	observed[source] = observed[gate] = 1;
	*room = 1;
	*supply = guided_hostage_supply;
	if (++guided_hostage_calls > guided_hostage_last_check)
		return NULL;
	memset(&step, 0, sizeof(step));
	step.activation_pos_valid = 1;
	step.activation_pos[0] = 42;
	if (*supply == 1) {
		step.kind = LEVEL_METADATA_ROUTE_POWERUP;
		step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
		step.seg = guided_hostage_pack;
		step.wall_num = -1;
	} else {
		step.kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
		step.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
		step.seg = *room;
		step.wall_num = source;
		step.requires_guided_missile = 1;
		step.aim_pos_valid = 1;
	}
	return &step;
}

static int phoenix_hostage_stock, phoenix_hostage_aim;

static int certify_phoenix_hostage_stock(int prior, level_metadata_route_step *step)
{
	assert(prior < 0);
	if (step && phoenix_hostage_stock > 1) {
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_POWERUP;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_POWERUP_CARRIER;
		step->seg = 1;
		step->key_carrier_objnum = 1;
		step->activation_pos_valid = 1;
		step->wall_num = -1;
	}
	return phoenix_hostage_stock;
}

static int certify_phoenix_hostage_door(int source, int room, level_metadata_route_step *step, unsigned char *observed)
{
	assert(source == 3 && room == 2);
	if (!phoenix_hostage_aim)
		return 0;
	observed[source] = 1;
	memset(step, 0, sizeof(*step));
	step->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	step->seg = room;
	step->wall_num = source;
	step->requires_phoenix = 1;
	step->activation_pos_valid = step->aim_pos_valid = 1;
	return 1;
}

static void test_supply_guided_reverse_door(void)
{
	static guidebot_goal_search search;
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index goals = { by_room, 0, NULL, NULL, 0, 0, 0 };
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_side = reversed_wall_side;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.wall[3][1] = 3;
	by_room[3] = 7;
	search.guided_approach = certify_guided_hostage_door;
	guided_hostage_pack = 1;
	guided_hostage_supply = 1;
	guided_hostage_last_check = 2;
	guided_hostage_calls = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!guided_hostage_calls);

	search.allow_guided_return = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_POWERUP &&
	       route.prerequisite.seg == 1 && guided_hostage_calls == 2);
	guided_hostage_calls = 0;
	guided_hostage_supply = 3;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite && route.prerequisite.wall_num == 3 &&
	       route.prerequisite.requires_guided_missile);

	by_room[1] = 8;
	guided_hostage_calls = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 7 && !route.has_prerequisite && !guided_hostage_calls);
	by_room[1] = 0;

	fixture.wall_open[2] = fixture.wall_open[3] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && !route.has_prerequisite && !guided_hostage_calls);
}

static void test_hostage_guided_reverse_door(void)
{
	static guidebot_goal_search search;
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index goals = { by_room, 0, NULL, NULL, 0, 0, 0 };
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_side = reversed_wall_side;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.wall[3][1] = 3;
	by_room[3] = 7;
	search.door_approach = test_door_approach;
	search.guided_approach = certify_guided_hostage_door;
	const int old_room = remote_door_room, old_available = remote_door_available, old_calls = remote_door_calls;
	remote_door_room = 1;
	remote_door_available = -1;
	guided_hostage_calls = 0;
	guided_hostage_last_check = 2;
	guided_hostage_supply = 1;
	guided_hostage_pack = 1;

	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!guided_hostage_calls);
	search.reach_hostage = no_portal_rescue;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(guided_hostage_calls == 2 && route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_POWERUP && route.prerequisite.seg == 1);

	guided_hostage_calls = 0;
	guided_hostage_pack = 3;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	guided_hostage_calls = 0;
	guided_hostage_last_check = 1;
	guided_hostage_supply = 3;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(guided_hostage_calls == 2);

	guided_hostage_calls = 0;
	guided_hostage_last_check = 2;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(guided_hostage_calls == 2 && route.prerequisite.wall_num == 3 && route.prerequisite.seg == 1 &&
	       route.prerequisite.requires_guided_missile && route.prerequisite.activation_pos[0] == 42);
	assert(search.observed_wall[2] && search.observed_wall[3]);

	guided_hostage_calls = 0;
	remote_door_calls = 0;
	remote_door_available = 2;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!guided_hostage_calls && route.prerequisite.wall_num == 3 && !route.prerequisite.requires_guided_missile);

	search.guided_approach = NULL;
	search.phoenix_stock = certify_phoenix_hostage_stock;
	search.phoenix_reverse_door = certify_phoenix_hostage_door;
	remote_door_available = -1;
	phoenix_hostage_stock = 0;
	phoenix_hostage_aim = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	phoenix_hostage_stock = 3;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_POWERUP &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_POWERUP_CARRIER && route.prerequisite.key_carrier_objnum == 1);
	phoenix_hostage_stock = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 3 && route.prerequisite.requires_phoenix && !route.prerequisite.requires_guided_missile);
	phoenix_hostage_aim = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	remote_door_room = old_room;
	remote_door_available = old_available;
	remote_door_calls = old_calls;
}

static int stock_door_ammo, stock_door_calls, stock_door_room, stock_door_pending;

static int test_stock_door_supply(int prior, level_metadata_route_step *step)
{
	assert(prior < 0);
	if (step && stock_door_ammo > 1) {
		memset(step, 0, sizeof(*step));
		step->kind = LEVEL_METADATA_ROUTE_POWERUP;
		step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
		step->seg = 1;
		step->wall_num = -1;
		step->key_carrier_objnum = 4;
		step->activation_pos_valid = 1;
	}
	return stock_door_ammo;
}

static int test_stock_door_probe(guidebot_stock_door_probe *probe, int source, int action,
                                 const int *distance, const int *first_action, unsigned char *observed)
{
	assert(source == 3 && action < 0 && distance[1] >= 0 && first_action[1] < 0);
	++stock_door_calls;
	if (stock_door_pending) {
		stock_door_pending = 0;
		return GUIDEBOT_ROUTE_CERTIFIER_PENDING;
	}
	observed[source] = 1;
	probe->launch_room = stock_door_room;
	probe->position[0] = 42;
	probe->aim_position[0] = 156;
	return GUIDEBOT_ROUTE_CERTIFIER_VALID;
}

static void test_hostage_stock_door(void)
{
	static guidebot_goal_search search;
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index goals = { by_room, 0, NULL, NULL, 0, 0, 0 };
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_side = reversed_wall_side;
	view.trigger_type_open_door = 4;
	view.trigger_type_exit = 5;
	view.trigger_type_secret_exit = 6;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.wall[3][1] = 3;
	fixture.wall_trigger[2] = 1;
	fixture.wall_trigger[3] = -1;
	fixture.trigger_type[1] = view.trigger_type_open_door;
	fixture.trigger_link_count[1] = 0;
	by_room[3] = 7;
	search.reach_hostage = no_portal_rescue;
	search.stock_door_probe = test_stock_door_probe;
	search.stock_missile_supply = test_stock_door_supply;
	stock_door_room = 1;
	stock_door_ammo = stock_door_calls = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(stock_door_calls == 0);

	stock_door_ammo = 6;
	stock_door_pending = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(stock_door_calls == 1);
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(stock_door_calls == 2 && route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_POWERUP && route.prerequisite.key_carrier_objnum == 4);

	stock_door_ammo = 1;
	view.trigger_type_toggle_door = -7;
	fixture.trigger_type[1] = view.trigger_type_toggle_door;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.requires_smart_missile && route.prerequisite.wall_num == 3 &&
	       route.prerequisite.seg == 1 && route.prerequisite.activation_pos[0] == 42 && route.prerequisite.aim_pos[0] == 156);
	assert(search.observed_wall[2] && search.observed_wall[3]);

	stock_door_room = 3;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	stock_door_room = 1;
	stock_door_calls = 0;
	fixture.trigger_type[1] = view.trigger_type_close_wall;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(stock_door_calls == 0);
	fixture.wall_open[2] = fixture.wall_open[3] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && !route.has_prerequisite && !stock_door_calls);
}

static int prepared_stage, prepared_calls, prepared_room, prepared_pickup, prepared_blocked;

static const level_metadata_route_step *test_prepared_shot(int source, int gate, unsigned char *observed, int *room, int *supply)
{
	static level_metadata_route_step step;
	assert(source == 3 && gate == 1);
	++prepared_calls;
	observed[0] = 1;
	*room = prepared_room;
	*supply = prepared_stage;
	if (!prepared_stage || (prepared_blocked && prepared_calls > 1))
		return NULL;
	step.requires_guided_missile = prepared_stage == 3;
	step.kind = prepared_stage == 1 ? LEVEL_METADATA_ROUTE_POWERUP : prepared_stage == 2 ? LEVEL_METADATA_ROUTE_HIDDEN_DOOR
	                                                                                     : LEVEL_METADATA_ROUTE_TRIGGER;
	step.activation_kind = prepared_stage == 1 ? LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP : prepared_stage == 2 ? LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR
	                                                                                                                  : LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	step.seg = prepared_stage == 1 ? prepared_pickup : prepared_room;
	step.wall_num = prepared_stage == 1 ? -1 : prepared_stage == 2 ? 0
	                                                               : source;
	step.activation_pos_valid = 1;
	step.activation_pos[0] = 21;
	return &step;
}

static int station_reactor_hit(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step->seg == 3 && step->path_terminal_segment == 1);
	observed[3] = 1;
	return 1;
}

static int touch_hostage(int from, int side, int index)
{
	return from == 0 && side == 0 && index == 6;
}

static int reactor_carrier_fixture_object(void *user, int index)
{
	(void) user;
	return index + 1;
}

static int reactor_carrier_segment(void *user, int object)
{
	return object == 1 ? 2 : object == 2 ? 0
	                                     : object_segment(user, object);
}

static void test_energy_center_reactor_link(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	fixture.control_center_link[1] = 1;
	fixture.object_segment = 1;
	memset(&Prepared, 0, sizeof(Prepared));
	Prepared.route_status = LEVEL_METADATA_ROUTE_OK;
	Prepared.route_step_count = 3;
	level_metadata_route_step *step = &Prepared.route_steps[1];
	step->kind = LEVEL_METADATA_ROUTE_REACTOR;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_REACTOR;
	step->seg = step->path_terminal_segment = 1;
	step->key_carrier_objnum = 0;
	search.prepared = &Prepared;
	guidebot_requested_route route = { 0 };
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.station_reactor = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_REACTOR);
	assert(route.prerequisite.path_terminal_segment == 1 && route.prerequisite.path_segment_count == 2);

	/* A secret rescue can depend on the same link. Avoid that
	 * action for other object orders or an already reachable hostage */
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index goals = { by_room, 0, NULL, NULL, 0, 0, 0 };
	by_room[2] = 7;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.reach_hostage = touch_hostage;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_REACTOR);
	by_room[0] = 6;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 5 && !route.has_prerequisite);
	by_room[0] = 0;
	search.station_reactor = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.station_reactor = 1;
	search.reach_hostage = NULL;

	/* A loose supply must opt in separately. An accessible item
	 * still wins, and losing the reactor route withdraws the hint. */
	goals.allow_supply_reactor = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_REACTOR);
	by_room[0] = 6;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 5 && !route.has_prerequisite);
	by_room[0] = 0;
	search.station_reactor = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.station_reactor = 1;
	goals.allow_supply_reactor = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	/* A closed face between the ship and core requires a current firing pose. */
	fixture.object_segment = step->seg = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.reactor_hit = station_reactor_hit;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && search.observed_wall[3]);
	fixture.object_dead = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.object_dead = 0;
	fixture.control_center_link[1] = 0;
	fixture.control_center_link[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.control_center_link[1] = 1;
	step->path_terminal_segment = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	step->path_terminal_segment = 1;
	fixture.special[1] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 1 && !route.has_prerequisite);

	/* An explicit later reactor can serve a loose supply request. Its target
	 * remains behind the locked link and cannot validate its own prerequisite. */
	fixture.special[1] = 0;
	fixture.object_segment = step->seg = 1;
	Prepared.route_step_count = 4;
	Prepared.route_steps[2] = *step;
	step->kind = LEVEL_METADATA_ROUTE_TRIGGER;
	goals.allow_supply_reactor = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.reactor_step = &Prepared.route_steps[2];
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_REACTOR);
	fixture.object_segment = Prepared.route_steps[2].seg = Prepared.route_steps[2].path_terminal_segment = 2;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	fixture.object_segment = Prepared.route_steps[2].seg = Prepared.route_steps[2].path_terminal_segment = 1;
	fixture.required_countdown_objects = 3;
	view.object_segment = reactor_carrier_segment;
	by_room[2] = 0;
	goals.carrier_count = 1;
	goals.carrier_object = reactor_carrier_fixture_object;
	goals.allow_supply_reactor = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	goals.allow_supply_reactor = GUIDEBOT_REACTOR_SUPPLY_CARRIER;
	fixture.required_countdown_objects = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.required_countdown_objects = 3;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.destination_object == 1 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_REACTOR);
	goals.carrier_count = 2;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 0 && route.destination_object == 2 && !route.has_prerequisite);
	goals.carrier_count = 1;
	fixture.wall_open[1] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.destination_object == 1 && !route.has_prerequisite);
	search.reactor_step = NULL;
}

static int boss_branch_object_type(void *user, int object)
{
	return object ? 2 : object_type(user, object);
}

static int boss_branch_object_id(void *user, int object)
{
	(void) user;
	return object * 10;
}

static int boss_branch_object_segment(void *user, int object)
{
	return object ? 0 : object_segment(user, object);
}

static void test_hostage_boss_countdown_link(void)
{
	static guidebot_goal_search search;
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.obj_type_robot = 4;
	view.object_is_boss = object_is_boss;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 1;
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	fixture.control_center_link[1] = 1;
	memset(&Prepared, 0, sizeof(Prepared));
	Prepared.route_status = LEVEL_METADATA_ROUTE_OK;
	Prepared.route_step_count = 3;
	level_metadata_route_step *step = &Prepared.route_steps[1];
	step->kind = LEVEL_METADATA_ROUTE_BOSS;
	step->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS;
	step->seg = step->path_terminal_segment = 1;
	step->key_carrier_objnum = 0;
	search.prepared = &Prepared;
	search.reactor_step = step;
	search.station_reactor = 1;
	by_room[2] = 7;
	guidebot_object_index goals = { by_room, 0, NULL, NULL, 0, 0, 0 };
	guidebot_requested_route route = { 0 };
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.reach_hostage = touch_hostage;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_BOSS && route.prerequisite.key_carrier_objnum == 0);
	view.object_is_boss = NULL;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.object_is_boss = object_is_boss;
	fixture.object_dead = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.object_dead = 0;
	fixture.control_center_link[1] = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.control_center_link[1] = 1;
	fixture.wall_open[1] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && !route.has_prerequisite);

	/* Blue opens the boss approach. Red opens the separate approach to
	 * the countdown door. Both keys start on the player side. */
	fixture.child[1][0] = fixture.wall[1][0] = -1;
	fixture.child[2][1] = 0;
	fixture.child[0][2] = 2;
	fixture.wall[0][2] = 1;
	fixture.wall_open[0] = fixture.wall_open[1] = 0;
	fixture.wall_key[0] = view.wall_key_blue;
	fixture.wall_key[1] = view.wall_key_red;
	fixture.wall_extra_flags[1] = 0;
	fixture.control_center_link[1] = 0;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.control_center_link[2] = 1;
	fixture.required_countdown_objects = 3;
	view.object_type = boss_branch_object_type;
	view.object_id = boss_branch_object_id;
	view.object_segment = boss_branch_object_segment;
	by_room[2] = 0;
	by_room[3] = 7;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY && route.prerequisite.key_carrier_objnum == 1);
	fixture.wall_open[0] = 1;
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BOSS);
	fixture.wall_open[2] = 1;
	view.initial_control_center_destroyed = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 6 && route.has_prerequisite &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY && route.prerequisite.key_carrier_objnum == 2);
}

static int reject_direct_shot(void *user, int room, const int position[3], int source, unsigned char *observed)
{
	(void) user;
	(void) room;
	(void) position;
	(void) source;
	(void) observed;
	return 0;
}

static int companion_entry(void *user, int room, int side);
static int player_entry(void *user, int room, int side);

static int denied_entry(void *user, int room, int side)
{
	return wall_num(user, room, side) == 1 ? LEVEL_METADATA_ENTRY_BLOCKED : LEVEL_METADATA_ENTRY_NORMAL;
}

static const level_metadata_route_step *prepared_contact(int source, int gate, unsigned char *observed, int *room, int *supply)
{
	assert(source == 3 && gate == 1);
	observed[2] = 1;
	*room = 1;
	*supply = 1;
	return &Prepared.route_steps[1];
}

static int pair_stock, pair_late_block, pair_checks;

static int shared_supply(int a, int b)
{
	return a == 2 && b == 3 && pair_stock >= 2;
}

static const level_metadata_route_step *paired_shot(int source, int gate, unsigned char *observed, int *room, int *supply)
{
	static level_metadata_route_step shot;
	assert((source == 2 && gate == 0) || (source == 3 && gate == 1));
	observed[gate] = 1;
	*supply = 2;
	*room = 0;
	if (source == 3 && ++pair_checks > 1 && pair_late_block)
		return NULL;
	shot.kind = LEVEL_METADATA_ROUTE_TRIGGER;
	shot.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	shot.requires_guided_missile = 1;
	shot.wall_num = source;
	shot.seg = 0;
	shot.activation_pos_valid = 1;
	shot.activation_pos[0] = 10 + source;
	return &shot;
}

static void test_two_linked_doors(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.trigger_type_open_door = 15;
	view.wall_flag_door_auto = 16;
	view.live_switch_center_hit = reject_direct_shot;
	fixture.special[2] = view.segment_special_fuelcen;
	for (int i = 0; i < 2; i++) {
		fixture.wall_trigger[i] = -1;
		fixture.wall_trigger[i + 2] = i;
		fixture.trigger_type[i] = view.trigger_type_open_door;
		fixture.trigger_link_count[i] = 1;
		fixture.trigger_link_segment[i][0] = i;
		fixture.wall_extra_flags[i] = view.wall_flag_door_locked;
	}
	search.guided_approach = paired_shot;
	search.guided_pair = shared_supply;
	guidebot_requested_route route = { 0 };
	pair_stock = 2;
	pair_late_block = pair_checks = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.wall_num == 2 &&
	       route.prerequisite.requires_guided_missile && pair_checks == 2);
	for (int pilot = 0; pilot < 2; ++pilot) {
		view.side_entry_rule = pilot ? NULL : denied_entry;
		view.player_side_entry_rule = pilot ? denied_entry : NULL;
		assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	}
	view.side_entry_rule = view.player_side_entry_rule = NULL;
	for (int i = 0; i < 2; ++i) {
		fixture.wall_extra_flags[i] |= view.wall_flag_door_auto;
		assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
		fixture.wall_extra_flags[i] = view.wall_flag_door_locked;
	}
	pair_stock = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	pair_stock = 2;
	pair_checks = 0;
	pair_late_block = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(pair_checks == 2);
	pair_late_block = 0;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_flags[1] = 0;
	fixture.wall_shootable[3] = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.wall_shootable[3] = 1;
	fixture.trigger_link_count[1] = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_link_count[1] = 1;
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[0] = 0;
	pair_stock = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.prerequisite.wall_num == 3);

	/* Open a partition, then permanently unlock the door beyond it
	 * from the same launch. The unlock must affect the facing side. */
	view.wall_type_closed = 4;
	fixture.wall_open[0] = 0;
	fixture.wall_type[0] = view.wall_type_closed;
	fixture.trigger_type[0] = view.trigger_type_open_wall;
	fixture.trigger_type[1] = view.trigger_type_unlock_door;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked | view.wall_flag_door_auto;
	pair_stock = 2;
	pair_checks = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.prerequisite.requires_guided_missile &&
	       route.prerequisite.wall_num == 2 && pair_checks == 2);
	pair_stock = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	pair_stock = 2;
	pair_checks = 0;
	pair_late_block = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(pair_checks == 2);
	pair_late_block = 0;
	fixture.trigger_link_segment[1][0] = 2;
	fixture.trigger_link_side[1][0] = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
}

static int can_damage_wall(void *user, int wall);

static const level_metadata_route_step *covered_shot(int source, int gate, unsigned char *observed, int *room, int *supply)
{
	static level_metadata_route_step cover;
	assert(source == 3 && gate == 1);
	observed[2] = 1;
	*supply = 2;
	*room = prepared_room;
	if (++prepared_calls > 1 && prepared_blocked)
		return NULL;
	cover.kind = LEVEL_METADATA_ROUTE_BLASTABLE_WALL;
	cover.activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL;
	cover.wall_num = 2;
	cover.seg = *room;
	cover.activation_pos_valid = cover.aim_pos_valid = 1;
	cover.activation_pos[0] = 37;
	return &cover;
}

static void test_covered_launch(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_type_closed = 4;
	view.wall_type_blastable = 5;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.wall_can_be_damaged = can_damage_wall;
	view.live_switch_center_hit = reject_direct_shot;
	view.side_entry_rule = view.player_side_entry_rule = companion_entry;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_type[0] = fixture.wall_type[2] = view.wall_type_blastable;
	fixture.wall_trigger[2] = -1;
	fixture.trigger_link_count[1] = 0;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_trigger[0] = fixture.wall_trigger[1] = -1;
	fixture.wall_trigger[3] = 0;
	fixture.trigger_type[0] = view.trigger_type_open_wall;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	guidebot_requested_route route = { 0 };
	search.guided_approach = covered_shot;
	prepared_room = 1;
	prepared_blocked = prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.wall_num == 0 &&
	       route.prerequisite.kind == LEVEL_METADATA_ROUTE_BLASTABLE_WALL && prepared_calls == 2);
	prepared_room = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	prepared_room = 1;
	fixture.wall_open[0] = 1;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.wall_num == 2 &&
	       route.prerequisite.seg == 1 && route.prerequisite.activation_pos[0] == 37 && prepared_calls == 2);
	prepared_calls = 0;
	prepared_blocked = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	prepared_blocked = 0;
	for (int pilot = 0; pilot < 2; ++pilot) {
		view.side_entry_rule = pilot ? companion_entry : denied_entry;
		view.player_side_entry_rule = pilot ? denied_entry : companion_entry;
		assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	}
}

static void test_energy_center_prepared_shot(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_open[0] = 1;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	fixture.wall_trigger[0] = fixture.wall_trigger[1] = -1;
	fixture.wall_trigger[3] = 0;
	fixture.trigger_type[0] = view.trigger_type_open_wall;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	guidebot_requested_route route = { 0 };
	search.guided_approach = test_prepared_shot;
	prepared_room = 1;
	for (prepared_stage = 1; prepared_stage <= 3; ++prepared_stage) {
		prepared_calls = 0;
		assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
		assert(route.destination == 2 && route.has_prerequisite && prepared_calls == 2);
		assert(route.prerequisite.path_terminal_segment == (prepared_stage == 1 ? 0 : 1));
		assert(route.prerequisite.wall_num == (prepared_stage == 1 ? -1 : prepared_stage == 2 ? 0
		                                                                                      : 3));
		if (prepared_stage != 1)
			assert(guidebot_goal_switch_position(&search, route.prerequisite.wall_num, 1)[0] == 21);
	}
	/* A prepared open-wall trigger can also remove a solid barrier
	 * without door flags. Reject it if the live validation fails. */
	view.live_switch_center_hit = reject_direct_shot;
	const int door_type = fixture.wall_type[1];
	view.wall_type_closed = 4;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_extra_flags[1] = 0;
	prepared_stage = 3;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.remote.next_guided > 1);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.requires_guided_missile && prepared_calls == 2);
	prepared_calls = 0;
	prepared_blocked = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(prepared_calls == 2);
	prepared_blocked = 0;
	/* A linked open-wall effect can remove a solid face for both
	 * actors. It cannot override a key or a denied passage. */
	view.side_entry_rule = view.player_side_entry_rule = companion_entry;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.prerequisite.requires_guided_missile && prepared_calls == 2);
	fixture.wall_key[1] = view.wall_key_blue;
	for (int player = 0; player <= 1; ++player) {
		view.side_entry_rule = player ? companion_entry : player_entry;
		view.player_side_entry_rule = player ? player_entry : companion_entry;
		assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
		view.side_entry_rule = player ? companion_entry : denied_entry;
		view.player_side_entry_rule = player ? denied_entry : companion_entry;
		assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	}
	view.side_entry_rule = view.player_side_entry_rule = companion_entry;
	fixture.wall_key[1] = view.wall_key_none;
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_link_count[0] = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_link_count[0] = 1;
	view.side_entry_rule = view.player_side_entry_rule = NULL;
	/* Reaching the launch does not remove the partition. Require
	 * the specific live contact and a reachable supply before
	 * recommending the crossing. */
	fixture.wall_trigger[0] = 1;
	fixture.wall_shootable[0] = 0;
	fixture.wall_type[0] = view.wall_type_open;
	fixture.trigger_type[1] = view.trigger_type_open_wall;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 2;
	memset(&Prepared, 0, sizeof(Prepared));
	Prepared.route_status = LEVEL_METADATA_ROUTE_OK;
	Prepared.route_step_count = 4;
	level_metadata_route_step *contact = &Prepared.route_steps[1];
	contact->kind = LEVEL_METADATA_ROUTE_TRIGGER;
	contact->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER;
	contact->trigger_num = 1;
	contact->trigger_type = view.trigger_type_open_wall;
	contact->opened_link_count = 1;
	contact->opened_link_wall[0] = contact->opened_link_seg[0] = 2;
	contact[1].kind = LEVEL_METADATA_ROUTE_POWERUP;
	contact[1].seg = 1;
	contact[2].kind = LEVEL_METADATA_ROUTE_TRIGGER;
	contact[2].requires_guided_missile = 1;
	contact[2].wall_num = 3;
	contact[2].seg = 1;
	search.guided_approach = prepared_contact;
	search.prepared = &Prepared;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.wall_num == 0 &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER &&
	       !search.guided_selected && search.observed_trigger[1]);
	contact[1].seg = 2;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	contact[1].seg = 1;
	fixture.trigger_link_side[1][0] = 2;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_link_side[1][0] = 0;
	contact[2].requires_guided_missile = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	contact[2].requires_guided_missile = 1;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_flags[1] = 0;
	fixture.wall_trigger[0] = -1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	search.guided_approach = test_prepared_shot;
	search.prepared = NULL;
	fixture.wall_shootable[0] = 1;
	fixture.wall_type[0] = view.wall_type_door;
	fixture.trigger_link_count[1] = 0;
	/* The reachable unlock must precede the pickup and launch.
	 * A different first action or a stale launch rules out the chain. */
	fixture.wall_open[0] = 0;
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	fixture.wall_trigger[0] = 1;
	fixture.trigger_type[1] = view.trigger_type_unlock_door;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 0;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.position_sensitive_wall = 3;
	prepared_stage = prepared_pickup = 1;
	/* A second unlock behind the first requires the same
	 * entrance for the supply and the launch. Test the change
	 * from locked entrance to an unmarked, closed hidden door. */
	fixture.wall_type[1] = door_type;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.prerequisite.wall_num == 0 &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	       prepared_calls == 2 && !search.guided_selected);
	fixture.wall_extra_flags[0] = 0;
	fixture.wall_trigger[0] = -1;
	fixture.trigger_link_count[1] = 0;
	fixture.wall_clip[0] = view.wall_clip_hidden;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.prerequisite.wall_num == 0 &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR &&
	       prepared_calls == 2 && !search.guided_selected);
	prepared_calls = 0;
	prepared_blocked = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(prepared_calls == 2);
	prepared_blocked = 0;
	prepared_pickup = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	/* A timed opening is usable from its approached face. The
	 * supply is in front of the earlier door. Recheck it before
	 * telling the player to operate that door. */
	view.wall_flag_door_auto = 16;
	view.trigger_type_open_door = 15;
	fixture.wall_extra_flags[1] |= view.wall_flag_door_auto;
	fixture.trigger_type[0] = view.trigger_type_open_door;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 0 && prepared_calls == 2);
	prepared_blocked = 1;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(prepared_calls == 2);
	prepared_blocked = 0;
	fixture.wall_extra_flags[1] &= ~view.wall_flag_door_auto;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	prepared_pickup = 1;
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.trigger_flags[0] = 0;
	fixture.wall_clip[0] = 0;
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	fixture.wall_trigger[0] = 1;
	fixture.trigger_link_count[1] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_extra_flags[1] = 0;
	fixture.trigger_type[0] = view.trigger_type_open_wall;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 2 && route.prerequisite.wall_num == 0 &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH &&
	       prepared_calls == 2 && !search.guided_selected);
	prepared_calls = 0;
	prepared_blocked = 1;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(prepared_calls == 2);
	prepared_blocked = 0;
	prepared_pickup = 0;
	assert(search_for_center(&view, &search, &route) != GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.wall_extra_flags[0] = 0;
	fixture.wall_trigger[0] = -1;
	fixture.trigger_link_count[1] = 0;
	fixture.position_sensitive_wall = -1;
	view.wall_shootable_from_live_pose = NULL;
	/* A single key is actionable when it leads to the closed barrier,
	 * the launch and the pickup. Revalidate before publishing the key. */
	fixture.wall_open[0] = 0;
	fixture.wall_key[0] = view.wall_key_blue;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	prepared_calls = 0;
	prepared_stage = 1;
	prepared_pickup = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY);
	assert(route.prerequisite.key_index == 0 && prepared_calls == 2 && search.guided_selected);
	prepared_calls = 0;
	prepared_blocked = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(prepared_calls == 2);
	prepared_blocked = 0;
	prepared_pickup = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	prepared_pickup = 1;
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_POWERUP);
	view.initial_key_mask = 0;
	prepared_pickup = 0;
	fixture.wall_open[0] = 1;
	fixture.wall_key[0] = view.wall_key_none;
	fixture.object_type = view.obj_type_control_center;
	fixture.object_id = 0;
	fixture.object_segment = 2;
	view.live_switch_center_hit = NULL;
	fixture.wall_type[1] = door_type;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	/* A second gate on the same switch must retain the guided launch
	 * instead of treating the cached stance as an ordinary direct hit. */
	fixture.special[2] = 0;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.child[1][2] = 4;
	fixture.child[4][3] = 1;
	fixture.wall[4][3] = 2;
	fixture.wall[1][2] = 2;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.wall_trigger[2] = -1;
	fixture.trigger_link_count[0] = 2;
	fixture.trigger_link_segment[0][1] = 1;
	fixture.trigger_link_side[0][1] = 2;
	prepared_stage = 3;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.has_prerequisite && route.prerequisite.requires_guided_missile);
	assert(route.prerequisite.wall_num == 3 && prepared_calls == 2);
	fixture.special[4] = 0;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.child[1][2] = fixture.wall[1][2] = -1;
	fixture.child[4][3] = fixture.wall[4][3] = -1;
	fixture.wall_extra_flags[2] = 0;
	fixture.trigger_link_count[0] = 1;
	prepared_stage = 1;
	prepared_pickup = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	prepared_pickup = 0;
	prepared_room = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	prepared_room = 1;
	prepared_blocked = 1;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(prepared_calls == 2);
	prepared_blocked = 0;
	prepared_stage = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	prepared_stage = 1;
	fixture.special[2] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_open[1] = 1;
	prepared_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && !prepared_calls);
}

static int live_master_opening_child(void *user, int root, unsigned char *observed_trigger)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	observed_trigger[1] = 1;
	return root == 0 && fixture->trigger_type[root] == 99 ? 1 : -1;
}

static void test_energy_center_illusory_wall(void)
{
	static guidebot_goal_search search;
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_type_closed = 5;
	view.trigger_type_illusory_wall = 13;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_open[0] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_trigger[1] = -1;
	fixture.trigger_type[0] = view.trigger_type_illusory_wall;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite);
	assert(route.prerequisite.trigger_num == 0 && route.prerequisite.trigger_type == view.trigger_type_illusory_wall);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(search.observed_trigger[0] && search.observed_wall[1]);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_type[0] = view.trigger_type_close_wall;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_open[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite);
}

static void test_energy_center_master_opening(void)
{
	static guidebot_goal_search search;
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_type_overlay = 6;
	view.wall_type_closed = 5;
	view.next_linked_trigger_wall = center_opener;
	view.live_master_opening_child = live_master_opening_child;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_open[0] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_trigger[1] = -1;
	/* The actual panel is in an unreachable room with no crossing. */
	fixture.child[3][0] = fixture.child[4][1] = -1;
	fixture.wall_type[3] = view.wall_type_overlay;
	fixture.wall_trigger[3] = 1;
	fixture.wall_shootable[3] = 0;
	fixture.trigger_type[0] = 99;
	fixture.trigger_type[1] = view.trigger_type_open_wall;
	fixture.trigger_link_count[0] = fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[0][0] = 3;
	fixture.trigger_link_segment[1][0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	const level_metadata_route_step *step = &route.prerequisite;
	assert(route.destination == 2 && route.has_prerequisite);
	assert(step->trigger_num == 0 && step->wall_num == 0 && step->seg == 0);
	assert(step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(step->trigger_type == view.trigger_type_open_wall && step->opened_link_count == 1);
	assert(step->opened_link_wall[0] == 1 && step->opened_link_seg[0] == 1);
	assert(search.observed_trigger[0] && search.observed_trigger[1] && search.observed_wall[3]);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.observed_trigger[0]);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.observed_trigger[1]);
	fixture.trigger_flags[1] = 0;
	fixture.trigger_type[0] = view.trigger_type_close_wall;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_type[0] = 99;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.wall_open[1] = 1;
	fixture.wall_type[1] = view.wall_type_open;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
}

static void test_energy_center_switch_chain(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	fixture.special[4] = view.segment_special_fuelcen;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.detailed_geometry = 1;
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	fixture.trigger_type[1] = view.trigger_type_open_wall;
	fixture.trigger_link_count[0] = fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	fixture.trigger_link_segment[1][0] = 2;
	fixture.wall_shootable[1] = 0;
	fixture.wall_extra_flags[1] = fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.wall_key[3] = view.wall_key_blue;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 3;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.has_prerequisite && route.prerequisite.trigger_num == 0);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(route.prerequisite.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_CONFIRMED);
	assert(search.observed_trigger[0] && search.observed_trigger[1]);
	assert(fixture.wall_shootable_calls == 1);

	/* A scheduled unlock has no visible wall effect until its timer fires.
	 * Do not repeat it or rely on it to reach the next switch. */
	view.trigger_is_pending = trigger_is_pending;
	fixture.trigger_pending[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.observed_trigger[0] && search.waiting_for_opening && search.distance[2] < 0);
	assert(fixture.wall_shootable_calls == 1);
	fixture.special[1] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 1);
	fixture.special[1] = 0;
	fixture.trigger_pending[0] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!search.waiting_for_opening && route.has_prerequisite && route.prerequisite.trigger_num == 0);

	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.observed_trigger[0]);
	fixture.trigger_flags[0] = view.trigger_flag_one_shot;
	fixture.trigger_activated[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	/* XL can explicitly re-enable a consumed one-shot. Activation history
	 * stays intact when the linked door is locked and unlocked again. */
	view.one_shot_uses_disabled_flag = 1;
	fixture.trigger_flags[0] |= view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_flags[0] &= ~view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.trigger_num == 0 && fixture.trigger_activated[0]);
	fixture.trigger_pending[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.trigger_pending[0] = view.one_shot_uses_disabled_flag = 0;
	fixture.trigger_flags[0] = fixture.trigger_activated[0] = 0;
	fixture.trigger_type[0] = view.trigger_type_close_door;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.observed_trigger[0]);
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	fixture.position_sensitive_wall = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.position_sensitive_wall = -1;

	fixture.wall_extra_flags[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.trigger_num == 1 && route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER);
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY && route.prerequisite.seg == 3);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
	/* A real center on the near side must always beat a remote action */
	fixture.wall_open[2] = 0;
	fixture.special[1] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 1 && !route.has_prerequisite && search.examined_openers == 0);
}

static level_metadata_state PreparedSwitch;
static int prepared_switch_clear;

static int prepared_switch_sweep(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step == &PreparedSwitch.route_steps[1]);
	observed[2] = 1;
	return prepared_switch_clear;
}

static level_metadata_route_step *prepare_switch_pose(guidebot_goal_search *search, const certifier_fixture *fixture, int room)
{
	memset(&PreparedSwitch, 0, sizeof(PreparedSwitch));
	PreparedSwitch.route_step_count = 2;
	level_metadata_route_step *pose = &PreparedSwitch.route_steps[1];
	pose->kind = LEVEL_METADATA_ROUTE_TRIGGER;
	pose->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	pose->wall_num = pose->trigger_num = 1;
	pose->seg = room;
	pose->activation_pos_valid = 1;
	pose->activation_pos[0] = fixture->center_x[room];
	pose->activation_pos[1] = 17;
	search->prepared = &PreparedSwitch;
	search->prepared_reachable = prepared_switch_sweep;
	prepared_switch_clear = 1;
	return pose;
}

static int remote_switch_hit(void *user, int room, const int from[3], int wall, unsigned char *observed_wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	assert(wall == 1 && (room != 1 || from[1] == 17) && from[0] == fixture->center_x[room]);
	/* The live ray also reports a barrier independently of the gate. */
	observed_wall[3] = 1;
	return wall_shootable_from_position(user, room, from, wall);
}

static int remote_entry_pose(void *user, int room, int side, int position[3], unsigned char *observed)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	assert(room == 2 && side == 3 && fixture->child[room][side] == 0);
	observed[2] = 1;
	position[0] = fixture->center_x[room];
	position[1] = 17;
	position[2] = -8;
	return fixture->potentially_shootable_segment[room];
}

static int paired_calls, paired_limit;
static int test_switch_door(int room, int source, const int *pose, unsigned char *observed)
{
	assert(!pose || pose[1] == 17);
	assert(room == 0 && source == 1);
	observed[2] = 1;
	return ++paired_calls <= paired_limit ? 2 : -1;
}

static int paired_sweep(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step == &PreparedSwitch.route_steps[2]);
	observed[2] = 1;
	return prepared_switch_clear;
}

static int flare_stage, flare_room;
static int grille_flare(int gate, int source, int *door, int *room, int position[3], int aim[3], unsigned char *observed, int *blocker)
{
	assert(gate == 0 && source == 1);
	if (flare_room < 0)
		return 0;
	*door = 2;
	*room = flare_room;
	position[0] = 21;
	position[1] = position[2] = 0;
	aim[0] = 34;
	aim[1] = aim[2] = 0;
	observed[2] = 1;
	if (++paired_calls > paired_limit) {
		*blocker = 5;
		return 0;
	}
	return flare_stage;
}

static int screened_calls, screened_limit, screened_room;
static int screened_pair(int gate, int source, int *door, int *room, int position[3], int aim[3], unsigned char *observed, int *laser)
{
	assert(gate == 0 && source == 1);
	*door = 2;
	*room = screened_room;
	position[0] = 23;
	position[1] = position[2] = 0;
	aim[0] = 39;
	aim[1] = aim[2] = 0;
	observed[2] = 1;
	*laser = 4;
	return ++screened_calls <= screened_limit ? flare_stage : 0;
}

static void test_energy_center_keyed_switch_door(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_type_closed = 5;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	fixture.special[1] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.wall_type[0] = view.wall_type_closed;
	fixture.wall_key[2] = view.wall_key_blue;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 0;
	fixture.position_sensitive_wall = 1;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.switch_door = test_switch_door;
	paired_limit = 10;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY && route.prerequisite.key_index == 0);
	assert(paired_calls == 1 && search.observed_wall[2] && search.observed_trigger[1]);
	assert(search.observed_keys & LEVEL_METADATA_KEY_MASK_BLUE);
	fixture.object_segment = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	paired_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR);
	assert(route.prerequisite.seg == 0 && route.prerequisite.wall_num == 2 && paired_calls == 2);
	/* If contact fails on the final slice do not publish the shot. */
	paired_calls = 0;
	paired_limit = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && paired_calls == 2);
	fixture.shootable_segment[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.trigger_num == 1 && paired_calls == 2);
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && paired_calls == 2);
	/* A key opens the intervening shot, not the actual gate. Only
	 * the switch beyond the grille will unlock that gate. */
	fixture.trigger_flags[1] = 0;
	fixture.shootable_segment[0] = 0;
	fixture.wall_type[0] = view.wall_type_door;
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	fixture.trigger_type[1] = view.trigger_type_unlock_door;
	level_metadata_route_step *door = prepare_switch_pose(&search, &fixture, 0);
	PreparedSwitch.route_step_count = 3;
	PreparedSwitch.route_steps[2] = *door;
	door->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	door->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	door->wall_num = 2;
	door->trigger_num = -1;
	search.prepared_reachable = paired_sweep;
	paired_calls = 0;
	paired_limit = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 2 && route.prerequisite.activation_pos[1] == 17 && paired_calls == 2);
	paired_calls = 0;
	door->activation_pos[1] = 18;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !paired_calls);
	door->activation_pos[1] = 17;
	prepared_switch_clear = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !paired_calls);
	prepared_switch_clear = 1;
	door->wall_num = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && paired_calls == 1);
	door->wall_num = 2;
	view.initial_key_mask = 0;
	fixture.object_segment = 0;
	paired_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.key_index == 0 && paired_calls == 1);
	/* The intervening door has no key. Both shots must be possible
	 * from the same reachable pose, including on the final slice. */
	fixture.wall_key[2] = view.wall_key_none;
	fixture.wall_type[2] = view.wall_type_door;
	search.prepared = NULL;
	search.grille_flare = grille_flare;
	flare_stage = GUIDEBOT_SHUTTER_CLOSED;
	flare_room = 0;
	paired_calls = 0;
	paired_limit = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(paired_calls == 2 && route.prerequisite.wall_num == 2 && route.prerequisite.activation_pos[0] == 21 &&
	       route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR && search.remote.flare_switch == 3);
	paired_calls = 0;
	paired_limit = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.remote.return_blocker == 5);
	paired_calls = 0;
	paired_limit = 10;
	flare_room = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	flare_room = 0;
	flare_stage = GUIDEBOT_LINK_OPENING;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	flare_stage = GUIDEBOT_SHUTTER_OPEN;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.activation_pos[0] == 21 && route.prerequisite.aim_pos[0] == 34 &&
	       route.prerequisite.aim_pos_valid && search.remote.flare_switch == 2 && !search.waiting_for_opening);
	/* Without a flare pose, require the laser emitter and aim again
	 * when returning a closed door as the first action. */
	flare_room = -1;
	flare_stage = GUIDEBOT_SHUTTER_CLOSED;
	search.screened_pair = screened_pair;
	screened_calls = 0;
	screened_room = 0;
	screened_limit = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(screened_calls == 2 && route.prerequisite.wall_num == 2 && route.prerequisite.activation_pos[0] == 23 &&
	       route.prerequisite.aim_pos[0] == 39 && route.prerequisite.aim_pos_valid && search.remote.pair_laser == 4 &&
	       search.remote.laser_switch == 3 && !search.remote.flare_switch && search.observed_wall[2]);
	screened_calls = 0;
	screened_limit = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	screened_limit = 10;
	screened_room = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	screened_room = 0;
	flare_stage = GUIDEBOT_LINK_OPENING;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	flare_stage = GUIDEBOT_SHUTTER_OPEN;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.activation_pos[0] == 23 && route.prerequisite.aim_pos[0] == 39 &&
	       search.remote.grille_laser == 4 && !search.remote.pair_laser && !search.remote.flare_switch &&
	       search.remote.laser_switch == 2 && !search.waiting_for_opening);
	/* A physical blocker in the prepared trajectory still wins. */
	flare_room = 0;
	paired_limit = 0;
	screened_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !screened_calls);
	flare_room = -1;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
}

static int outside_calls, outside_legal, outside_clear;
static int test_outside_shot(int room, int side, int source, int position[3], int emitter, unsigned char *observed)
{
	assert(room == 2 && side == 3 && source == 1);
	++outside_calls;
	observed[3] = 1;
	if (emitter) {
		assert(position[0] == 100 && position[1] == 17 && position[2] == 12);
		return outside_clear;
	}
	position[0] = 100;
	position[1] = 17;
	position[2] = 12;
	return outside_legal;
}

static int rebound_supply, rebound_calls;

static const level_metadata_route_step *test_rebound(int index, int source, int gate, unsigned char *observed, int *supply)
{
	assert(index == 2 && source == 1 && gate == 2);
	++rebound_calls;
	*supply = rebound_supply;
	observed[3] = 1;
	return *supply > 0 ? &PreparedSwitch.route_steps[*supply == 1 ? index : index - 1] : NULL;
}

static int rebound_pose(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step == &PreparedSwitch.route_steps[2]);
	observed[2] = 1;
	return prepared_switch_clear;
}

static unsigned int center_transit(void *user, int segment, int entry_side);
static int panel_attempts, panel_success;

static int alternate_sweep(const level_metadata_route_step *pose, unsigned char *observed)
{
	assert(pose->wall_num == 1 && pose->seg == 2 && pose->activation_pos[1] == 17);
	observed[2] = 1;
	return prepared_switch_clear;
}

static int grille_ready, grille_fired;

static int grille_offset(int room, int side, int source, int opening, int position[3], int *laser, unsigned char *observed)
{
	assert(opening == -1 && source == 1);
	if (room != 2 || side != 3)
		return 0;
	observed[3] = 1;
	if (laser) {
		assert(position[0] == 100 && position[1] == 17);
		++grille_fired;
		*laser = grille_ready ? 1 : -1;
		return grille_ready;
	}
	position[0] = 100;
	position[1] = 17;
	position[2] = 0;
	return 1;
}

static void test_energy_center_rebound(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	fixture.special[3] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.child[0][2] = 2;
	fixture.child[2][3] = 0;
	for (int wall = 0; wall < TEST_WALLS; ++wall)
		fixture.wall_extra_flags[wall] = view.wall_flag_door_locked;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 2;
	fixture.position_sensitive_wall = 1;
	view.trigger_type_open_door = 13;
	fixture.trigger_type[1] = view.trigger_type_open_door;
	level_metadata_route_step *item = prepare_switch_pose(&search, &fixture, 2);
	level_metadata_route_step *shot = item + 1;
	*shot = *item;
	shot->requires_phoenix = 1;
	shot->aim_pos_valid = 1;
	shot->aim_pos[0] = fixture.center_x[1];
	item->kind = LEVEL_METADATA_ROUTE_POWERUP;
	item->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_POWERUP;
	item->seg = 0;
	item->wall_num = item->trigger_num = -1;
	PreparedSwitch.route_step_count = 3;
	search.prepared_reachable = rebound_pose;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.phoenix_approach = test_rebound;
	rebound_supply = -1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(rebound_calls == 1 && search.phoenix_supply == -1 && !search.remote.stance_count);
	rebound_supply = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_POWERUP);
	assert(route.prerequisite.seg == 0 && !search.remote.stance_count && search.observed_wall[3]);
	item->seg = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	rebound_supply = 1;
	prepared_switch_clear = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && rebound_calls == 3);
	prepared_switch_clear = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(rebound_calls == 4 && route.prerequisite.requires_phoenix && route.prerequisite.wall_num == 1);
	assert(route.prerequisite.seg == 2 && route.prerequisite.path_segment_count == 2 && guidebot_goal_switch_position(&search, 1, 2));
	guidebot_route_certifier_budget slice = { 0 };
	slice.work_limit = 1;
	for (int i = 0; i < 150 && !search.remote.prepared_room; ++i)
		assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.remote.prepared_room);
	guidebot_cancel_goal_search(&search);
	assert(!search.remote.prepared_room && !guidebot_goal_switch_position(&search, 1, 2));
	shot->requires_guided_missile = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && rebound_calls == 4);

	/* From the other side of a closed return door only the neighboring
	 * offset can see the unlock switch. Never publish the position
	 * before the emitter and current supply are confirmed. */
	search.prepared = NULL;
	search.phoenix_approach = NULL;
	search.grille_shot = grille_offset;
	view.live_switch_entry_pose = remote_entry_pose;
	fixture.wall_type[0] = fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_type[2] = view.wall_type_door;
	fixture.trigger_type[1] = view.trigger_type_unlock_door;
	fixture.detailed_shootable_segment = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(grille_fired == 1 && search.remote.grille_laser < 0 && !search.remote.stance_count);
	grille_ready = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && route.prerequisite.seg == 0 && route.prerequisite.wall_num == 1);
	assert(search.remote.grille_trials <= GUIDEBOT_SWITCH_SOURCES && search.remote.grille_laser == 1 && grille_fired == 2);
	assert(search.remote.laser_switch == 2);
	for (int i = 0; i < 200 && search.remote.grille_check != 2; ++i)
		assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.remote.grille_check == 2);
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(!search.remote.grille_check && !search.remote.stance_count && grille_fired == 2);
	guidebot_cancel_goal_search(&search);
	fixture.trigger_flags[1] = 0;
	fixture.shootable_segment[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!search.remote.grille_trials && !search.remote.grille_laser && route.prerequisite.seg == 2);
}

static int panel_hit(int room, const int position[3], int source, int trial, int aim[3], unsigned char *observed)
{
	assert(source == 1 && position[1] == 17);
	observed[3] = 1;
	if (trial < 0) {
		assert(room == 1 && aim[0] == 91);
		return 1;
	}
	assert(room == 2 && trial == panel_attempts && trial <= 4);
	++panel_attempts;
	aim[0] = 97;
	aim[1] = aim[2] = 0;
	return trial == panel_success;
}

static int offset_approaches, offset_rays, offset_clear;

static int offset_sweep(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step->seg == 2 && step->activation_pos_valid);
	observed[2] = 1;
	++offset_approaches;
	return step->activation_pos[1] == 10;
}

static int offset_hit(void *user, int room, const int from[3], int wall, unsigned char *observed)
{
	(void) user;
	observed[wall] = 1;
	if (room != 2 || wall != 1 || !from[1])
		return 0;
	assert(from[1] == 10);
	++offset_rays;
	return offset_clear;
}

static int edge_hit(int room, const int position[3], int source, int trial, int aim[3], unsigned char *observed)
{
	assert(room == 0 && source == 1 && position[1] == 17);
	assert(trial == GUIDEBOT_SWITCH_EDGE_FIRST + panel_attempts && trial <= GUIDEBOT_SWITCH_EDGE_LAST);
	observed[3] = 1;
	aim[0] = 107;
	aim[1] = aim[2] = 0;
	return ++panel_attempts == panel_success;
}

static int local_panel_hit(int room, const int position[3], int source, int trial, int aim[3], unsigned char *observed)
{
	assert(room == 1 && source == 1 && position[1] == 0);
	assert(trial == (panel_attempts ? 4 + panel_attempts : 0));
	++panel_attempts;
	observed[3] = 1;
	aim[0] = trial + 1000;
	aim[1] = aim[2] = 0;
	return trial == panel_success;
}

static void test_energy_center_remote_switch(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	/* The switch on 1:0 is behind a grate. The player can take the
	 * 0 -> 2 branch and activate it without entering room 1. */
	fixture.child[0][2] = 2;
	fixture.child[2][3] = 0;
	for (int wall = 0; wall < TEST_WALLS; ++wall)
		fixture.wall_extra_flags[wall] = view.wall_flag_door_locked;
	fixture.trigger_link_count[1] = 2;
	fixture.trigger_link_segment[1][0] = 2;
	fixture.trigger_link_segment[1][1] = 3;
	fixture.position_sensitive_wall = 1;
	fixture.shootable_segment[2] = 1;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.live_switch_center_hit = remote_switch_hit;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	const level_metadata_route_step *step = &route.prerequisite;
	assert(route.has_prerequisite && route.destination == 4 && search.distance[1] < 0);
	assert(step->wall_num == 1 && step->trigger_num == 1 && step->side == 0);
	assert(step->activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(step->seg == 2 && step->path_terminal_segment == 2 && step->path_segment_count == 2);
	assert(step->activation_pos[0] == fixture.center_x[2] && step->aim_pos[0] == fixture.center_x[1]);
	assert(search.observed_wall[1] && search.observed_trigger[1] && search.observed_wall[3]);
	assert(search.remote.sources == 1 && search.remote.trials == 1 && search.remote.work == 2);
	/* One verified off-center stance can operate both linked passages. */
	level_metadata_route_step *hint = prepare_switch_pose(&search, &fixture, 2);
	fixture.shootable_segment[2] = 0;
	fixture.detailed_shootable_segment = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.remote.prepared_count == 1 && search.remote.stance_count == 1 && search.remote.trials > 0);
	assert(step->seg == 2 && step->activation_pos[1] == 17 && search.observed_wall[2] && search.observed_wall[3]);
	/* Preserve useful center hits even when an off-center pose exists. */
	fixture.shootable_segment[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(step->seg == 2 && !step->activation_pos[1] && search.remote.trials == 1 && !search.remote.prepared_count);
	/* A rejected approach or rejected hit must not publish an instruction. */
	fixture.shootable_segment[2] = 0;
	prepared_switch_clear = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.prepared_count == 1 && !search.remote.stance_count);
	/* A blocked prepared stance permits an interior offset on an
	 * object order only after independent approach and hit checks. */
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index supplies = { by_room, 0, NULL, NULL, 0, 0, 0 };
	by_room[4] = 7;
	search.prepared_reachable = offset_sweep;
	view.live_switch_center_hit = offset_hit;
	offset_clear = offset_rays = offset_approaches = 0;
	assert(guidebot_find_indexed_object(&view, &supplies, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(offset_approaches == 7 && offset_rays == 1 && !search.remote.stance_count);
	offset_clear = 1;
	assert(guidebot_find_indexed_object(&view, &supplies, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && step->seg == 2 && step->wall_num == 1 && step->activation_pos[1] == 10);
	assert(offset_rays == 2 && search.remote.trials <= GUIDEBOT_SWITCH_TRIALS && hint->activation_pos[1] == 17);
	view.live_switch_center_hit = remote_switch_hit;
	hint = prepare_switch_pose(&search, &fixture, 0);
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.prepared_count == 1 && !search.remote.stance_count);
	/* A center miss through a grille needs a live hit at the new aim.
	 * An approximate pose or four blocked offsets cannot certify it. */
	search.edge_hit = edge_hit;
	panel_attempts = panel_success = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !panel_attempts);
	hint->switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(panel_attempts == 4 && !search.remote.stance_count);
	panel_attempts = 0;
	panel_success = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(panel_attempts == 2 && search.remote.trials <= GUIDEBOT_SWITCH_TRIALS);
	assert(step->wall_num == 1 && step->seg == 0 && step->activation_pos[1] == 17);
	assert(step->aim_pos[0] == 107 && step->label_pos[0] == 107 && search.observed_wall[3]);
	assert(!hint->aim_pos_valid);
	search.edge_hit = NULL;
	panel_attempts = panel_success = 0;
	/* A stale trigger or a specialized shot cannot supply an ordinary pose. */
	hint->trigger_num = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !search.remote.prepared_count);
	hint->trigger_num = 1;
	hint->requires_guided_missile = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !search.remote.prepared_count);
	fixture.shootable_segment[2] = 0;
	prepare_switch_pose(&search, &fixture, 1);
	fixture.detailed_shootable_segment = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !search.remote.prepared_count);
	fixture.wall_extra_flags[0] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(step->seg == 1 && step->activation_pos[1] == 17);
	/* Cancel after the hull sweep but before the separate contact test. */
	guidebot_route_certifier_budget slice = { 0 };
	slice.work_limit = 1;
	for (int i = 0; i < 150 && !search.remote.prepared_room; ++i)
		assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.remote.prepared_room && !search.remote.stance_count);
	guidebot_cancel_goal_search(&search);
	assert(!search.remote.prepared_room && !guidebot_goal_switch_position(&search, 1, 1));
	/* Preserve a verified off-center aim when the primary stance fits. */
	search.panel_hit = panel_hit;
	hint = &PreparedSwitch.route_steps[1];
	hint->switch_shot_quality = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	hint->switch_guidance_candidate_count = 1;
	hint->aim_pos_valid = 1;
	hint->aim_pos[0] = 91;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(step->seg == 1 && step->aim_pos[0] == 91 && step->label_pos[0] == 91);

	/* Reaching only a turn in room 1 does not prove the primary pose.
	 * The replacement needs a fully reached room and its own live hit. */
	view.segment_transit_mask = center_transit;
	fixture.narrow_wall = 0;
	fixture.narrow_clearance = 1;
	fixture.detailed_shootable_segment = 2;
	search.prepared_reachable = alternate_sweep;
	hint->switch_guidance_candidate_seg[0] = 2;
	hint->switch_guidance_candidate_pos[0][0] = fixture.center_x[2];
	hint->switch_guidance_candidate_pos[0][1] = 17;
	hint->switch_guidance_candidate_quality[0] = LEVEL_METADATA_SWITCH_SHOT_APPROXIMATE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	hint->switch_guidance_candidate_quality[0] = LEVEL_METADATA_SWITCH_SHOT_CONFIRMED;
	prepared_switch_clear = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!panel_attempts);
	prepared_switch_clear = 1;
	panel_success = -1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(panel_attempts == 5 && !search.remote.stance_count);
	/* A different trigger can replace the switch between two trials. */
	panel_attempts = 0;
	for (int i = 0; i < 150 && !panel_attempts; ++i)
		assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(panel_attempts == 1 && search.remote.prepared_room);
	fixture.wall_trigger[1] = 0;
	int resumed = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
	for (int i = 0; i < 150 && resumed == GUIDEBOT_ROUTE_CERTIFIER_PENDING; ++i)
		resumed = guidebot_find_facility(&view, 7, &search, &route, &slice);
	assert(resumed == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(panel_attempts == 1 && !search.remote.stance_count);
	fixture.wall_trigger[1] = 1;
	panel_attempts = 0;
	panel_success = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(panel_attempts == 3 && search.remote.trials <= GUIDEBOT_SWITCH_TRIALS);
	assert(search.seen_exits[1] == (1u << 2) && search.observed_wall[2] && search.observed_wall[3]);
	assert(step->seg == 2 && step->activation_pos[1] == 17 && step->aim_pos[0] == 97 && step->label_pos[0] == 97);
	assert(hint->seg == 1 && hint->aim_pos[0] == 91);
	search.panel_hit = NULL;
	view.segment_transit_mask = NULL;
	fixture.narrow_wall = -1;
	fixture.narrow_clearance = 0;
	search.prepared = NULL;
	fixture.detailed_shootable_segment = -1;
	/* Only the first local switch needs a model-aware marker. */
	view.wall_type_overlay = 6;
	fixture.wall_type[1] = view.wall_type_overlay;
	fixture.shootable_segment[1] = 1;
	search.panel_hit = local_panel_hit;
	for (int i = 0; i < 4; ++i) {
		panel_attempts = 0;
		panel_success = (int[]) { 0, 5, 6, -1 }[i];
		assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
		assert(panel_attempts == (i < 3 ? i + 1 : 3) && search.observed_wall[3]);
		assert(step->seg == 1 && step->wall_num == 1 && step->activation_pos[1] == 0);
		assert(step->aim_pos[0] == (i < 3 ? 1000 + panel_success : fixture.center_x[1]));
		assert(step->aim_pos[0] == step->label_pos[0]);
	}
	search.panel_hit = NULL;
	fixture.shootable_segment[1] = 0;
	fixture.wall_type[1] = view.wall_type_door;
	view.wall_type_overlay = 0;
	fixture.shootable_segment[2] = 1;
	/* Reaching the source room alone does not prove a clear shot. */
	fixture.wall_extra_flags[0] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.distance[1] >= 0 && step->seg == 2);
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	fixture.shootable_segment[2] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.trials == 2);
	/* A narrow room may have a clear shot only at its entrance. Both
	 * the full-size approach and the hit from that exact pose must pass. */
	view.live_switch_entry_pose = remote_entry_pose;
	fixture.detailed_shootable_segment = 2;
	fixture.potentially_shootable_segment[2] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.next_entry == 1 && search.remote.trials == 2);
	fixture.potentially_shootable_segment[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.remote.trials == 3 && search.remote.stance_count == 1 && search.observed_wall[2]);
	assert(step->activation_pos_valid && step->activation_pos[1] == 17 && step->activation_pos[2] == -8);
	const int *stance = guidebot_goal_switch_position(&search, 1, 2);
	assert(stance && !memcmp(stance, step->activation_pos, sizeof(step->activation_pos)));
	assert(!guidebot_goal_switch_position(&search, 0, 2) && !guidebot_goal_switch_position(&search, 1, 0));
	guidebot_cancel_goal_search(&search);
	assert(!guidebot_goal_switch_position(&search, 1, 2));
	assert(step->seg == 2 && step->path_terminal_segment == 2 && step->wall_num == 1 && step->aim_pos[0] == fixture.center_x[1]);
	fixture.detailed_shootable_segment = -1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.trials == 3 && !search.remote.stance_count);
	/* Neither the center nor an entry inside room 2 is usable. The
	 * same portal can give an exact shot from its predecessor. */
	search.outside_shot = test_outside_shot;
	fixture.potentially_shootable_segment[2] = 0;
	outside_calls = outside_clear = outside_legal = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(outside_calls == 1 && !search.remote.flare_switch);
	outside_legal = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(outside_calls == 2 && !search.remote.flare_switch);
	fixture.detailed_shootable_segment = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(outside_calls == 4 && !search.remote.flare_switch);
	outside_clear = 1;
	view.trigger_is_pending = trigger_is_pending;
	fixture.trigger_pending[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(outside_calls == 4 && !search.remote.flare_switch);
	fixture.trigger_pending[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(outside_calls == 6 && search.remote.flare_switch == 2 && search.observed_wall[3]);
	assert(step->seg == 0 && step->wall_num == 1 && step->activation_pos[2] == 12);
	assert(guidebot_goal_switch_position(&search, 1, 0) && !guidebot_goal_switch_position(&search, 1, 2));
	guidebot_cancel_goal_search(&search);
	assert(!search.remote.flare_switch && !guidebot_goal_switch_position(&search, 1, 0));
	fixture.detailed_shootable_segment = -1;
	fixture.shootable_segment[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(outside_calls == 6 && !search.remote.flare_switch);
	assert(!search.remote.next_entry && !search.remote.stance_count && step->activation_pos[1] == 0);
	view.live_switch_entry_pose = NULL;
	fixture.wall_shootable[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.trials == 0);
	fixture.wall_shootable[1] = 1;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.trials == 0);
	fixture.trigger_flags[1] = 0;
	/* A paused request may have observed a valid shot just before a
	 * wall change. Cancellation must drop that cached approach. */
	guidebot_route_certifier_budget one = { 0 };
	one.work_limit = 1;
	int slices = 0;
	do {
		assert(++slices < 100);
		assert(guidebot_find_facility(&view, 7, &search, &route, &one) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	} while (!search.remote.trials);
	assert(search.remote_approach[1] == 3);
	guidebot_cancel_goal_search(&search);
	fixture.shootable_segment[2] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.special[2] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && !route.has_prerequisite && !search.remote.work);
	fixture.special[2] = 0;
	/* The panel is seven rooms from the only usable firing room.
	 * Keep looking along an unbranched approach without treating any
	 * of the intervening rooms as reachable. */
	{
		certifier_fixture corridor = fixture;
		level_metadata_scan_view narrow = view;
		narrow.user = &corridor;
		narrow.num_segments = 12;
		narrow.live_switch_entry_pose = NULL;
		corridor.shootable_segment[2] = 1;
		corridor.child[0][0] = corridor.child[1][1] = -1;
		corridor.child[1][0] = 5;
		corridor.child[2][1] = 10;
		for (int room = 5; room < 12; ++room) {
			for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
				corridor.child[room][side] = -1;
				corridor.wall[room][side] = -1;
			}
		}
		for (int room = 5; room <= 10; ++room) {
			corridor.child[room][1] = room == 5 ? 1 : room - 1;
			corridor.child[room][0] = room == 10 ? 2 : room + 1;
		}
		corridor.wall[10][0] = 1;
		assert(search_for_center(&narrow, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
		assert(route.has_prerequisite && step->wall_num == 1 && step->seg == 2 && search.distance[10] < 0);
		assert(search.remote.trials == 1 && search.remote.work <= GUIDEBOT_SWITCH_NEIGHBORS);
		corridor.child[9][2] = 11;
		corridor.child[11][3] = 9;
		assert(search_for_center(&narrow, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
		assert(!search.remote.trials);
	}
	/* A broad neighborhood with no valid ray cannot test the whole mine. */
	view.num_segments = 50;
	for (int room = TEST_SEGMENTS; room < view.num_segments; ++room) {
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			fixture.child[room][side] = -1;
			fixture.wall[room][side] = -1;
		}
		const int parent = room < 8 ? 0 : TEST_SEGMENTS + (room - 8) / 5;
		const int side = room < 8 ? room - 2 : 1 + (room - 8) % 5;
		fixture.child[room][0] = parent;
		fixture.child[parent][side] = room;
	}
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.sources == 1 && search.remote.trials == 32 && search.remote.work <= GUIDEBOT_SWITCH_NEIGHBORS);
	prepare_switch_pose(&search, &fixture, 0);
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.prepared_count == 1 && search.remote.trials == GUIDEBOT_SWITCH_TRIALS);
}

static int restored_switch_hit(void *user, int room, const int from[3], int wall, unsigned char *observed_wall)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	assert(room == 2 && fixture->wall_open[wall]);
	return remote_switch_hit(user, room, from, wall, observed_wall);
}

static void test_energy_center_restore_switch(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_is_restoring = wall_is_restoring;
	view.trigger_is_pending = trigger_is_pending;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	view.restored_switch_hit = restored_switch_hit;
	fixture.special[4] = view.segment_special_fuelcen;
	/* Crossing 0 -> 2 restores the missing panel 1:0 behind the
	 * opening from 2 to 1. Only that panel opens both station gates. */
	fixture.child[0][0] = 2;
	fixture.child[2][1] = 0;
	fixture.wall[2][1] = 0;
	fixture.child[1][0] = 0;
	fixture.child[0][2] = 1;
	fixture.wall[0][2] = 1;
	fixture.child[1][1] = 2;
	fixture.wall[1][1] = -1;
	fixture.child[2][2] = 1;
	fixture.wall_shootable[0] = 0;
	fixture.wall_open[0] = fixture.wall_open[1] = 1;
	fixture.wall_type[0] = fixture.wall_type[1] = view.wall_type_open;
	fixture.trigger_type[0] = view.trigger_type_close_wall;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	fixture.trigger_link_count[1] = 2;
	fixture.trigger_link_segment[1][0] = 2;
	fixture.trigger_link_segment[1][1] = 3;
	fixture.wall_extra_flags[2] = fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	fixture.position_sensitive_wall = 1;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.trials == 1 && search.observed_trigger[0] && search.observed_trigger[1]);
	fixture.shootable_segment[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 4 && route.prerequisite.seg == 0);
	assert(route.prerequisite.trigger_num == 0 && route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER);
	assert(search.remote.trials == 1 && search.remote.closer_links == 1 && search.observed_wall[3]);

	/* Never promise a shot while the panel is missing, even if the
	 * current ray is clear. The crossing itself must work as well. */
	fixture.trigger_link_count[0] = 2;
	fixture.trigger_link_segment[0][1] = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !search.remote.trials);
	fixture.trigger_link_count[0] = 1;
	fixture.wall_open[0] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !search.remote.trials);
	fixture.wall_open[0] = 1;
	fixture.trigger_pending[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.trigger_pending[0] = 0;
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && !search.remote.trials);
	fixture.wall_restoring[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.wall_restoring[1] = fixture.wall_open[1] = 0;
	fixture.wall_type[1] = view.wall_type_illusion;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.trigger_num == 1 && route.prerequisite.seg == 2);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	fixture.wall_open[2] = fixture.wall_open[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 4 && !search.remote.work);
}

static void test_energy_center_remote_switch_prerequisite(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	fixture.special[3] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	/* The station gate 2 -> 3 is accessible from this side, but its
	 * switch can only be used from the keyed alcove 0 -> 4. */
	fixture.child[3][0] = fixture.child[1][1] = -1;
	fixture.child[0][0] = 4;
	fixture.child[4][1] = 0;
	fixture.wall[4][1] = 0;
	fixture.child[0][2] = 2;
	fixture.child[2][3] = 0;
	fixture.wall_extra_flags[1] = fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 2;
	fixture.position_sensitive_wall = 1;
	fixture.shootable_segment[4] = 1;
	fixture.wall_key[0] = view.wall_key_blue;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	fixture.shootable_segment[4] = 0;
	fixture.detailed_shootable_segment = 4;
	prepare_switch_pose(&search, &fixture, 4);
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.remote.prepared_count == 1 && search.remote.stance_count == 1);
	assert(route.destination == 3 && route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY);
	assert(route.prerequisite.key_index == 0 && search.remote_approach[1] == 5);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.trigger_num == 1 && route.prerequisite.seg == 4);
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 3 && !search.remote.work);
}

static int can_hit_after_open;
static int opened_shot_calls;

static int hit_after_open(int room, const int position[3], int source, int wall, unsigned char *observed)
{
	assert(room == 2 && position[1] == 17 && source == 1 && wall == 2 && observed[wall]);
	++opened_shot_calls;
	return can_hit_after_open;
}

static void test_energy_center_switch_partition(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	view.wall_type_closed = 5;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.position_sensitive_wall = 1;
	fixture.narrow_wall = -2;
	/* Room 0 has the first switch. Its only link removes the wall
	 * between 2 and 1. From room 2 the second switch in 1 then opens
	 * the station gate from 3 to 4. */
	fixture.child[0][0] = fixture.child[1][0] = -1;
	fixture.child[0][1] = 2;
	fixture.child[2][1] = 0;
	fixture.wall[2][1] = -1;
	fixture.child[2][0] = 1;
	fixture.child[1][1] = 2;
	fixture.wall[1][1] = 2;
	fixture.child[2][2] = 3;
	fixture.child[3][1] = 2;
	fixture.wall[3][1] = -1;
	fixture.wall_type[2] = fixture.wall_type[3] = view.wall_type_closed;
	for (int i = 0; i < 2; ++i) {
		fixture.trigger_link_count[i] = 1;
		fixture.trigger_link_segment[i][0] = i + 2;
	}
	prepare_switch_pose(&search, &fixture, 2);
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.distance[1] >= 0 && search.distance[4] < 0);
	search.after_open = hit_after_open;
	can_hit_after_open = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && opened_shot_calls == 1);
	can_hit_after_open = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && opened_shot_calls == 2);
	assert(route.destination == 4 && route.has_prerequisite && route.prerequisite.wall_num == 0);
	assert(!search.remote.stance_count && search.remote_approach[1] <= 0);
	/* One extra linked effect makes this speculative. */
	fixture.trigger_link_count[0] = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && opened_shot_calls == 2);
	fixture.trigger_link_count[0] = 1;
	/* Do not reuse the first shot if it expires between two slices. */
	guidebot_route_certifier_budget slice = { 0 };
	slice.work_limit = 1;
	for (int i = 0; i < 150 && !search.remote.opening; ++i)
		assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.remote.opening && !search.remote.stance_count);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(!search.remote.opening && !search.remote.prepared_room && opened_shot_calls == 2);
	guidebot_cancel_goal_search(&search);
	/* Only a fresh live contact may now publish the second switch. */
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.detailed_shootable_segment = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.seg == 2 && opened_shot_calls == 2);
}

static int hit_recess(int room, const int position[3], int source, int wall, unsigned char *observed)
{
	assert(room == 3 && position[0] == 103 && source == 1 && wall == 2 && observed[wall]);
	++opened_shot_calls;
	return can_hit_after_open;
}

static int hit_through_partition(int room, const int position[3], int source, int wall, unsigned char *observed)
{
	assert(room == 2 && position[0] == 102 && source == 1 && wall == 2 && observed[wall]);
	++opened_shot_calls;
	return can_hit_after_open;
}

static int adjacent_sweep(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step == &PreparedSwitch.route_steps[2]);
	observed[2] = 1;
	return prepared_switch_clear;
}

static int shutter_stage;

static int shutter_position(int room, int door, int source, int unlock, unsigned char *observed, int position[3])
{
	assert(room == 2 && door == 3 && source == 1 && (unlock == 0 || unlock == -1));
	observed[door] = 1;
	position[0] = 102;
	position[1] = 9;
	position[2] = 0;
	return shutter_stage;
}

static int shutter_sweep(const level_metadata_route_step *step, unsigned char *observed)
{
	assert(step == PreparedSwitch.route_steps + 3);
	observed[2] = 1;
	return 1;
}

static int shutter_hit(void *user, int room, const int from[3], int wall, unsigned char *observed)
{
	(void) user;
	(void) from;
	observed[wall] = 1;
	return wall == 0 && room == 0;
}

static void test_switch_behind_hidden_door(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.trigger_is_pending = trigger_is_pending;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = shutter_hit;
	view.wall_type_closed = 5;
	view.wall_type_overlay = 6;
	view.trigger_type_unlock_door = 7;
	view.wall_clip_flags = wall_clip_flags;
	fixture.special[3] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.position_sensitive_wall = 1;
	/* Switch 0 unlocks door 3. Switch 1 behind that door removes
	 * the grille between room 2 and the requested station in 3. */
	fixture.child[0][0] = fixture.child[1][0] = -1;
	fixture.child[0][1] = 2;
	fixture.child[2][1] = 0;
	fixture.wall[2][1] = -1;
	fixture.child[3][0] = 1;
	fixture.child[1][1] = 3;
	fixture.wall[1][1] = 3;
	fixture.child[4][1] = -1;
	fixture.wall_type[0] = fixture.wall_type[1] = view.wall_type_overlay;
	fixture.wall_type[2] = view.wall_type_closed;
	fixture.wall_clip[3] = view.wall_clip_hidden;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	fixture.trigger_type[0] = view.trigger_type_unlock_door;
	fixture.trigger_link_count[0] = fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[0][0] = 3;
	fixture.trigger_link_segment[1][0] = 2;
	level_metadata_route_step *first = prepare_switch_pose(&search, &fixture, 2);
	PreparedSwitch.route_steps[3] = *first;
	PreparedSwitch.route_step_count = 4;
	first->seg = first->wall_num = first->trigger_num = 0;
	level_metadata_route_step *door = first + 1;
	door->kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	door->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR;
	door->trigger_num = -1;
	door->seg = 2;
	door->wall_num = 3;
	search.prepared_reachable = shutter_sweep;
	search.shutter = shutter_position;
	guidebot_requested_route route;
	shutter_stage = GUIDEBOT_SHUTTER_BLOCKED;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	shutter_stage = GUIDEBOT_SHUTTER_CLOSED;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && route.has_prerequisite && route.prerequisite.trigger_num == 0);
	assert(search.observed_trigger[0] && search.observed_wall[3] && search.distance[1] < 0);
	fixture.trigger_link_side[0][0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_link_side[0][0] = 0;
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_extra_flags[3] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 3 && route.prerequisite.seg == 2 && route.prerequisite.activation_pos[1] == 9);
	fixture.wall_open[3] = 1;
	shutter_stage = GUIDEBOT_SHUTTER_OPEN;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.seg == 2 && route.prerequisite.activation_pos[1] == 9);
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
}

static int return_pose, return_result, return_visits;

static int return_shot(int contact, int source, int opening, int *room, int *laser, int *blocker, unsigned char *observed)
{
	assert(contact == 0 && source == 1 && (opening < 0 || opening == 2));
	observed[4] = 1;
	++return_visits;
	*room = return_pose;
	*laser = 1;
	if (return_result < 0)
		*blocker = 3;
	return return_result;
}

static int second_room, link_result;
static int linked_shot(int source, int *first, int rooms[2], int position[3], int aim[3], unsigned char *observed)
{
	if (source != 1) return 0;
	*first = 0;
	rooms[0] = 0;
	rooms[1] = second_room;
	position[0] = 17;
	position[1] = position[2] = 0;
	aim[0] = 30;
	aim[1] = aim[2] = 0;
	observed[2] = 1;
	return link_result;
}

static void test_linked_panels(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.trigger_is_pending = trigger_is_pending;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = reject_direct_shot;
	view.wall_type_closed = 5;
	view.wall_type_overlay = 6;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.position_sensitive_wall = 1;
	/* The first switch has a clear shot from room 0. Its effect
	 * exposes the panel in room 1 to fire from room 3. Neither
	 * actor can use the aperture to reach the station. */
	fixture.child[0][0] = -1;
	fixture.child[0][2] = 3;
	fixture.child[3][2] = 0;
	fixture.wall[3][2] = -1;
	fixture.child[1][0] = -1;
	fixture.child[1][1] = 2;
	fixture.wall[1][1] = 2;
	fixture.child[2][0] = 1;
	fixture.child[2][1] = 3;
	fixture.wall[2][1] = fixture.wall[3][1] = -1;
	fixture.wall_shootable[0] = 1;
	fixture.wall_open[0] = 1;
	fixture.wall_type[0] = view.wall_type_overlay;
	fixture.wall_type[1] = view.wall_type_overlay;
	fixture.wall_type[2] = fixture.wall_type[3] = view.wall_type_closed;
	fixture.narrow_wall = 2;
	fixture.narrow_clearance = 1;
	fixture.trigger_link_count[0] = fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[0][0] = 2;
	fixture.trigger_link_segment[1][0] = 3;
	guidebot_requested_route route;
	link_result = 1;
	search.linked_shot = linked_shot;
	second_room = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 4 && route.prerequisite.wall_num == 0 &&
	       route.prerequisite.activation_pos_valid && route.prerequisite.activation_pos[0] == 17 &&
	       route.prerequisite.aim_pos_valid && route.prerequisite.aim_pos[0] == 30);
	assert(search.observed_trigger[0] && search.observed_trigger[1] && search.observed_wall[2]);
	/* A two-stage flare uses a different emitter. Do not substitute
	 * a laser or lose the order while its shutter is opening. */
	link_result = GUIDEBOT_LINK_FLARE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 0 && search.remote.flare_switch == 1);
	assert(!search.remote.laser_stances);
	link_result = GUIDEBOT_LINK_OPENING;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.waiting_for_opening && search.observed_wall[2]);
	link_result = GUIDEBOT_LINK_CONTACT;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!search.waiting_for_opening);
	link_result = GUIDEBOT_LINK_FLARE;
	second_room = 4;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	second_room = 3;
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_flags[1] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
}

static void test_energy_center_recess_contact(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.trigger_is_pending = trigger_is_pending;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	view.wall_type_closed = 5;
	view.wall_type_overlay = 6;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.position_sensitive_wall = 1;
	/* Crossing 0 -> 3 opens the partition between 2 and 1. Only a
	 * shot from 3 can reach the switch in 1. The ship cannot enter
	 * the recess itself. That switch controls the 3 -> 4 gate. */
	fixture.child[0][0] = 3;
	fixture.child[3][2] = 0;
	fixture.wall[3][2] = 0;
	fixture.child[1][0] = -1;
	fixture.child[1][1] = 2;
	fixture.wall[1][1] = 2;
	fixture.child[2][0] = 1;
	fixture.child[2][1] = 3;
	fixture.wall[2][1] = fixture.wall[3][1] = -1;
	fixture.wall_shootable[0] = 0;
	fixture.wall_open[0] = 1;
	fixture.wall_type[0] = view.wall_type_open;
	fixture.wall_type[1] = view.wall_type_overlay;
	fixture.wall_type[2] = fixture.wall_type[3] = view.wall_type_closed;
	fixture.narrow_wall = 2;
	fixture.narrow_clearance = 1;
	fixture.trigger_link_count[0] = fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[0][0] = 2;
	fixture.trigger_link_segment[1][0] = 3;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.after_open = hit_recess;
	can_hit_after_open = opened_shot_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(opened_shot_calls == 1 && search.observed_trigger[0] && search.observed_trigger[1]);
	can_hit_after_open = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 4 && route.prerequisite.wall_num == 0);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER);
	assert(search.distance[1] < 0 && opened_shot_calls == 2 && search.remote.closer_links == 1);
	assert(search.remote.trials <= GUIDEBOT_SWITCH_TRIALS);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_link_count[0] = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	/* A paired contact removes both faces beside the firing room.
	 * A verified shot after removal can guide to the contact only. */
	fixture.trigger_link_segment[0][1] = 1;
	fixture.trigger_link_side[0][1] = 1;
	view.num_walls = FIXTURE_WALLS;
	fixture.wall_trigger[4] = -1;
	fixture.wall[1][1] = 4;
	fixture.wall_type[4] = view.wall_type_closed;
	level_metadata_route_step *prior = prepare_switch_pose(&search, &fixture, 2);
	PreparedSwitch.route_steps[2] = *prior;
	PreparedSwitch.route_step_count = 3;
	*prior = (level_metadata_route_step) { 0 };
	prior->kind = LEVEL_METADATA_ROUTE_TRIGGER;
	prior->activation_kind = LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER;
	search.prepared_reachable = adjacent_sweep;
	search.after_open = hit_after_open;
	can_hit_after_open = opened_shot_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	can_hit_after_open = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 0 && route.destination == 4);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER);
	assert(opened_shot_calls == 2 && search.distance[1] < 0 && search.remote_approach[1] <= 0);
	/* The return crossing closes the partition. Check the alternate
	 * shot before issuing the contact, then verify the new room and
	 * the live switch again when the partition is open. */
	prior->trigger_type = view.trigger_type_open_wall;
	search.return_shot = return_shot;
	return_visits = 0;
	return_result = -1;
	return_pose = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(return_visits == 1);
	return_result = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 0 && return_visits == 2);
	fixture.shootable_segment[2] = 1;
	fixture.detailed_geometry = 1;
	return_result = -1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.remote.return_blocker == 3);
	return_result = 2;
	return_pose = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	return_pose = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!search.remote.return_blocker && search.remote.laser_switch == 2);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.seg == 3 &&
	       route.prerequisite.activation_pos[0] == fixture.center_x[3]);
	fixture.shootable_segment[2] = 0;
	search.return_shot = NULL;
	fixture.detailed_geometry = 0;
	opened_shot_calls = 2;
	fixture.trigger_link_side[0][1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_link_side[0][1] = 1;
	prepared_switch_clear = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.prepared = NULL;
	search.prepared_reachable = NULL;
	search.after_open = hit_recess;
	view.num_walls = TEST_WALLS;
	fixture.wall[1][1] = 2;
	fixture.trigger_link_segment[0][1] = fixture.trigger_link_side[0][1] = 0;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_pending[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.trigger_pending[0] = 0;
	fixture.wall_opening[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.wall_opening[2] = 0;
	fixture.child[1][2] = 4;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.child[1][2] = -1;
	fixture.wall_type[2] = view.wall_type_open;
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && opened_shot_calls == 2);
	fixture.shootable_segment[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.seg == 3 && route.prerequisite.wall_num == 1);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH && search.distance[1] < 0);

	/* Now only a reachable switch can reveal the panel in room 1.
	 * Both listed faces belong to the same partition. */
	fixture.shootable_segment[3] = 0;
	fixture.wall_type[2] = view.wall_type_closed;
	fixture.wall_open[2] = 0;
	fixture.wall_shootable[0] = 1;
	fixture.wall_type[0] = view.wall_type_overlay;
	view.trigger_type_illusory_wall = 13;
	fixture.trigger_type[0] = view.trigger_type_illusory_wall;
	fixture.trigger_link_count[0] = 2;
	fixture.trigger_link_segment[0][1] = 1;
	fixture.trigger_link_side[0][1] = 1;
	search.after_open = hit_through_partition;
	opened_shot_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 0 && route.destination == 4);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH);
	assert(search.distance[1] < 0 && search.remote.trials <= GUIDEBOT_SWITCH_TRIALS && opened_shot_calls == 1);
	assert(search.observed_trigger[0] && search.observed_trigger[1] && search.observed_wall[2]);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_pending[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID && search.waiting_for_opening);
	fixture.trigger_pending[0] = 0;
	fixture.trigger_link_segment[0][1] = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_link_segment[0][1] = 1;
	can_hit_after_open = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
}

static int remote_pair_hit(void *user, int room, const int from[3], int wall, unsigned char *observed)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	(void) from;
	(void) observed;
	assert(wall == 0 || wall == 1);
	assert(!(fixture->potentially_shootable_segment[room] & (1 << wall)));
	fixture->potentially_shootable_segment[room] |= 1 << wall;
	++fixture->wall_shootable_calls;
	return (wall == 0 && (room == 4 || (fixture->shootable_segment[4] && room == 30))) ||
	       (wall == 1 && room == (fixture->shootable_segment[3] ? 3 : 6));
}

static void test_energy_center_waits_for_remote_approach(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	fixture.num_segments = 7;
	for (int room = 0; room < fixture.num_segments; ++room) {
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			fixture.child[room][side] = -1;
			fixture.wall[room][side] = -1;
		}
	}
	level_metadata_scan_view view = make_view(&fixture);
	view.start_segment = 5;
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_pair_hit;
	fixture.special[6] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	/* Both switch rooms (0, 1) are inaccessible. The first gate
	 * (2 -> 6) needs a shot from room 4, behind the other gate
	 * (3 -> 4). That one has an immediate shot from room 3. */
	fixture.child[5][0] = 2;
	fixture.child[2][2] = 5;
	fixture.child[5][1] = 3;
	fixture.child[3][2] = 5;
	for (int wall = 0; wall < TEST_WALLS; ++wall) {
		const int other = wall == 2 ? 6 : wall + 1;
		fixture.child[wall][0] = other;
		fixture.child[other][1] = wall;
		fixture.wall[wall][0] = fixture.wall[other][1] = wall;
		fixture.wall_extra_flags[wall] = view.wall_flag_door_locked;
	}
	for (int trigger = 0; trigger < TEST_TRIGGERS; ++trigger) {
		fixture.trigger_link_count[trigger] = 1;
		fixture.trigger_link_segment[trigger][0] = trigger + 2;
	}
	guidebot_requested_route route;
	fixture.shootable_segment[3] = 1;
	/* Discovering the second gate first already works. */
	fixture.child[5][0] = 3;
	fixture.child[5][1] = 2;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 6 && route.prerequisite.trigger_num == 1);
	fixture.child[5][0] = 2;
	fixture.child[5][1] = 3;
	memset(fixture.potentially_shootable_segment, 0, sizeof(fixture.potentially_shootable_segment));
	fixture.wall_shootable_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 6 && route.has_prerequisite && route.prerequisite.trigger_num == 1);
	assert(route.prerequisite.seg == 3 && search.distance[0] < 0 && search.distance[1] < 0);
	assert(search.remote.sources == 2 && search.remote.trials == (unsigned) fixture.wall_shootable_calls);
	memset(fixture.potentially_shootable_segment, 0, sizeof(fixture.potentially_shootable_segment));
	fixture.wall_open[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.trigger_num == 0 && route.prerequisite.seg == 4);
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 6 && !search.remote.work);
	/* Making the second switch require room 6 closes the cycle.
	 * Neither room may be admitted by assuming the other shot. */
	memset(fixture.potentially_shootable_segment, 0, sizeof(fixture.potentially_shootable_segment));
	fixture.wall_open[2] = fixture.wall_open[3] = 0;
	fixture.shootable_segment[3] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.distance[4] < 0 && search.distance[6] < 0 && search.remote.sources == 2);

	/* A broad branch beside gate 2 can spend every trial before
	 * gate 3 opens. Keep room for the newly reachable approach to
	 * switch 0, even when switch 1 uses its prepared position. */
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index pickups = { by_room, 0, NULL, NULL, 0, 0, 0 };
	by_room[6] = 7;
	view.num_segments = fixture.num_segments = 42;
	for (int room = 7; room < view.num_segments; ++room) {
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			fixture.child[room][side] = -1;
			fixture.wall[room][side] = -1;
		}
		const int parent = room < 10 ? 2 : 7 + (room - 10) / 5;
		const int side = room < 10 ? room - 4 : 1 + (room - 10) % 5;
		fixture.child[room][0] = parent;
		fixture.child[parent][side] = room;
	}
	memset(fixture.potentially_shootable_segment, 0, sizeof(fixture.potentially_shootable_segment));
	fixture.shootable_segment[3] = 1;
	prepare_switch_pose(&search, &fixture, 3);
	assert(guidebot_find_indexed_object(&view, &pickups, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 6 && route.has_prerequisite && route.prerequisite.trigger_num == 1);
	assert(search.remote.trials <= GUIDEBOT_SWITCH_TRIALS && search.distance[4] >= 0);
	memset(fixture.potentially_shootable_segment, 0, sizeof(fixture.potentially_shootable_segment));
	fixture.shootable_segment[3] = 0;
	assert(guidebot_find_indexed_object(&view, &pickups, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.distance[4] < 0 && search.distance[6] < 0 && search.remote.trials <= GUIDEBOT_SWITCH_TRIALS);

	/* A miss on the prepared shot must not discard viable center
	 * candidates at the end of the broad branch. */
	memset(fixture.potentially_shootable_segment, 0, sizeof(fixture.potentially_shootable_segment));
	fixture.shootable_segment[4] = 1;
	assert(guidebot_find_indexed_object(&view, &pickups, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 6 && route.prerequisite.trigger_num == 0 && search.remote.trials <= GUIDEBOT_SWITCH_TRIALS);
}

static void test_energy_center_keyed_contact(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.wall_shootable[1] = 0;
	fixture.trigger_type[1] = view.trigger_type_open_wall;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 3;
	fixture.wall_extra_flags[3] = view.wall_flag_door_locked;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY);
	/* An alternate way to the other room does not operate the contact */
	fixture.child[0][2] = 2;
	fixture.child[2][3] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.trigger_num == 1 && route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PASS_THROUGH_TRIGGER);
	assert(route.prerequisite.switch_shot_quality == LEVEL_METADATA_SWITCH_SHOT_NONE);
	fixture.wall_open[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
}

static unsigned int center_transit(void *user, int segment, int entry_side)
{
	/* Entering through the short branch only permits a turn. The longer
	 * branch approaches the same room from the only side with a clear run. */
	certifier_fixture *fixture = (certifier_fixture *) user;
	++fixture->transit_calls;
	if (segment != 1)
		return 0;
	if (entry_side == 1)
		return 1u << 2;
	if (entry_side == 3 && fixture->explored[3])
		return 1u << 0;
	return 0;
}

static void test_energy_center_narrow_portal(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	guidebot_requested_route route;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.num_segments = 2;
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.side_is_narrow_portal = side_is_narrow_portal;
	view.segment_transit_mask = center_transit;
	fixture.special[1] = view.segment_special_fuelcen;
	fixture.wall[1][1] = 1;
	fixture.narrow_wall = 0;
	fixture.narrow_clearance = 1;
	fixture.wall_key[0] = view.wall_key_blue;
	view.initial_key_mask = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!fixture.transit_calls && !search.observed_wall[0] && !search.observed_wall[1]);

	/* Only the approached face is marked too narrow */
	view.start_segment = 1;
	fixture.special[1] = 0;
	fixture.special[0] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 0 && search.observed_wall[0] && search.observed_wall[1]);

	/* A fading wall warrants a wait only when the portal can admit us */
	view.start_segment = 0;
	fixture.special[0] = 0;
	fixture.special[1] = view.segment_special_fuelcen;
	fixture.wall_key[0] = view.wall_key_none;
	fixture.wall_type[0] = view.wall_type_illusion;
	fixture.wall_opening[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!fixture.transit_calls && !search.waiting_for_opening);
	view.side_is_narrow_portal = NULL;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(fixture.transit_calls == 1 && search.waiting_for_opening);
	assert(search.observed_wall[0] && search.observed_wall[1]);
}

static void test_energy_center_restricted_turns(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	guidebot_requested_route route;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.narrow_wall = 0;
	fixture.narrow_clearance = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.segment_transit_mask = center_transit;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.child[2][0] = -1;
	fixture.child[3][1] = 0;
	fixture.child[0][2] = 3;
	fixture.wall[0][2] = -1;
	fixture.wall[3][1] = -1;
	fixture.child[3][2] = 1;
	fixture.child[1][3] = 3;
	fixture.wall[3][2] = 0;
	fixture.wall[1][3] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.explored[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 2);
}

static int carrier_count(void *user, int object)
{
	(void) user;
	(void) object;
	return 1;
}

static int carrier_type(void *user, int object)
{
	(void) user;
	(void) object;
	return 2;
}

static int can_damage_wall(void *user, int wall)
{
	const certifier_fixture *fixture = (const certifier_fixture *) user;
	return !fixture->wall_open[wall] && !fixture->wall_restoring[wall];
}

typedef struct facility_collision_fixture {
	certifier_fixture mine;
	int transit_calls;
	int active, passes, declined, cancelled;
} facility_collision_fixture;

static int facility_collision_pass(void *user, int begin)
{
	facility_collision_fixture *state = (facility_collision_fixture *) user;
	assert(state->active != begin);
	if (begin && state->declined)
		return 0;
	state->active = begin;
	if (begin)
		++state->passes;
	return begin || !state->cancelled;
}

static unsigned int counted_transit(void *user, int segment, int entry)
{
	facility_collision_fixture *state = (facility_collision_fixture *) user;
	++state->transit_calls;
	return segment == 1 && entry == 1 && state->mine.explored[1] ? 1u : 0u;
}

typedef struct station_clock {
	facility_collision_fixture *state;
	unsigned int checks, per_us;
} station_clock;

static unsigned long long station_clock_us(void *user)
{
	station_clock *clock = (station_clock *) user;
	const unsigned int polls = clock->checks++;
	return (clock->per_us ? polls / clock->per_us : 0) + 3000u * clock->state->transit_calls;
}

static unsigned long long slow_station_clock_us(void *user)
{
	station_clock *clock = (station_clock *) user;
	return 2ull * clock->checks++;
}

static int station_test_clearance(void *user, int segment, int side)
{
	(void) user;
	return segment == 90 && side == 0 ? 1 : 100;
}

static unsigned int station_test_transit(void *user, int segment, int side)
{
	facility_collision_fixture *state = (facility_collision_fixture *) user;
	assert(state->active && segment == 91 && side == 1);
	++state->transit_calls;
	return (1u << LEVEL_METADATA_MAX_SIDES) - 1;
}

static void test_live_station_slice(void)
{
	static guidebot_goal_search search;
	static guidebot_transit_cache cache;
	facility_collision_fixture state = { 0 };
	initialize_benchmark_fixture(&state.mine);
	level_metadata_scan_view view = make_view(&state.mine);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.route_recovery_collision_budget = facility_collision_pass;
	state.mine.special[BENCHMARK_SEGMENTS - 1] = view.segment_special_fuelcen;
	search.transits = &cache;
	guidebot_requested_route route;
	station_clock clock = { &state, 0, 0 };

	/* No clock progress still cannot walk the full corridor. */
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges == 2048);
	guidebot_cancel_goal_search(&search);
	clock.per_us = 4;
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges >= 990 && search.evaluated_edges <= 1000);
	guidebot_cancel_goal_search(&search);
	clock.per_us = 1;
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges == 512);

	/* A slower device should yield before exhausting the work cap.
	 * Resume the same search without publishing an unfinished route. */
	guidebot_cancel_goal_search(&search);
	clock.checks = 0;
	route.destination = -1;
	assert(guidebot_find_live_station(&view, &search, &route, slow_station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges > 350 && search.evaluated_edges < 375);
	assert(route.destination == -1);
	const unsigned int edges = search.evaluated_edges;
	assert(guidebot_find_live_station(&view, &search, &route, slow_station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges > edges + 350 && search.evaluated_edges < edges + 375);
	for (int i = 0; i < 32 && route.destination < 0; ++i) {
		const int result = guidebot_find_live_station(&view, &search, &route, slow_station_clock_us, &clock);
		assert(result == (route.destination < 0 ? GUIDEBOT_ROUTE_CERTIFIER_PENDING : GUIDEBOT_ROUTE_CERTIFIER_VALID));
	}
	assert(route.destination == BENCHMARK_SEGMENTS - 1 && !route.has_prerequisite);
	assert(search.evaluated_edges == (BENCHMARK_SEGMENTS - 1) * LEVEL_METADATA_MAX_SIDES);

	/* An uncached entrance during extra room work waits for the next
	 * normal slice. Its expensive collision check consumes that slice. */
	guidebot_cancel_goal_search(&search);
	clock.per_us = 0;
	view.side_clearance_radius = station_test_clearance;
	view.segment_transit_mask = station_test_transit;
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges == 540 && !state.transit_calls);
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges == 541 && state.transit_calls == 1);
	guidebot_cancel_goal_search(&search);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges == 2048 && state.transit_calls == 1);
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(guidebot_find_live_station(&view, &search, &route, station_clock_us, &clock) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == BENCHMARK_SEGMENTS - 1 && !route.has_prerequisite);
	assert(search.evaluated_edges == (BENCHMARK_SEGMENTS - 1) * LEVEL_METADATA_MAX_SIDES);

	/* Diagnostic budgets that decline a separate collision pass cannot
	 * use cached results or the extra work allowance. */
	state.declined = 1;
	assert(guidebot_find_live_station(&view, &search, &route, NULL, NULL) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.evaluated_edges == 512 && state.transit_calls == 1);
}

static void test_requested_transit_cache(void)
{
	static guidebot_goal_search search;
	static guidebot_transit_cache cache;
	facility_collision_fixture state = { 0 };
	initialize_fixture(&state.mine);
	level_metadata_scan_view view = make_view(&state.mine);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.route_recovery_collision_budget = facility_collision_pass;
	view.segment_transit_mask = counted_transit;
	state.mine.special[2] = view.segment_special_fuelcen;
	state.mine.narrow_wall = 0;
	state.mine.narrow_clearance = 1;
	guidebot_requested_route route;
	search.transits = &cache;
	cache.num_segments = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	const int cold = state.transit_calls;
	assert(cold > 0);
	view.initial_key_mask = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(state.transit_calls == cold);
	// A wall change clears blocked rows, including cached zero masks.
	state.mine.explored[1] = 1;
	cache.num_segments = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(state.transit_calls > cold && route.destination == 2);
	const int open = state.transit_calls;
	view.initial_key_mask = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(state.transit_calls == open);
	view.passage_radius = view.navigator_radius + 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(state.transit_calls > open);
	state.declined = 1;
	state.mine.explored[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	state.declined = 0;
	/* Interrupt a complete pass after reading a previously open entry. */
	state.cancelled = 1;
	assert(guidebot_find_facility(&view, 7, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!cache.num_segments && !search.phase);
	state.cancelled = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
}

static int facility_live_check(void *user, int segment, const int position[3], int wall)
{
	facility_collision_fixture *state = (facility_collision_fixture *) user;
	/* The outer pass has no checks left. Only a separate pass can see the wall. */
	return state->active && wall_shootable_from_position(user, segment, position, wall);
}

static void test_facility_collision_pass(void)
{
	static guidebot_goal_search search;
	facility_collision_fixture state = { 0 };
	initialize_fixture(&state.mine);
	level_metadata_scan_view view = make_view(&state.mine);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_type_blastable = 4;
	view.wall_can_be_damaged = can_damage_wall;
	view.wall_shootable_from_live_pose = facility_live_check;
	view.route_recovery_collision_budget = facility_collision_pass;
	state.mine.special[2] = view.segment_special_fuelcen;
	state.mine.detailed_geometry = 1;
	state.mine.wall_type[1] = view.wall_type_blastable;
	guidebot_requested_route route;
	guidebot_route_certifier_budget one = { 0 };
	one.work_limit = 1;
	assert(guidebot_find_facility(&view, 7, &search, &route, &one) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(!state.active && state.passes == 1);
	state.cancelled = 1;
	assert(guidebot_find_facility(&view, 7, &search, &route, &one) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!state.active && !search.phase && state.passes == 2);
	state.cancelled = 0;
	state.declined = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!state.active && state.passes == 2);
	state.declined = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!state.active && state.passes > 2 && route.has_prerequisite);
	assert(route.destination == 2 && route.prerequisite.wall_num == 1);
}

static int recess_room, recess_calls;
static int test_recess_shot(int wall, int cover, unsigned char *observed, int position[3], int aim[3])
{
	assert(cover < 0);
	position[0] = 100;
	aim[0] = 76543;
	assert(wall == 1);
	++recess_calls;
	observed[3] = 1;
	return recess_room;
}

static void test_energy_center_recess_shot(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.wall_clip[1] = view.wall_clip_hidden;
	fixture.wall_trigger[1] = -1;
	fixture.wall_shootable[1] = 0;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.recess_shot = test_recess_shot;
	/* Blocked, on the far side, or in the rejected center itself. */
	for (recess_room = -1; recess_room <= 2; ++recess_room) {
		if (!recess_room)
			continue;
		recess_calls = 0;
		assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
		assert(search.observed_wall[3] && recess_calls == 1 && guidebot_goal_missed_face(&search, 1));
	}
	recess_room = 0;
	recess_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 1 && route.prerequisite.seg == 0);
	assert(route.prerequisite.side == -1 && route.prerequisite.path_terminal_segment == 0);
	assert(route.prerequisite.activation_pos[0] == fixture.center_x[0] && route.prerequisite.aim_pos[0] == 76543 && route.prerequisite.label_pos[0] == 76543);
	assert(guidebot_goal_switch_position(&search, 1, 0)[0] == fixture.center_x[0]);
	assert(recess_calls == 1 && !guidebot_goal_missed_face(&search, 1));
	fixture.wall_shootable[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.seg == 1 && route.prerequisite.side == 0 && !guidebot_goal_switch_position(&search, 1, 0));
	fixture.wall_shootable[1] = 0;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_extra_flags[1] = 0;
	view.trigger_type_open_door = 42;
	view.trigger_type_exit = 43;
	view.trigger_type_toggle_door = -7;
	fixture.wall_trigger[1] = view.num_triggers;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_trigger[1] = 0;
	fixture.trigger_type[0] = view.trigger_type_exit;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_type[0] = view.trigger_type_open_door;
	fixture.position_sensitive_wall = 1;
	fixture.shootable_segment[1] = 0;
	fixture.wall_shootable[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(recess_calls == 1);
	fixture.wall_shootable[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.seg == 0 && route.prerequisite.wall_num == 1 && route.prerequisite.side == -1);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR);
	assert(route.prerequisite.trigger_num < 0 && recess_calls == 2);
	fixture.trigger_type[0] = view.trigger_type_toggle_door;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.trigger_num < 0 && route.prerequisite.seg == 0 && recess_calls == 3);
	fixture.wall_trigger[1] = -1;
	view.wall_type_blastable = 4;
	view.wall_can_be_damaged = can_damage_wall;
	fixture.wall_type[1] = view.wall_type_blastable;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL);
	assert(route.prerequisite.seg == 0 && route.prerequisite.wall_num == 1 && recess_calls == 4);
	fixture.wall_trigger[1] = 0;
	view.trigger_type_matcen = 44;
	fixture.trigger_type[0] = view.trigger_type_exit;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_type[0] = view.trigger_type_matcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL);
	assert(route.prerequisite.trigger_num < 0 && route.prerequisite.seg == 0 && recess_calls == 5);

	/* A one-sided closing contact leaves a station on this side usable. */
	fixture.trigger_type[0] = view.trigger_type_close_wall;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 3;
	fixture.trigger_link_side[0][0] = 0;
	fixture.wall_open[2] = fixture.wall_open[3] = 1;
	fixture.wall[4][1] = -1;
	fixture.special[2] = 0;
	fixture.special[3] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 3 && route.prerequisite.seg == 0 && route.prerequisite.wall_num == 1);
	assert(search.observed_wall[3] && search.observed_trigger[0]);
	fixture.special[3] = 0;
	fixture.special[4] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	/* Reversing the authored closure must block the same passage. */
	fixture.trigger_link_segment[0][0] = 4;
	fixture.trigger_link_side[0][0] = 1;
	fixture.wall[3][0] = -1;
	fixture.wall[4][1] = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	/* Changing the contact to a producer leaves the far side accessible. */
	fixture.trigger_type[0] = view.trigger_type_matcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.prerequisite.wall_num == 1);
}

static int recess_hit, expected_cover;
static int test_covered_shot(int wall, int cover, unsigned char *observed, int position[3], int aim[3])
{
	assert(wall == 2 && observed[wall]);
	position[0] = 126;
	position[1] = 16;
	aim[0] = 54321;
	return recess_hit && cover == expected_cover ? 1 : -1;
}

static void test_energy_center_covered_recess(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.trigger_is_pending = trigger_is_pending;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.wall_can_be_damaged = can_damage_wall;
	view.wall_type_closed = 5;
	fixture.special[3] = view.segment_special_fuelcen;
	/* Cross 0 to open 1. From room 1 the player can then break
	 * the wall in room 2 without squeezing into the recess. */
	fixture.wall_open[0] = 1;
	fixture.wall_type[0] = view.wall_type_open;
	fixture.wall_shootable[0] = 0;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	fixture.wall[2][1] = 3;
	fixture.wall_type[1] = fixture.wall_type[3] = view.wall_type_closed;
	fixture.wall_type[2] = view.wall_type_blastable;
	fixture.wall_trigger[1] = fixture.wall_trigger[2] = fixture.wall_trigger[3] = -1;
	fixture.wall_shootable[2] = 0;
	search.recess_shot = test_covered_shot;
	guidebot_requested_route route;
	expected_cover = 1;
	recess_hit = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	recess_hit = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 3 && route.prerequisite.wall_num == 0);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_FLY_THROUGH_TRIGGER);
	assert(search.observed_wall[1] && search.observed_wall[3] && search.recess_trials == 1);
	fixture.trigger_flags[0] = view.trigger_flag_disabled;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_flags[0] = 0;
	fixture.trigger_pending[0] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_pending[0] = 0;
	fixture.wall_type[3] = view.wall_type_open;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	expected_cover = -1;
	fixture.wall_type[1] = view.wall_type_open;
	fixture.wall_open[1] = fixture.wall_open[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 2 && route.prerequisite.seg == 1);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL);
	assert(route.prerequisite.aim_pos[0] == 54321);
	assert(route.prerequisite.activation_pos_valid && route.prerequisite.activation_pos[0] == 126 && route.prerequisite.activation_pos[1] == 16);
	const int *position = guidebot_goal_switch_position(&search, 2, 1);
	assert(position && position[0] == 126 && position[1] == 16);
}

static int alcove_calls, alcove_stop;

static int test_alcove_shot(int room, int source, int door, int check, const int *entry, unsigned char *observed)
{
	assert(!entry);
	assert(room == 2 && source == 1 && door == 2 && observed[door]);
	assert(check == alcove_calls);
	++alcove_calls;
	return check != alcove_stop;
}

static int alcove_entry_ok;

static int test_alcove_entrance(int door, int cover, unsigned char *observed, int position[3], int aim[3])
{
	assert(cover < 0);
	position[0] = 100;
	(void) aim;
	assert(door == 2 && observed[door]);
	return 0;
}

static int test_alcove_entry(void *user, int room, int side, int position[3], unsigned char *observed)
{
	certifier_fixture *fixture = (certifier_fixture *) user;
	if (room != 2 || side != 1 || fixture->child[room][side] != 0)
		return 0;
	position[0] = fixture->center_x[room];
	position[1] = 17;
	position[2] = -8;
	observed[2] = 1;
	return alcove_entry_ok;
}

static int test_offset_alcove(int room, int source, int door, int check, const int *entry, unsigned char *observed)
{
	assert(room == 0 && source == 1 && door == 2 && observed[door]);
	if (!entry)
		return 0;
	assert(entry[1] == 17 && entry[2] == -8 && check == alcove_calls);
	++alcove_calls;
	return check != alcove_stop;
}

static void test_energy_center_alcove(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.live_switch_center_hit = remote_switch_hit;
	view.wall_type_closed = 5;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.position_sensitive_wall = 1;
	fixture.narrow_wall = -2;
	/* Start 0 leads to room 2. The switch in its hidden alcove 1
	 * controls station gate 3 -> 4. No key or remote trigger operates
	 * the entrance itself. */
	fixture.child[0][0] = 2;
	fixture.child[2][1] = 0;
	fixture.wall[2][1] = 0;
	fixture.wall_open[0] = 1;
	fixture.wall_trigger[0] = -1;
	fixture.child[1][0] = -1;
	fixture.child[2][0] = 1;
	fixture.child[1][1] = 2;
	fixture.wall[1][1] = 2;
	fixture.child[2][2] = 3;
	fixture.child[3][1] = 2;
	fixture.wall[3][1] = -1;
	fixture.wall_clip[2] = view.wall_clip_hidden;
	fixture.wall_type[3] = view.wall_type_closed;
	fixture.trigger_link_count[1] = 1;
	fixture.trigger_link_segment[1][0] = 3;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.distance[1] >= 0 && search.distance[4] < 0);
	search.alcove_shot = test_alcove_shot;
	for (alcove_stop = GUIDEBOT_ALCOVE_BLOCKER; alcove_stop <= GUIDEBOT_ALCOVE_EMITTER; ++alcove_stop) {
		alcove_calls = 0;
		assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
		assert(alcove_calls == alcove_stop + 1 && search.remote.alcove_trials == 1);
	}
	alcove_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.prerequisite.wall_num == 2 && alcove_calls == 4);
	assert(!search.remote.stance_count && search.remote_approach[1] <= 0);
	/* The approach may itself have an earlier action. */
	fixture.wall_open[0] = 0;
	fixture.wall_clip[0] = view.wall_clip_hidden;
	alcove_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.prerequisite.wall_num == 0 && alcove_calls == 4);
	fixture.wall_open[0] = 1;
	/* Cancel and reject a door that is no longer actionable mid-check. */
	guidebot_route_certifier_budget slice = { 0 };
	slice.work_limit = 1;
	alcove_calls = 0;
	for (int i = 0; i < 200 && !search.remote.alcove_check; ++i)
		assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(alcove_calls == 1 && search.remote.alcove_check == GUIDEBOT_ALCOVE_DOOR);
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	assert(guidebot_find_facility(&view, 7, &search, &route, &slice) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(alcove_calls == 1 && !search.remote.alcove_check);
	guidebot_cancel_goal_search(&search);
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_extra_flags[2] = 0;
	fixture.wall_key[2] = view.wall_key_blue;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_key[2] = view.wall_key_none;
	view.trigger_is_pending = trigger_is_pending;
	fixture.trigger_pending[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.trigger_pending[1] = 0;
	/* Only the entrance has a door shot. To see the switch, the
	 * player must fit just inside room 2 through that same opening. */
	fixture.wall_shootable[2] = 0;
	fixture.detailed_shootable_segment = -1;
	search.recess_shot = test_alcove_entrance;
	search.alcove_shot = test_offset_alcove;
	view.live_switch_entry_pose = test_alcove_entry;
	alcove_calls = alcove_entry_ok = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(!alcove_calls);
	alcove_entry_ok = 1;
	for (alcove_stop = GUIDEBOT_ALCOVE_BLOCKER; alcove_stop <= GUIDEBOT_ALCOVE_EMITTER; ++alcove_stop) {
		alcove_calls = 0;
		assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
		assert(alcove_calls == alcove_stop + 1);
	}
	alcove_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 2 && route.prerequisite.seg == 0 && alcove_calls == 4);
	assert(!guidebot_goal_switch_position(&search, 1, 2));
	search.alcove_shot = test_alcove_shot;
	search.recess_shot = NULL;
	view.live_switch_entry_pose = NULL;
	fixture.wall_shootable[2] = 1;
	alcove_calls = 1;
	/* After the door opens only a fresh live hit can activate guidance. */
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.shootable_segment[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.seg == 2 && alcove_calls == 1);
}

static void test_energy_center_hidden_door(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[3] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.wall_clip[1] = fixture.wall_clip[2] = view.wall_clip_hidden;
	guidebot_requested_route route;
	assert(!guidebot_route_side_passable_current(&view, 1, 0));
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.destination == 3);
	assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_HIDDEN_DOOR);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_OPEN_HIDDEN_DOOR);
	assert(route.prerequisite.wall_num == 1 && route.prerequisite.seg == 1 && route.prerequisite.side == 0);
	assert(route.prerequisite.activation_pos_valid && route.prerequisite.aim_pos_valid && route.prerequisite.label_pos_valid);
	assert(search.observed_wall[1] && search.observed_exploration[1] && search.observed_exploration[2]);
	assert(!guidebot_route_side_passable_current(&view, 1, 0));
	fixture.wall_open[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 2);
	fixture.explored[2] = fixture.explored[3] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
	fixture.wall_open[1] = 0;
	fixture.wall_extra_flags[1] = view.wall_flag_door_locked;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_extra_flags[1] = 0;
	assert(!guidebot_goal_missed_face(&search, 1)); /* Locked */
	/* A non-flyable closing door may still have a transparent center. */
	fixture.wall_shootable[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(guidebot_goal_missed_face(&search, 1));
	assert(!guidebot_goal_missed_face(&search, 2));
	assert(!guidebot_goal_missed_face(&search, -1));
	assert(!guidebot_goal_missed_face(&search, LEVEL_METADATA_MAX_WALLS));
	fixture.wall_shootable[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.wall_num == 1);
	assert(!guidebot_goal_missed_face(&search, 1));
	fixture.wall_key[1] = view.wall_key_gold;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_GOLD;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
	/* Some secret doors have zero on one face and KEY_NONE on the other. */
	view.wall_key_none = 8;
	fixture.wall_key[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && route.has_prerequisite);
	assert(route.prerequisite.wall_num == 1);
}

static void test_energy_center_breakable_wall(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.wall_type_blastable = 4;
	view.wall_can_be_damaged = can_damage_wall;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.wall_type[1] = view.wall_type_blastable;
	fixture.wall_key[3] = view.wall_key_gold;
	view.obj_type_robot = 4;
	view.object_contains_count = carrier_count;
	view.object_contains_type = carrier_type;
	view.object_contains_id = object_id;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 2;
	fixture.object_id = view.powerup_key_gold;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.kind == LEVEL_METADATA_ROUTE_BLASTABLE_WALL);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_BLASTABLE_WALL);
	assert(route.prerequisite.seg == 1 && route.prerequisite.wall_num == 1 && route.prerequisite.side == 0);
	assert(route.prerequisite.key_index == -1 && route.prerequisite.trigger_num == -1);
	assert(route.prerequisite.aim_pos_valid && route.prerequisite.label_pos_valid && search.observed_wall[1]);
	assert(fixture.wall_shootable_calls == 1);
	fixture.wall_restoring[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_restoring[1] = 0;
	fixture.wall_shootable[1] = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_shootable[1] = 1;
	fixture.wall_type[1] = 5;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_type[1] = view.wall_type_blastable;
	fixture.wall_open[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_GOLD;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
	/* A direct station must not cause a collision check at a blocked branch. */
	fixture.wall_open[1] = 0;
	fixture.special[1] = view.segment_special_fuelcen;
	fixture.wall_shootable_calls = 0;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
	assert(route.destination == 1 && fixture.wall_shootable_calls == 0);
}

static int companion_entry(void *user, int room, int side)
{
	return wall_num(user, room, side) == 1 ? LEVEL_METADATA_ENTRY_CLOSED : LEVEL_METADATA_ENTRY_NORMAL;
}

static int player_entry(void *user, int room, int side)
{
	return wall_num(user, room, side) == 1 ? LEVEL_METADATA_ENTRY_KEYED : LEVEL_METADATA_ENTRY_NORMAL;
}

static void test_energy_center_waits_for_cloak(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.next_linked_trigger_wall = center_opener;
	view.wall_trigger = wall_trigger;
	view.wall_shootable_from_live_pose = wall_shootable_from_position;
	view.side_entry_rule = companion_entry;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.detailed_geometry = 1;
	fixture.wall_type[1] = 5;
	fixture.trigger_link_count[0] = 1;
	fixture.trigger_link_segment[0][0] = 1;
	guidebot_requested_route route;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.trigger_num == 0);

	/* A fading wall is still closed at first, then transparent, then open.
	 * The player already triggered it. Do not offer the same switch again. */
	fixture.wall_opening[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.waiting_for_opening && search.observed_wall[1] && search.distance[2] < 0);
	fixture.special[1] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 1);
	fixture.special[1] = 0;
	view.side_entry_rule = NULL;
	fixture.wall_type[1] = 6;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.waiting_for_opening && search.observed_wall[1] && search.distance[2] < 0);
	fixture.wall_opening[1] = 0;
	fixture.wall_type[1] = view.wall_type_open;
	fixture.wall_open[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 2 && !search.waiting_for_opening);

	/* Ordinary doors still admit strategic plans while opening. */
	fixture.wall_open[1] = 0;
	fixture.wall_type[1] = view.wall_type_door;
	fixture.wall_opening[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(!route.has_prerequisite && route.destination == 2 && !search.waiting_for_opening);
}

static void test_player_only_energy_passage(void)
{
	static guidebot_goal_search search;
	static guidebot_route_certifier_workspace workspace;
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.side_entry_rule = companion_entry;
	view.wall_type_closed = 4;
	fixture.special[2] = view.segment_special_fuelcen;
	fixture.wall_open[0] = 1;
	fixture.wall_type[1] = view.wall_type_closed;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	/* Keep the fallback by distance closer to the start than to the gate */
	fixture.center_x[1] = 1000;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	view.player_side_entry_rule = player_entry;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && route.has_prerequisite && route.prerequisite.key_index == 0);
	assert(!guidebot_route_side_progress_reachable_current(&view, 1, 0));
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && !route.has_prerequisite);
	assert(guidebot_route_side_progress_reachable_current(&view, 1, 0));
	assert(!guidebot_route_side_passable_current(&view, 1, 0));
	assert(guidebot_route_best_physical_frontier(&view, 0, 2, 10, -1, -1, -1, -1, &workspace) == 1);
	assert(workspace.strategic_distance[0] == 2 && workspace.physical_distance[2] < 0);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_RED;
	assert(!guidebot_route_side_progress_reachable_current(&view, 1, 0));
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.has_prerequisite && route.prerequisite.key_index == 0);
}

static int candidate_reads;
static int live_candidate(void *user, int index)
{
	const certifier_fixture *fixture = user;
	++candidate_reads;
	return !fixture->object_dead && index == 1 ? 0 : -1;
}

static int supply_candidate(void *user, int index)
{
	(void) user;
	++candidate_reads;
	return index + 1;
}

static int supply_room(void *user, int object)
{
	(void) user;
	return object == 1 ? 1 : 0;
}

static int supply_type(void *user, int object)
{
	return object ? 4 : object_type(user, object);
}

static int repair_room;
static int requested_repair_room(int room)
{
	return room == repair_room;
}

static void test_hostage_at_portal(void)
{
	static guidebot_goal_search search;
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index goals = { by_room, 0, NULL, NULL, 0, 0, 0 };
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	fixture.wall[0][0] = fixture.wall[1][1] = -1;
	fixture.narrow_wall = -1;
	fixture.narrow_clearance = 1;
	by_room[1] = 7;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	search.reach_hostage = touch_hostage;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 1 && route.destination_object == 6 && !route.has_prerequisite);
	assert(search.distance[1] < 0 && search.distance[2] < 0 && search.rescue_trials == 1);
	by_room[1] = 8;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	by_room[1] = 7;
	fixture.wall[1][1] = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.rescue_trials == 0);
}

static void test_indexed_object_destination(void)
{
	static guidebot_goal_search search;
	static unsigned short by_room[LEVEL_METADATA_MAX_SEGMENTS];
	guidebot_object_index goals = { by_room, 2, live_candidate, NULL, 0, 0, 0 };
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = NULL;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	fixture.wall[1][1] = 1;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.hard_blocked[1] = 1;
	by_room[1] = LEVEL_METADATA_MAX_OBJECTS;
	guidebot_route_certifier_budget budget = { 0 };
	budget.work_limit = 1;
	assert(guidebot_find_indexed_object(&view, NULL, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	int status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
	for (int slice = 0; slice < 128 && status == GUIDEBOT_ROUTE_CERTIFIER_PENDING; ++slice)
		status = guidebot_find_indexed_object(&view, &goals, &search, &route, &budget);
	assert(status == GUIDEBOT_ROUTE_CERTIFIER_VALID && route.destination == 1 && route.has_prerequisite);
	assert(route.destination_object == LEVEL_METADATA_MAX_OBJECTS - 1 && candidate_reads == 0);
	assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY && route.prerequisite.key_index == 0);
	/* Both items require a key. Keep the item beyond the first
	 * room across budget slices, then lose that approach and
	 * fall back without issuing a new order. */
	{
		certifier_fixture held = fixture;
		held.wall[1][0] = held.wall[2][1] = -1;
		level_metadata_scan_view current = make_view(&held);
		guidebot_object_index supplies = { by_room, 0, NULL, NULL, 0, 0, 7 };
		by_room[2] = 7;
		int result = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		for (int slice = 0; slice < 128 && result == GUIDEBOT_ROUTE_CERTIFIER_PENDING; ++slice)
			result = guidebot_find_indexed_object(&current, &supplies, &search, &route, &budget);
		assert(result == GUIDEBOT_ROUTE_CERTIFIER_VALID && route.has_prerequisite &&
		       route.destination == 2 && route.destination_object == 6);
		held.child[1][0] = held.child[2][1] = -1;
		assert(guidebot_find_indexed_object(&current, &supplies, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
		assert(route.has_prerequisite && route.destination == 1 && route.destination_object == LEVEL_METADATA_MAX_OBJECTS - 1);
		by_room[0] = 3;
		assert(guidebot_find_indexed_object(&current, &supplies, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
		assert(!route.has_prerequisite && route.destination == 0 && route.destination_object == 2);
		by_room[0] = by_room[2] = 0;
	}
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	guidebot_cancel_goal_search(&search);
	by_room[0] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 0 && !route.has_prerequisite && !search.examined_objects);
	by_room[0] = by_room[1] = 0;
	/* Defer the moving owner until the graph is complete. One candidate
	 * consumes one unit, and the final lookup sees its latest position. */
	fixture.object_segment = -1;
	for (int slice = 0; slice < 128 && !candidate_reads; ++slice)
		assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(candidate_reads == 1);
	const unsigned int edges = search.evaluated_edges;
	fixture.object_segment = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(candidate_reads == 2 && search.evaluated_edges == edges && route.destination_object == 0 && route.destination == 0);
	fixture.object_dead = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	goals.carrier_count = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);

	/* A moving owner can come within reach before a fading wall opens. */
	initialize_fixture(&fixture);
	goals.carrier_count = 2;
	fixture.wall_type[1] = 5;
	fixture.wall_opening[1] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.waiting_for_opening && search.distance[2] < 0);
	fixture.object_segment = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 1 && route.destination_object == 0 && !route.has_prerequisite);
	/* An XL station in the starting room does not supersede a loose
	 * pickup behind a key, or the carrier checked after room expansion. */
	initialize_fixture(&fixture);
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 0;
	fixture.wall[1][1] = 1;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.hard_blocked[1] = 1;
	repair_room = 0;
	goals.fallback = requested_repair_room;
	by_room[1] = 1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.fallback_room == 0 && route.destination == 1 && route.destination_object == 0 && route.has_prerequisite);
	by_room[1] = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(search.fallback_room == 0 && route.destination_object == 0);
	const unsigned int all_edges = search.evaluated_edges;
	goals.carrier_count = 0;
	repair_room = 1;
	status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
	for (int slice = 0; slice < 128 && status == GUIDEBOT_ROUTE_CERTIFIER_PENDING; ++slice) {
		const unsigned int previous = slice ? search.evaluated_edges : 0;
		status = guidebot_find_indexed_object(&view, &goals, &search, &route, &budget);
		assert(search.evaluated_edges <= previous + 1);
	}
	assert(status == GUIDEBOT_ROUTE_CERTIFIER_VALID && search.evaluated_edges == all_edges);
	assert(route.destination == 1 && route.destination_object == -1 && route.has_prerequisite);
	assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY && route.prerequisite.key_index == 0);
	/* The first slice remembers an available repair. Cancellation or
	 * withdrawal before publication must never revive that destination. */
	repair_room = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	assert(search.fallback_room == 0);
	repair_room = -1;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	repair_room = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, &budget) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	guidebot_cancel_goal_search(&search);
	assert(search.fallback_room < 0);
	goals.fallback = NULL;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	assert(search.fallback_room < 0);

	/* The first owner needs the blue key. Finish checking direct owners
	 * before issuing that detour, even with a one-unit update budget. */
	fixture.required_countdown_objects = 3;
	view.object_segment = supply_room;
	view.object_type = supply_type;
	view.obj_type_robot = 4;
	goals.fallback = NULL;
	goals.carrier_object = supply_candidate;
	for (int missing = 0; missing < 2; ++missing) {
		goals.carrier_count = missing ? 1 : 2;
		candidate_reads = 0;
		status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
		for (int slice = 0; slice < 128 && status == GUIDEBOT_ROUTE_CERTIFIER_PENDING; ++slice) {
			const int reads = candidate_reads;
			status = guidebot_find_indexed_object(&view, &goals, &search, &route, &budget);
			assert(candidate_reads <= reads + 1);
		}
		assert(status == GUIDEBOT_ROUTE_CERTIFIER_VALID);
		assert(route.destination_object == (missing ? 1 : 2));
		assert(route.has_prerequisite == missing);
		if (missing)
			assert(route.prerequisite.kind == LEVEL_METADATA_ROUTE_KEY && route.prerequisite.key_index == 0);
	}
	/* An available carrier in the starting room saves a trip for a
	 * locked pickup. A direct loose item still wins without a scan. */
	goals.prefer_direct_carrier = 1;
	goals.carrier_count = 2;
	by_room[1] = 1;
	candidate_reads = 0;
	status = GUIDEBOT_ROUTE_CERTIFIER_PENDING;
	for (int slice = 0; slice < 128 && status == GUIDEBOT_ROUTE_CERTIFIER_PENDING; ++slice) {
		const int reads = candidate_reads;
		status = guidebot_find_indexed_object(&view, &goals, &search, &route, &budget);
		assert(candidate_reads <= reads + 1);
	}
	assert(status == GUIDEBOT_ROUTE_CERTIFIER_VALID && candidate_reads == 2);
	assert(route.destination_object == 2 && !route.has_prerequisite);
	goals.carrier_count = 1;
	candidate_reads = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 1 && route.destination_object == 0 && route.has_prerequisite && candidate_reads == 1);
	by_room[0] = 1;
	candidate_reads = 0;
	assert(guidebot_find_indexed_object(&view, &goals, &search, &route, NULL) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination_object == 0 && !route.has_prerequisite && !candidate_reads);
}

static void test_energy_center_key_frontier(void)
{
	static guidebot_goal_search search;
	guidebot_requested_route route;
	certifier_fixture fixture;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	view.obj_type_robot = 4;
	view.object_contains_count = carrier_count;
	view.object_contains_type = carrier_type;
	view.object_contains_id = object_id;
	fixture.object_type = view.obj_type_robot;
	fixture.object_segment = 0;
	fixture.object_id = view.powerup_key_blue;
	fixture.special[1] = view.segment_special_fuelcen;
	fixture.wall[1][1] = 1;
	fixture.wall_key[1] = view.wall_key_blue;
	fixture.hard_blocked[1] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 1 && route.has_prerequisite && route.prerequisite.seg == 0);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_DESTROY_KEY_CARRIER);
	assert(search.observed_wall[0] && search.observed_wall[1]);
	fixture.wall_extra_flags[0] = view.wall_flag_door_locked;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_extra_flags[0] = 0;
	fixture.object_type = view.obj_type_powerup;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY);

	/* Repeated doors of one color need a single release of the key frontier */
	view.num_segments = fixture.num_segments = BENCHMARK_SEGMENTS;
	fixture.special[1] = 0;
	fixture.special[BENCHMARK_SEGMENTS - 1] = view.segment_special_fuelcen;
	for (int i = 0; i < BENCHMARK_SEGMENTS; ++i) {
		for (int side = 0; side < LEVEL_METADATA_MAX_SIDES; ++side) {
			fixture.child[i][side] = -1;
			fixture.wall[i][side] = -1;
		}
		if (i > 0) {
			fixture.child[i][1] = i - 1;
			fixture.wall[i][1] = 1;
			fixture.child[i - 1][0] = i;
			fixture.wall[i - 1][0] = 1;
		}
	}
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == BENCHMARK_SEGMENTS - 1 && route.has_prerequisite && route.prerequisite.key_index == 0);
	assert(search.examined_doors == 1 && search.examined_objects == 1);
}

static void test_energy_center_dependencies(void)
{
	static guidebot_goal_search search;
	certifier_fixture fixture;
	guidebot_requested_route route;
	initialize_fixture(&fixture);
	level_metadata_scan_view view = make_view(&fixture);
	view.segment_special = segment_special;
	view.segment_special_fuelcen = 7;
	fixture.special[4] = view.segment_special_fuelcen;
	fixture.wall_key[2] = view.wall_key_blue;
	fixture.object_type = view.obj_type_powerup;
	fixture.object_id = view.powerup_key_blue;
	fixture.object_segment = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && route.has_prerequisite);
	assert(route.prerequisite.activation_kind == LEVEL_METADATA_ROUTE_ACTIVATION_PICKUP_KEY);
	assert(route.prerequisite.key_index == 0 && route.prerequisite.seg == 1 && route.prerequisite.key_carrier_objnum == 0);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 4 && !route.has_prerequisite && !search.examined_objects);
	view.initial_key_mask = 0;
	fixture.object_segment = 3;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.object_segment = 1;
	fixture.object_dead = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.object_dead = 0;
	fixture.wall_extra_flags[2] = view.wall_flag_door_locked;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_INVALID);
	fixture.wall_extra_flags[2] = 0;
	fixture.wall_open[2] = 1;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
	fixture.wall_open[2] = 0;
	fixture.special[2] = view.segment_special_fuelcen;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID);
	assert(route.destination == 2 && !route.has_prerequisite && !search.examined_objects);
	fixture.special[2] = 0;
	guidebot_route_certifier_budget one = { 0 };
	one.work_limit = 1;
	assert(guidebot_find_facility(&view, 7, &search, &route, &one) == GUIDEBOT_ROUTE_CERTIFIER_PENDING);
	view.initial_key_mask = LEVEL_METADATA_KEY_MASK_BLUE;
	assert(search_for_center(&view, &search, &route) == GUIDEBOT_ROUTE_CERTIFIER_VALID && !route.has_prerequisite);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--benchmark"))
		return run_benchmarks();
	test_energy_center_dependencies();
	test_energy_center_recess_shot();
	test_energy_center_covered_recess();
	test_energy_center_alcove();
	test_energy_center_hidden_door();
	test_energy_center_breakable_wall();
	test_facility_collision_pass();
	test_energy_center_reversed_door();
	test_supply_guided_reverse_door();
	test_hostage_guided_reverse_door();
	test_hostage_stock_door();
	test_energy_center_one_way_door();
	test_two_linked_doors();
	test_covered_launch();
	test_energy_center_prepared_shot();
	test_energy_center_reactor_link();
	test_hostage_boss_countdown_link();
	test_energy_center_switch_chain();
	test_energy_center_keyed_switch_door();
	test_energy_center_illusory_wall();
	test_energy_center_master_opening();
	test_energy_center_rebound();
	test_energy_center_remote_switch();
	test_energy_center_restore_switch();
	test_energy_center_remote_switch_prerequisite();
	test_energy_center_robot_unlock();
	test_energy_center_robot_and_teleport();
	test_energy_center_switch_partition();
	test_switch_behind_hidden_door();
	test_linked_panels();
	test_energy_center_recess_contact();
	test_energy_center_waits_for_remote_approach();
	test_energy_center_keyed_contact();
	test_energy_center_waits_for_cloak();
	test_player_only_energy_passage();
	test_energy_center_key_frontier();
	test_hostage_at_portal();
	test_indexed_object_destination();
	test_energy_center_restricted_turns();
	test_live_station_slice();
	test_requested_transit_cache();
	test_energy_center_narrow_portal();
	test_exhausted_plan_preserves_decision_status();
	test_compiled_selector_never_restores_collected_key();
	test_compiled_selector_blocks_removed_switch_surface();
	test_compiled_selector_waits_for_restoring_switch();
	test_compiled_selector_restores_removed_switch_surface();
	test_one_shot_close_trigger_stays_complete_after_reopen();
	test_compiled_selector_rebinds_moving_key_object();
	test_compiled_selector_stops_at_reachable_key();
	test_compiled_selector_preserves_reactor_firing_segment();
	test_compiled_selector_chooses_reachable_switch_guidance();
	test_reflected_switch_requirements();
	test_switch_behind_its_own_gate();
	test_compiled_approximate_pose_observes_live_door();
	test_compiled_selector_recovers_access_without_completing_objective();
	test_access_trigger_beyond_owned_key_door();
	test_compiled_selector_replaces_switch_aim_with_local_fallback();
	test_current_start_and_accessibility_select_action();
	test_first_reachable_required_action_preserves_order();
	test_identical_state_is_history_independent();
	test_disabled_action_uses_reachable_prepared_alternative();
	test_destroyed_switch_stays_complete_when_link_recloses();
	test_equal_switch_positions_use_segment_center();
	test_remote_cached_switch_position_reranks_near_switch();
	test_budgeted_certification_resumes_without_repeating_candidates();
	test_budgeted_certification_keeps_start_while_companion_moves();
	test_budgeted_certification_skips_trigger_completed_mid_scan();
	test_budgeted_unexplored_scan_publishes_complete_component();
	test_unexplored_scan_prefers_larger_locked_component();
	test_rejected_confirmed_switch_degrades_to_approximate_warning();
	test_steep_switch_position_loses_to_square_shot();
	test_nearby_detailed_switch_pose_avoids_minewide_scan();
	test_detailed_switch_pose_excludes_aim_point();
	test_solid_illusion_wall_is_not_passable();
	test_visible_unlocked_triggered_door_is_physically_passable();
	test_open_locked_door_is_currently_passable();
	test_alternative_exit_preserves_destination_type();
	test_restoring_wall_blocks_new_paths();
	test_keyed_buddy_proof_door_keeps_objective_reachable();
	test_keyed_door_blocks_objective_route_but_not_player_progress();
	test_zero_key_door_needs_player_contact();
	test_reverse_side_keyed_buddy_proof_door_is_player_reachable();
	test_physical_frontier_follows_strategic_route();
	test_nearby_frontier_stops_reverse_search();
	test_exit_projection_skips_only_countdown_steps();
	test_exit_corridor_requires_reactor();
	test_exit_requires_reactor_firing_room();
	test_automatic_door_before_locked_exit();
	test_countdown_before_escape_key();
	test_exit_projection_uses_certified_reactor_for_closed_exit();
	test_exit_projection_prefers_required_boss_to_unconfirmed_escape();
	test_partial_exit_checks_carrier_countdown();
	test_exit_projection_checks_live_robot_gate();
	test_conditional_lane_requires_live_owner_and_matching_lock();
	test_timed_gate_waits_before_approaching_reactor();
	test_shot_hands_off_to_child_clock();
	test_timed_shot_after_paid_key();
	test_hidden_door_alternative_requires_live_access();
	test_remote_door_progress_uses_one_search();
	test_deferred_countdown_frontier_stops_before_closed_link();
	test_reverse_countdown_link_preserves_ordinary_door_access();
	test_physical_frontier_can_plan_toward_triggered_link();
	test_physical_frontier_matches_engine_across_narrow_portal();
	test_unreachable_switch_uses_physical_frontier();
	test_switch_frontier_prefers_square_nearby_approach();
	test_reclosed_hidden_door_behind_start_does_not_regress_route();
	printf("guidebot route certifier tests passed\n");
	return 0;
}
