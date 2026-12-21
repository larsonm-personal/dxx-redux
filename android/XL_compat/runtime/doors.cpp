// C++ value layouts precede the packed native engine headers
#include <nlohmann/json.hpp>
#include <fstream>
#include "../inventory.h"
#include "doors.h"
#include "linked_audio.h"
#include "preview.h"
#include "pog_resources.h"
#include "scoped_texture_playback.h"
#include "../door_strip_phase.h"
#include <algorithm>
#include <array>
#include <cstdint>
extern "C" {
#include "inferno.h"
#include "segment.h"
#include "object.h"
#include "wall.h"
#include "gameseg.h"
#include "digi.h"
#include "newdemo.h"
int check_poke(int, int, int);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "guidebot_extensions.h"
#endif
}

namespace
{
std::vector<std::array<int16_t, 6>> side_phases, phase_limits, initial_phases;
int door_frames(int clip)
{
	return xl_compat::door_effect_frame_count(WallAnims[clip].num_frames, xl_pog_door_frames(clip));
}
bool valid_wall(int index)
{
	if (index < 0 || index >= Num_walls) return false;
	const auto &w = Walls[index];
	return w.segnum >= 0 && w.segnum < Num_segments &&
	       w.sidenum >= 0 && w.sidenum < 6 && Segments[w.segnum].sides[w.sidenum].wall_num == index &&
	       w.clip_num >= 0 && w.clip_num < Num_wall_anims && WallAnims[w.clip_num].num_frames > 0 &&
	       WallAnims[w.clip_num].num_frames <= MAX_CLIP_FRAMES &&
	       WallAnims[w.clip_num].play_time >= door_frames(w.clip_num);
}
int opposite(int index)
{
	const auto &w = Walls[index];
	auto &seg = Segments[w.segnum];
	const int child = seg.children[w.sidenum];
	if (child < 0 || child >= Num_segments) return -1;
	const int side = find_connect_side(&seg, &Segments[child]);
	return side >= 0 && side < 6 ? Segments[child].sides[side].wall_num : -1;
}
int wall_at(int segment_index, int side)
{
	if (segment_index < 0 || segment_index >= Num_segments || side < 0 || side >= 6) return -1;
	const int index = Segments[segment_index].sides[side].wall_num;
	return valid_wall(index) ? index : -1;
}
bool blocked(int index)
{
	const auto &w = Walls[index];
	const int modern_free = xl_door_is_free(w.segnum, w.sidenum);
	if (modern_free >= 0) return !modern_free;
	const int child = Segments[w.segnum].children[w.sidenum];
	// Ordinary obstruction checks require a reciprocal connection
	if (child < 0 || child >= Num_segments) return false;
	const int back_side = find_connect_side(&Segments[w.segnum], &Segments[child]);
	if (back_side < 0) return false;
	// Keep the two-sided geometry correction, with XL's nonblocking effect types
	for (int segment : { w.segnum, child })
		for (int object = Segments[segment].objects; object >= 0; object = Objects[object].next) {
			const int type = Objects[object].type;
			if (type == OBJ_WEAPON || type == OBJ_FIREBALL || type == 19 || type == 20) continue;
			if (check_poke(object, segment, segment == w.segnum ? w.sidenum : back_side)) return true;
		}
	return false;
}
void notify(int index, bool finished_open = false)
{
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (finished_open)
		escort_route_notify_door_finished_opening(index, opposite(index));
	else
		escort_route_notify_wall_changed(index);
#else
	(void) index;
	(void) finished_open;
#endif
}
void sound(int index, int id)
{
	if (id < 0 || Newdemo_state == ND_STATE_PLAYBACK) return;
	const auto &w = Walls[index];
	vms_vector center;
	compute_center_point_on_side(&center, &Segments[w.segnum], w.sidenum);
	digi_link_sound_to_pos(id, w.segnum, w.sidenum, &center, 0, F1_0);
}
void texture(int index, int frame)
{
	const auto &w = Walls[index];
	// XL animates each face with its own clip, including asymmetric pairs
	const auto &clip = WallAnims[w.clip_num];
	auto &side = Segments[w.segnum].sides[w.sidenum];
	xl_door_record_frame(w.segnum, w.sidenum, w.clip_num, frame);
	// Source high-resolution SetTexture preserves both authored texture mappings
	if (xl_pog_door_frames(w.clip_num)) return;
	const int value = clip.frames[frame];
	if ((clip.flags & WCF_TMAP1) || !(side.tmap_num2 & 0x3fff)) {
		side.tmap_num = value;
		if (Newdemo_state == ND_STATE_RECORDING) newdemo_record_wall_set_tmap_num1(w.segnum, w.sidenum, w.segnum, w.sidenum, value);
	} else {
		side.tmap_num2 = (side.tmap_num2 & 0xc000) | value;
		if (Newdemo_state == ND_STATE_RECORDING) newdemo_record_wall_set_tmap_num2(w.segnum, w.sidenum, w.segnum, w.sidenum, side.tmap_num2);
	}
}
active_door *find(int index)
{
	for (int i = 0; i < Num_open_doors; ++i)
		for (int part = 0; part < ActiveDoors[i].n_parts && part < 2; ++part)
			if (ActiveDoors[i].front_wallnum[part] == index || ActiveDoors[i].back_wallnum[part] == index) return &ActiveDoors[i];
	return nullptr;
}
void erase(int index)
{
	for (int i = index + 1; i < Num_open_doors; ++i) ActiveDoors[i - 1] = ActiveDoors[i];
	ActiveDoors[--Num_open_doors] = {};
	xl_audio_update_routes();
}
void advance(active_door &door)
{
	const auto elapsed = static_cast<int64_t>(door.time) + FrameTime;
	door.time = static_cast<fix>((std::min) (elapsed, static_cast<int64_t>(INT32_MAX)));
}
// The two faces can use different clips. Notify at the loss of passage,
// even if the other face or the closing animation has yet to finish.
void make_solid(int index)
{
	if (!(Walls[index].flags & WALL_DOOR_OPENED)) return;
	Walls[index].flags &= ~WALL_DOOR_OPENED;
	notify(index);
}
int animate(int index, fix elapsed, bool opening)
{
	auto &w = Walls[index];
	const auto &clip = WallAnims[w.clip_num];
	const int n = door_frames(w.clip_num);
	const int phase = elapsed / (clip.play_time / n);
	const int frame = opening ? phase : n - phase - 1;
	if (opening) {
		const bool already_open = w.flags & WALL_DOOR_OPENED;
		if (frame < n) texture(index, frame);
		if (frame > n / 2 && !already_open) {
			w.flags |= WALL_DOOR_OPENED;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			escort_route_note_door_opened(index);
#endif
		}
		if (frame < n - 1) return 0;
		texture(index, n - 1);
		const auto completed = w.flags & WALL_DOOR_AUTO ? WALL_DOOR_WAITING : WALL_DOOR_OPEN;
		if (w.state != completed) {
			const bool settling = already_open && w.state == WALL_DOOR_OPENING;
			w.state = completed;
			notify(index, settling);
		}
		return w.flags & WALL_DOOR_AUTO ? 2 : 1;
	}
	if (frame < n / 2) make_solid(index);
	if (frame <= 0) return 1;
	texture(index, frame);
	w.state = WALL_DOOR_CLOSING;
	return 0;
}
int transition(int segment_index, int side, bool opening, bool force)
{
	if (!xl_level_extensions_active()) return 0;
	const int index = wall_at(segment_index, side);
	if (index < 0 || Num_open_doors < 0 || Num_open_doors > MAX_DOORS) return 1;
	auto &w = Walls[index];
	const int back = opposite(index);
	if (back >= 0 && !valid_wall(back)) return 1;
	bool reuse;
	if (opening) {
		if (w.state != WALL_DOOR_CLOSED && w.state != WALL_DOOR_CLOSING) return 1;
		reuse = w.state == WALL_DOOR_CLOSING;
	} else {
		if (w.state != WALL_DOOR_OPEN && w.state != WALL_DOOR_OPENING && !(force && w.state == WALL_DOOR_WAITING)) return 1;
		if (blocked(index)) return 1;
		reuse = w.state == WALL_DOOR_OPENING || w.state == WALL_DOOR_WAITING;
	}
	auto *door = reuse ? find(index) : nullptr;
	if (door) {
		const auto remaining = static_cast<int64_t>(WallAnims[w.clip_num].play_time) - door->time;
		if (remaining > INT32_MAX) return 1;
		door->time = static_cast<fix>((std::max) (INT64_C(0), remaining));
	} else {
		if (Num_open_doors == MAX_DOORS) return 1;
		door = &ActiveDoors[Num_open_doors++];
		*door = {};
		xl_audio_update_routes();
	}
	door->n_parts = 1;
	door->front_wallnum[0] = index;
	door->back_wallnum[0] = back;
	door->front_wallnum[1] = door->back_wallnum[1] = -1;
	w.state = opening ? WALL_DOOR_OPENING : WALL_DOOR_CLOSING;
	if (opening) xl_audio_update_routes();
	if (back >= 0) Walls[back].state = w.state;
	if (opening && back >= 0 && w.linked_wall == back) {
		door->n_parts = 2;
		door->front_wallnum[1] = back;
		// The reference mistakenly stores a side number as a wall identity here
		door->back_wallnum[1] = index;
	}
	notify(index);
	if (back >= 0) notify(back);
	if (Newdemo_state == ND_STATE_RECORDING) newdemo_record_door_opening(segment_index, side);
	sound(index, WallAnims[w.clip_num].open_sound);
	return 1;
}
} // namespace

