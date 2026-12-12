#ifdef _MSC_VER
/* Match callers which have already included the engine's pstypes.h */
#pragma pack(push, 1)
#endif
#include "route_analysis_cache.h"
#ifdef _MSC_VER
typedef struct cache_caller_packing_probe {
	char prefix;
	unsigned long long value;
} cache_caller_packing_probe;
#pragma pack(pop)
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int expect(int condition, const char *message)
{
	if (condition)
		return 0;
	fprintf(stderr, "FAIL: %s\n", message);
	return 1;
}

int main(void)
{
	route_snapshot_summary snapshot = { 0 };
	route_analysis_cache_key key;
	route_analysis_cache_key wrong_key;
	level_metadata_state input = { 0 };
	level_metadata_state output = { 0 };
	route_planner_plan_summary input_summary = { 0 };
	route_planner_plan_summary output_summary = { 0 };
	unsigned char *record;
	size_t size = route_analysis_cache_record_size();
	char filename[192];
	char mutable_filename[192];
	int failures = 0;

#ifdef _MSC_VER
	failures += expect(sizeof(route_analysis_cache_summary) == 560 &&
	                       offsetof(route_analysis_cache_summary, live_reuse_total_us) == 48 &&
	                       offsetof(route_analysis_cache_summary, filename) == 368,
	                   "cache summary ABI is independent of engine header packing");
	failures += expect(offsetof(cache_caller_packing_probe, value) == 1,
	                   "cache header restores caller packing");
#endif

	snapshot.topology_hash = 0x1234;
	snapshot.progression_hash = 0x2345;
	snapshot.trigger_hash = 0x3456;
	snapshot.object_hash = 0x4567;
	failures += expect(
	    route_analysis_cache_make_key(
	        ROUTE_ANALYSIS_CACHE_GENERATION, ROUTE_ANALYSIS_CACHE_GAME_D2,
	        0x5678, &snapshot, &key),
	    "make key");
	wrong_key = key;
	wrong_key.generation++;
	snprintf(
	    mutable_filename, sizeof(mutable_filename),
	    "route-cache/g%d/d2-0000000000005678-",
	    ROUTE_ANALYSIS_CACHE_GENERATION);
	failures += expect(
	    route_analysis_cache_filename(&key, filename, sizeof(filename)) &&
	        strstr(filename, mutable_filename) == filename,
	    "generation and profile filename");
	snapshot.progression_hash++;
	snapshot.trigger_hash++;
	snapshot.object_hash++;
	failures += expect(
	    route_analysis_cache_make_key(
	        ROUTE_ANALYSIS_CACHE_GENERATION, ROUTE_ANALYSIS_CACHE_GAME_D2,
	        0x5678, &snapshot, &wrong_key) &&
	        route_analysis_cache_filename(
	            &wrong_key, mutable_filename, sizeof(mutable_filename)) &&
	        memcmp(&key, &wrong_key, sizeof(key)) == 0 &&
	        strcmp(filename, mutable_filename) == 0,
	    "mutable live state reuses prepared cache identity");

	input.route_status = LEVEL_METADATA_ROUTE_OK;
	input.route_step_count = 2;
	input.route_steps[0].kind = LEVEL_METADATA_ROUTE_START;
	strcpy(input.route_steps[0].label, "Start");
	input.route_steps[1].kind = LEVEL_METADATA_ROUTE_TRIGGER;
	input.route_steps[1].activation_kind =
	    LEVEL_METADATA_ROUTE_ACTIVATION_SHOOT_SWITCH;
	input.route_steps[1].activation_pos_valid = 1;
	input.route_steps[1].activation_pos[0] = 10;
	input.route_steps[1].aim_pos_valid = 1;
	input.route_steps[1].aim_pos[2] = 30;
	input.route_steps[1].path_segment_count = 7;
	input.route_steps[1].path_terminal_segment = 4;
	strcpy(input.route_steps[1].label, "Shoot switch 6");
	strcpy(input.route_steps[1].trigger_type_name, "open_door");
	input_summary.endpoint_kind = ROUTE_PLANNER_ENDPOINT_END_OF_LEVEL;
	input_summary.route_step_count = 2;
	input_summary.first_pending_step = 1;
	input_summary.first_pending_path_terminal_segment = 4;
	record = (unsigned char *) malloc(size);
	failures += expect(record != NULL, "allocate record");
	if (!record)
		return 1;
	failures += expect(
	    route_analysis_cache_encode(
	        &key, &input, &input_summary, record, size),
	    "encode");
	failures += expect(
	    route_analysis_cache_decode(
	        &key, record, size, &output, &output_summary),
	    "decode");
	failures += expect(
	    output.route_steps[1].activation_pos[0] == 10 &&
	        output.route_steps[1].aim_pos[2] == 30 &&
	        output.route_steps[1].path_segment_count == 7 &&
	        output.route_steps[1].path_terminal_segment == 4 &&
	        output_summary.first_pending_path_terminal_segment == 4,
	    "preserve firing coordinates and summary");
	input.route_status = LEVEL_METADATA_ROUTE_PARTIAL;
	failures += expect(
	    route_analysis_cache_encode(
	        &key, &input, &input_summary, record, size) &&
	        route_analysis_cache_decode(
	            &key, record, size, &output, &output_summary) &&
	        output.route_status == LEVEL_METADATA_ROUTE_PARTIAL,
	    "round trip partial route");
	input.route_status = LEVEL_METADATA_ROUTE_FAILED;
	failures += expect(
	    route_analysis_cache_encode(
	        &key, &input, &input_summary, record, size) &&
	        route_analysis_cache_decode(
	            &key, record, size, &output, &output_summary) &&
	        output.route_status == LEVEL_METADATA_ROUTE_FAILED,
	    "round trip failed route");
	wrong_key = key;
	wrong_key.generation++;
	failures += expect(
	    !route_analysis_cache_decode(
	        &wrong_key, record, size, &output, &output_summary),
	    "reject wrong generation");
	wrong_key = key;
	wrong_key.analysis_profile_hash++;
	failures += expect(
	    !route_analysis_cache_decode(
	        &wrong_key, record, size, &output, &output_summary),
	    "reject wrong analysis profile");
	failures += expect(
	    !route_analysis_cache_decode(
	        &key, record, size - 1, &output, &output_summary),
	    "reject truncation");
	record[size / 2] ^= 0x80;
	failures += expect(
	    !route_analysis_cache_decode(
	        &key, record, size, &output, &output_summary),
	    "reject corruption");
	input.route_step_count = input_summary.route_step_count = 3;
	input.route_steps[2] = input.route_steps[1];
	input.route_steps[1].kind = LEVEL_METADATA_ROUTE_HIDDEN_DOOR;
	input.route_steps[2].requires_guided_missile = 1;
	input.route_steps[2].guided_missile_point_count = 3;
	input.launch.step = 2;
	input.launch.points[2] = (guided_missile_route_point) { 21, { -61, 97, -349 } };
	failures += expect(route_analysis_cache_encode(&key, &input, &input_summary, record, size) &&
	                       route_analysis_cache_decode(&key, record, size, &output, &output_summary) &&
	                       !memcmp(&output.launch, &input.launch, sizeof(input.launch)),
	                   "preserve the entire prepared opening");
	input.route_steps[2].guided_missile_point_count = LEVEL_METADATA_LAUNCH_POINTS + 1;
	failures += expect(!route_analysis_cache_encode(&key, &input, &input_summary, record, size),
	                   "reject a truncated prepared opening");
	input.route_steps[2].guided_missile_point_count = 3;
	input.launch.step = input.route_step_count;
	failures += expect(!route_analysis_cache_encode(&key, &input, &input_summary, record, size),
	                   "reject a stale prepared step index");
	free(record);
	if (failures)
		return 1;
	puts("PASS: route analysis cache");
	return 0;
}
