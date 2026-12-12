/* Use the memory stream on host tests as well as Android */
#define DXX_REWIND_FILE_CORE_ONLY
#define DXX_REWIND_FILE_WRAPPER
#include "guidebot_metadata_snapshot.h"
#include "guidebot_metadata_save_fields.h"

static void snapshot_fields(guidebot_save_stream *s, guidebot_metadata_snapshot *snapshot)
{
	gb_save_landing_header(s);
#define METADATA_STRUCT(type, name, serializer) serializer(s, &snapshot->name);
#define METADATA_VALUE(type, name, kind)        GB_FIELD(s, snapshot->name, kind);
#include "guidebot_metadata_save_members.h"
#undef METADATA_STRUCT
#undef METADATA_VALUE
	gb_save_landing_tables(s, &snapshot->canonical_state, &snapshot->live_route_state, &snapshot->live_candidate_state);
}

static size_t snapshot_size(int omit_landing_departures, int omit_guided_launch)
{
	static guidebot_metadata_snapshot empty;
	guidebot_save_stream stream = { 0 };
	stream.omit_guided_launch = omit_guided_launch;
	stream.omit_landing_departures = omit_landing_departures;
	stream.writing = 2;
	stream.ok = 1;
	snapshot_fields(&stream, &empty);
	return stream.ok ? stream.bytes : 0;
}

size_t guidebot_metadata_snapshot_encoded_size(void)
{
	return snapshot_size(0, 0);
}

size_t guidebot_metadata_snapshot_landing_size(void)
{
	return snapshot_size(0, 1);
}

size_t guidebot_metadata_snapshot_base_size(void)
{
	return snapshot_size(1, 1);
}

static int select_snapshot_layout(guidebot_save_stream *s, size_t size)
{
	if (size == guidebot_metadata_snapshot_encoded_size())
		return 1;
	s->omit_guided_launch = 1;
	if (size == guidebot_metadata_snapshot_landing_size())
		return 1;
	s->omit_landing_departures = 1;
	return size == guidebot_metadata_snapshot_base_size();
}

int guidebot_metadata_snapshot_encode(const guidebot_metadata_snapshot *snapshot,
                                      void *data, size_t size, int64_t epoch)
{
	rewind_memory_buffer buffer = { 0 };
	rewind_file file;
	guidebot_save_stream stream = { 0 };
	if (!snapshot || !data || !select_snapshot_layout(&stream, size)) return 0;
	buffer.data = data;
	buffer.capacity = size;
	if (stream.omit_guided_launch &&
	    (snapshot->canonical_state.launch.step || snapshot->live_route_state.launch.step || snapshot->live_candidate_state.launch.step))
		return 0;
	if (stream.omit_landing_departures &&
	    (snapshot->canonical_state.landing_departure_count || snapshot->live_route_state.landing_departure_count ||
	     snapshot->live_candidate_state.landing_departure_count))
		return 0;
	rewind_file_init_memory_write(&file, &buffer);
	stream.file = &file;
	stream.writing = stream.ok = 1;
	stream.epoch = epoch;
	/* The shared writer does not modify fields when writing is nonzero */
	snapshot_fields(&stream, (guidebot_metadata_snapshot *) snapshot);
	return rewind_file_close(&file) && stream.ok && buffer.size == size;
}

int guidebot_metadata_snapshot_decode(guidebot_metadata_snapshot *snapshot,
                                      const void *data, size_t size, int64_t epoch)
{
	guidebot_metadata_snapshot *decoded;
	rewind_file file;
	guidebot_save_stream stream = { 0 };
	int ok;
	if (!snapshot || !data || !select_snapshot_layout(&stream, size)) return 0;
	/* The legacy stream begins with an ordinary segment count. Distinguish
	 * a truncated tagged snapshot from a genuine untagged one. */
	if (stream.omit_landing_departures && size >= 4) {
		const unsigned char *bytes = data;
		const uint32_t prefix = (uint32_t) bytes[0] | (uint32_t) bytes[1] << 8 |
		                        (uint32_t) bytes[2] << 16 | (uint32_t) bytes[3] << 24;
		if (prefix == GB_LANDING_SCHEMA_TAG || prefix == GB_LAUNCH_SCHEMA_TAG) return 0;
	}
	decoded = calloc(1, sizeof(*decoded));
	if (!decoded) return 0;
	rewind_file_init_memory_read(&file, data, size);
	stream.file = &file;
	stream.apply = stream.ok = 1;
	stream.epoch = epoch;
	snapshot_fields(&stream, decoded);
	ok = stream.ok && stream.bytes == size;
	if (ok) memcpy(snapshot, decoded, sizeof(*snapshot));
	free(decoded);
	return ok;
}