extern "C" int xl_door_open(int segment_index, int side)
{
	return transition(segment_index, side, true, false);
}
extern "C" int xl_door_close(int segment_index, int side, int force)
{
	return transition(segment_index, side, false, force != 0);
}
extern "C" int xl_authored_close_door(int segment_index, int side)
{
	return xl_door_close(segment_index, side, 1);
}

extern "C" int xl_door_state_valid(const active_door *doors, int count)
{
	if (!xl_level_extensions_active()) return 1;
	if (count < 0 || count > MAX_DOORS || (count && !doors)) return 0;
	std::array<int, MAX_WALLS> owners;
	owners.fill(-1);
	for (int i = 0; i < count; ++i) {
		const auto &door = doors[i];
		if (door.n_parts < 1 || door.n_parts > 2 || door.time < 0) return 0;
		bool opening = false, closing = false, waiting = true, all_closing = true;
		for (int part = 0; part < door.n_parts; ++part) {
			const int front = door.front_wallnum[part], back = door.back_wallnum[part];
			if (!valid_wall(front) || back < -1 || (back >= 0 && !valid_wall(back)) || back != opposite(front)) return 0;
			for (int index : { front, back })
				if (index >= 0) {
					if (owners[index] >= 0 && owners[index] != i) return 0;
					owners[index] = i;
					const int state = Walls[index].state;
					if (state != WALL_DOOR_OPENING && state != WALL_DOOR_CLOSING && state != WALL_DOOR_WAITING && state != WALL_DOOR_OPEN) return 0;
					opening |= state == WALL_DOOR_OPENING;
					closing |= state == WALL_DOOR_CLOSING;
					waiting &= state == WALL_DOOR_WAITING;
					all_closing &= state == WALL_DOOR_CLOSING;
				}
		}
		if (door.n_parts == 2 && (door.front_wallnum[1] != door.back_wallnum[0] || door.back_wallnum[1] != door.front_wallnum[0] || Walls[door.front_wallnum[0]].linked_wall != door.front_wallnum[1])) return 0;
		if ((!opening && !closing && !waiting) || (closing && !all_closing) ||
		    (waiting && !(Walls[door.front_wallnum[0]].flags & WALL_DOOR_AUTO))) return 0;
	}
	for (int index = 0; index < Num_walls; ++index)
		if (Walls[index].type == WALL_DOOR && (Walls[index].state == WALL_DOOR_OPENING || Walls[index].state == WALL_DOOR_CLOSING || Walls[index].state == WALL_DOOR_WAITING) && owners[index] < 0) return 0;
	return 1;
}

