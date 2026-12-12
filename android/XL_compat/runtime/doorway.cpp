#include "doorway.h"
#include "blocked.h"
#include "level_metadata_scan.h"
#include "preview.h"
#include "speed_boost.h"
#include "../inventory.h"
extern "C" {
#include "inferno.h"
#include "object.h"
#include "player.h"
#include "segment.h"
#include "wall.h"
int check_transparency(segment *, int);
}

// Closed walls grant passage only to the player with the exact authored key.
// Return the requirement separately so the planner can project a later pickup.
static int closed_wall_key(int index, const wall &face)
{
	if (index < 0 || index > Highest_object_index || Objects[index].type != OBJ_PLAYER || Objects[index].id >= MAX_PLAYERS)
		return 0;
	if (face.keys == KEY_BLUE) return PLAYER_FLAGS_BLUE_KEY;
	if (face.keys == KEY_RED) return PLAYER_FLAGS_RED_KEY;
	return 0;
}

extern "C" int xl_route_entry_rule(int index, int room, int side)
{
	if (!xl_level_extensions_active() || room < 0 || room >= Num_segments || side < 0 || side >= 6)
		return LEVEL_METADATA_ENTRY_NORMAL;
	const int child = Segments[room].children[side];
	if (child < 0 || child >= Num_segments)
		return LEVEL_METADATA_ENTRY_NORMAL;
	if (xl_blocked_entry(index, room, side) || (xl_speed_boost_segment(room) && xl_speed_boost_exit_blocked(index, room, side)))
		return LEVEL_METADATA_ENTRY_BLOCKED;
	const int face = Segments[room].sides[side].wall_num;
	if (face < 0 || face >= Num_walls || Walls[face].type != WALL_CLOSED)
		return LEVEL_METADATA_ENTRY_NORMAL;
	return closed_wall_key(index, Walls[face]) ? LEVEL_METADATA_ENTRY_KEYED : LEVEL_METADATA_ENTRY_CLOSED;
}

extern "C" int xl_wall_doorway(int index, int segment, int side)
{
	if (!xl_level_extensions_active() || segment < 0 || segment >= Num_segments || side < 0 || side >= 6) return -1;
	auto &room = Segments[segment];
	if (room.children[side] < 0 || room.children[side] >= Num_segments) return -1;
	const int wall_index = room.sides[side].wall_num;
	if (wall_index < 0 || wall_index >= Num_walls) return -1;
	const auto &wall = Walls[wall_index];
	// CWall::IsPassable owns XL flag ordering; Redux is the caller's alternate
	if (wall.type == xl_compat::colored_wall_type)
		return (wall.hps < 0 ? WID_TRANSILLUSORY_WALL : WID_TRANSPARENT_WALL) | XL_WID_COLORED_FLAG;
	if (wall.type > WALL_CLOAKED) return -1;
	if (wall.type == WALL_OPEN) return WID_NO_WALL;
	if (wall.type == WALL_ILLUSION) {
		if (wall.flags & WALL_ILLUSION_OFF) return WID_NO_WALL;
		return wall.cloak_value < 31 || check_transparency(&room, side) ? WID_TRANSILLUSORY_WALL : WID_ILLUSORY_WALL;
	}
	if (wall.type == WALL_BLASTABLE) {
		if (wall.flags & WALL_BLASTED) return WID_TRANSILLUSORY_WALL;
		return wall.cloak_value < 31 || check_transparency(&room, side) ? WID_TRANSPARENT_WALL : WID_WALL;
	}
	if (wall.type == WALL_CLOAKED) return WID_TRANSPARENT_WALL | WID_CLOAKED_FLAG;
	if (wall.type == WALL_DOOR) {
		if (wall.flags & WALL_DOOR_OPENED) return WID_TRANSILLUSORY_WALL;
		if (wall.state == WALL_DOOR_OPENING || wall.state == WALL_DOOR_CLOSING) return WID_TRANSPARENT_WALL;
	}
	if (wall.type == WALL_CLOSED) {
		const int key = closed_wall_key(index, wall);
		if (key && (Players[Objects[index].id].flags & key)) return WID_ILLUSORY_WALL;
	}
	return (wall.cloak_value != 0 && wall.cloak_value < 31) || check_transparency(&room, side) ? WID_TRANSPARENT_WALL : WID_WALL;
}
