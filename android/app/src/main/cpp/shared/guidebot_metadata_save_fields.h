/* Guidebot runtime save schema 1: explicit fields, no ABI padding or pointers
 * Changing these field lists requires a new save schema */
#ifndef DXX_GUIDEBOT_METADATA_SAVE_FIELDS_H
#define DXX_GUIDEBOT_METADATA_SAVE_FIELDS_H
#include "guidebot_save_io.h"

#define METADATA_BEGIN(type)                                     \
	static void gb_save_##type(guidebot_save_stream *s, type *v) \
	{
#define METADATA_END()                        }
#define METADATA_FIELD(name, kind)            GB_FIELD(s, v->name, kind);
#define METADATA_LIMIT(name, kind, low, high) GB_LIMIT(s, v->name, kind, low, high);
#define METADATA_TEXT(name)                   GB_TEXT(s, v->name);
#define METADATA_ARRAY(name, count, kind) \
	for (size_t i0 = 0; i0 < count; ++i0) { GB_FIELD(s, v->name[i0], kind); }
#define METADATA_MATRIX(name, rows, columns, kind)                                      \
	for (size_t i0 = 0; i0 < rows; ++i0) {                                              \
		for (size_t i1 = 0; i1 < columns; ++i1) { GB_FIELD(s, v->name[i0][i1], kind); } \
	}
#define METADATA_STRUCT(name, type) gb_save_##type(s, &v->name);
#define METADATA_STRUCT_ARRAY(name, type, count) \
	for (size_t i0 = 0; i0 < count; ++i0) { gb_save_##type(s, &v->name[i0]); }
#include "guidebot_metadata_fields.h"
#undef METADATA_BEGIN
#undef METADATA_END
#undef METADATA_FIELD
#undef METADATA_LIMIT
#undef METADATA_TEXT
#undef METADATA_ARRAY
#undef METADATA_MATRIX
#undef METADATA_STRUCT
#undef METADATA_STRUCT_ARRAY

/* Metadata schema 2 appends this fixed-size table to the three route plans.
 * An ordinary route without conditional departures keeps its original frame. */
#define GB_LANDING_SCHEMA_TAG 0x32444e4c

static void gb_save_landing_header(guidebot_save_stream *s)
{
	if (!s->omit_landing_departures) {
		unsigned int tag = GB_LANDING_SCHEMA_TAG;
		GB_LIMIT(s, tag, GB_UNSIGNED, GB_LANDING_SCHEMA_TAG, GB_LANDING_SCHEMA_TAG);
	}
}

static void gb_save_landing_table(guidebot_save_stream *s, level_metadata_state *route)
{
	if (s->omit_landing_departures) {
		if (!s->writing && s->apply) {
			route->landing_departure_count = 0;
			memset(route->landing_departure_step, 0, sizeof(route->landing_departure_step));
			memset(route->landing_departures, 0, sizeof(route->landing_departures));
		}
		return;
	}
	GB_LIMIT(s, route->landing_departure_count, GB_SIGNED, 0, LEVEL_METADATA_MAX_ROUTE_STEPS);
	for (int slot = 0; slot < LEVEL_METADATA_MAX_ROUTE_STEPS; ++slot) {
		level_metadata_landing_departure *branch = &route->landing_departures[slot];
		GB_LIMIT(s, route->landing_departure_step[slot], GB_SIGNED, 0, LEVEL_METADATA_MAX_ROUTE_STEPS - 1);
		GB_LIMIT(s, branch->landing, GB_SIGNED, 0, LEVEL_METADATA_MAX_SEGMENTS - 1);
		GB_LIMIT(s, branch->contact_side, GB_SIGNED, 0, LEVEL_METADATA_MAX_SIDES - 1);
		GB_LIMIT(s, branch->trigger, GB_SIGNED, 0, LEVEL_METADATA_MAX_TRIGGERS - 1);
		GB_LIMIT(s, branch->peer, GB_SIGNED, 0, LEVEL_METADATA_MAX_SEGMENTS - 1);
		GB_LIMIT(s, branch->exit_side, GB_SIGNED, 0, LEVEL_METADATA_MAX_SIDES - 1);
		GB_LIMIT(s, branch->outside, GB_SIGNED, 0, LEVEL_METADATA_MAX_SEGMENTS - 1);
	}
}

static void gb_save_landing_tables(guidebot_save_stream *s, level_metadata_state *canonical,
                                   level_metadata_state *live, level_metadata_state *candidate)
{
	gb_save_landing_table(s, canonical);
	gb_save_landing_table(s, live);
	gb_save_landing_table(s, candidate);
}
#endif