extern "C" int xl_door_frame_process(void)
{
	if (!xl_level_extensions_active()) return 0;
	for (int i = 0; i < Num_open_doors;) {
		auto &door = ActiveDoors[i];
		const int front = door.front_wallnum[0];
		if (!valid_wall(front)) {
			erase(i);
			continue;
		}
		auto &w = Walls[front];
		bool opening = false;
		for (int part = 0; part < door.n_parts; ++part)
			for (int index : { door.front_wallnum[part], door.back_wallnum[part] })
				if (index >= 0) opening |= Walls[index].state == WALL_DOOR_OPENING;
		// A faster face must not retire its still-opening partner
		if (!opening && (w.state == WALL_DOOR_CLOSED || w.state == WALL_DOOR_OPEN)) {
			erase(i);
			continue;
		}
		if (!opening && w.state == WALL_DOOR_WAITING) {
			advance(door);
			if (door.time > DOOR_WAIT_TIME && !blocked(front)) {
				for (int part = 0; part < door.n_parts; ++part)
					for (int index : { door.front_wallnum[part], door.back_wallnum[part] })
						if (index >= 0) Walls[index].state = WALL_DOOR_CLOSING;
				door.time = 0;
			} else {
				// Keep both faces waiting until the deadline, correcting the source's premature back-side close
				for (int part = 0; part < door.n_parts; ++part)
					for (int index : { door.front_wallnum[part], door.back_wallnum[part] })
						if (index >= 0) Walls[index].flags |= WALL_DOOR_OPENED;
			}
			++i;
			continue;
		}
		if (!opening && w.state != WALL_DOOR_CLOSING) {
			++i;
			continue;
		}
		if (!opening && (w.flags & WALL_DOOR_AUTO) && blocked(front)) {
			digi_kill_sound_linked_to_segment(w.segnum, w.sidenum, -1);
			xl_door_open(w.segnum, w.sidenum);
			++i;
			continue;
		}
		int flags = opening ? 3 : 1;
		for (int part = 0; part < door.n_parts; ++part) {
			const int a = door.front_wallnum[part], b = door.back_wallnum[part];
			if (opening) {
				kill_stuck_objects(a);
				if (b >= 0) kill_stuck_objects(b);
			} else if (!part && !door.time) sound(a, WallAnims[Walls[a].clip_num].close_sound);
			advance(door);
			flags &= animate(a, door.time, opening);
			if (b >= 0) flags &= animate(b, door.time, opening);
		}
		bool finished_opening = opening;
		for (int part = 0; opening && part < door.n_parts; ++part)
			for (int index : { door.front_wallnum[part], door.back_wallnum[part] })
				if (index >= 0) finished_opening &= Walls[index].state != WALL_DOOR_OPENING;
		if (finished_opening) {
			// The initiating face owns automatic closing; mixed face flags must not strand a waiting partner
			flags = w.flags & WALL_DOOR_AUTO ? 2 : 1;
			for (int part = 0; part < door.n_parts; ++part)
				for (int index : { door.front_wallnum[part], door.back_wallnum[part] })
					if (index >= 0) Walls[index].state = flags == 2 ? WALL_DOOR_WAITING : WALL_DOOR_OPEN;
		}
		if (flags & 1) {
			if (!opening) {
				for (int part = 0; part < door.n_parts; ++part)
					for (int index : { door.front_wallnum[part], door.back_wallnum[part] })
						if (index >= 0) {
							Walls[index].state = WALL_DOOR_CLOSED;
							make_solid(index);
							texture(index, 0);
						}
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				// Recheck only after both textures settle. A second XL part
				// repeats the same two faces in the opposite order.
				escort_route_note_door_closed(front);
				if (door.back_wallnum[0] >= 0) escort_route_note_door_closed(door.back_wallnum[0]);
#endif
			}
			erase(i);
		} else {
			if (opening && (flags & 2)) door.time = 0;
			++i;
		}
	}
	return 1;
}

extern "C" void xl_door_phases_clear(void)
{
	side_phases.clear();
	phase_limits.clear();
	initial_phases.clear();
}

void xl_door_phases_bind(const xl_compat::Inventory &level, const xl_assets::ObjectDependencies &tables,
                         const xl_compat::ScopedTexturePlayback *playback)
{
	xl_door_phases_clear();
	if (!playback || playback->doors.empty()) return;
	if (level.segments.size() != std::size_t(Num_segments) || Num_segments < 1 || Num_segments > MAX_SEGMENTS)
		throw std::runtime_error("Door phase owner has invalid incoming geometry");
	std::vector<std::array<int16_t, 6>> phases(level.segments.size()), limits(level.segments.size());
	for (const auto &wall : level.walls) {
		if (wall.type != WALL_DOOR && wall.type != WALL_BLASTABLE) continue;
		if (wall.segment < 0 || wall.segment >= Num_segments || wall.side < 0 || wall.side >= 6 ||
		    wall.clip < 0 || wall.clip >= tables.wall_clip_count)
			throw std::runtime_error("Door phase owner has an invalid incoming wall");
		const auto &clip = tables.wall_clip_data[wall.clip];
		if (clip.num_frames < 1 || clip.num_frames > MAX_CLIP_FRAMES)
			throw std::runtime_error("Door phase owner has an invalid native frame count");
		limits[wall.segment][wall.side] = int16_t(clip.num_frames - 1);
		for (const auto &door : playback->doors)
			if (door.clip == wall.clip) {
				if (door.bitmaps.empty())
					throw std::runtime_error("Door strip phase is bound to a different wall type");
				// The live count is published later; retain the admitted replacement count
				const int frames = door.frames;
				if (frames < 2 || frames > 128 || clip.play_time < frames)
					throw std::runtime_error("Door strip phase has an invalid replacement count");
				limits[wall.segment][wall.side] = int16_t(frames);
				if (wall.type == WALL_BLASTABLE) {
					const int child = level.segments[wall.segment].children[wall.side];
					if (child >= 0 && child < Num_segments)
						for (int back = 0; back < 6; ++back)
							if (level.segments[child].children[back] == wall.segment && level.segments[child].sides[back].wall < 0)
								// SetTexture publishes phase to this geometric side even without a back wall
								limits[child][back] = int16_t(frames);
				}
				// InitDoorAnims initializes moving doors only; blastable sides retain zero
				if (wall.type == WALL_DOOR)
					phases[wall.segment][wall.side] = int16_t(xl_compat::door_strip_initial_phase((clip.flags & WCF_TMAP1) != 0));
			}
	}
	initial_phases = phases;
	phase_limits = std::move(limits);
	side_phases = std::move(phases);
}

extern "C" int xl_door_record_frame(int segment, int side, int clip, int frame)
{
	if (segment < 0 || std::size_t(segment) >= side_phases.size() || side < 0 || side >= 6 ||
	    clip < 0 || clip >= Num_wall_anims || frame < 0 || frame >= door_frames(clip)) return 0;
	const int phase = xl_compat::door_texture_phase(frame, xl_pog_door_frames(clip));
	if (phase < -phase_limits[segment][side]) return 0;
	side_phases[segment][side] = int16_t(phase);
	return 1;
}

extern "C" int xl_wall_effect_frame_count(int clip, int ordinary)
{
	return xl_level_extensions_active() ? xl_compat::door_effect_frame_count(ordinary, xl_pog_door_frames(clip)) : ordinary;
}

extern "C" int xl_wall_explosion_required(int clip, int flags)
{
	return (WallAnims[clip].flags & WCF_EXPLODES) &&
	       !(xl_level_extensions_active() && xl_pog_door_frames(clip) && (flags & WALL_BLASTED));
}

extern "C" int xl_wall_strip_set_texture(int segment, int side, int connected_segment, int connected_side, int clip, int frame)
{
	if (!xl_level_extensions_active() || !xl_pog_door_frames(clip)) return 0;
	// Source SetTexture retains authored mappings and publishes the initiating clip's phase to both faces
	xl_door_record_frame(segment, side, clip, frame);
	if (connected_segment >= 0 && connected_side >= 0)
		xl_door_record_frame(connected_segment, connected_side, clip, frame);
	return 1;
}

extern "C" grs_bitmap *xl_door_side_bitmap(int segment, int side, int texture, grs_bitmap *ordinary)
{
	if (segment < 0 || std::size_t(segment) >= side_phases.size() || side < 0 || side >= 6 || texture < 0 || texture >= NumTextures)
		return ordinary;
	const int bitmap = Textures[texture].index;
	const int count = xl_pog_side_frame_count(bitmap);
	if (!count) return ordinary;
	auto *frame = xl_pog_side_frame(bitmap, xl_compat::door_strip_frame(side_phases[segment][side], count));
	return frame ? frame : ordinary;
}

nlohmann::json xl_door_phases_snapshot()
{
	return side_phases;
}

bool xl_door_phases_restore(const nlohmann::json &state, bool apply)
{
	if (!state.is_array() || state.size() != side_phases.size()) return false;
	auto phases = side_phases;
	for (std::size_t segment = 0; segment < phases.size(); ++segment) {
		const auto &row = state[segment];
		if (!row.is_array() || row.size() != 6) return false;
		for (int side = 0; side < 6; ++side) {
			const auto &field = row[side];
			if (!field.is_number_integer() || (field.is_number_unsigned() && field.get<uint64_t>() > 1)) return false;
			const auto phase = field.get<int64_t>();
			if (phase < -phase_limits[segment][side] || phase > (initial_phases[segment][side] > 0 ? 1 : 0)) return false;
			phases[segment][side] = int16_t(phase);
		}
	}
	if (apply) side_phases = std::move(phases);
	return true;
}
