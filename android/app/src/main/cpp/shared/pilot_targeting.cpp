#include "pilot_targeting.h"

#ifdef DXX_XL_RUNTIME
#include <algorithm>
#include <cstddef>
#include <functional>

extern "C" {
#include "inferno.h"
#include "object.h"
#include "robot.h"
#include "fvi.h"
}

namespace dxx_pilot
{
namespace
{
bool shot_reaches(int actor, const vms_vector &from, int segment, const object &target)
{
	auto start = from, end = target.pos;
	fvi_query query = {};
	query.p0 = &start;
	query.p1 = &end;
	query.startseg = segment;
	query.thisobjnum = actor;
	query.flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS | FQ_TRANSPOINT;
	fvi_info hit = {};
	return find_vector_intersection(&query, &hit) == HIT_OBJECT && hit.hit_object >= 0 &&
	       hit.hit_object <= Highest_object_index && &Objects[hit.hit_object] == &target;
}
} // namespace

// Probe a shot from the actor's current location or a proposed firing position.
bool target_visible_from(int actor, const vms_vector &from, int segment, const object &target, fix range)
{
	if (actor < 0 || actor > Highest_object_index || segment < 0 || segment > Highest_segment_index ||
	    range <= 0 || vm_vec_dist_quick(&from, &target.pos) > range)
		return false;
	return shot_reaches(actor, from, segment, target);
}

const object *target_acquisition::nearest_visible_robot(int actor, fix range)
{
	if (actor < 0 || actor > Highest_object_index || range <= 0) return nullptr;
	const auto &ship = Objects[actor];
	if (ship.segnum < 0 || ship.segnum > Highest_segment_index) return nullptr;
	candidates.clear();
	std::size_t nearest = 0;
	fix best_distance = range;
	for (int slot = 0; slot <= Highest_object_index; ++slot) {
		const auto &robot = Objects[slot];
		if (robot.type != OBJ_ROBOT || robot.shields < 0 || robot.id >= N_robot_types || slot == actor ||
		    Robot_info[robot.id].companion || (robot.flags & (OF_EXPLODING | OF_SHOULD_BE_DEAD))) continue;
		const auto distance = vm_vec_dist_quick(&ship.pos, &robot.pos);
		if (distance >= range) continue;
		if (distance < best_distance) {
			best_distance = distance;
			nearest = candidates.size();
		}
		candidates.emplace_back(distance, slot);
	}
	if (candidates.empty()) return nullptr;
	const auto &first = Objects[candidates[nearest].second];
	if (shot_reaches(actor, ship.pos, ship.segnum, first)) return &first;
	candidates[nearest] = candidates.back();
	candidates.pop_back();
	const std::greater<candidate> farther;
	std::make_heap(candidates.begin(), candidates.end(), farther);
	while (!candidates.empty()) {
		const auto &target = Objects[candidates.front().second];
		if (shot_reaches(actor, ship.pos, ship.segnum, target)) return &target;
		std::pop_heap(candidates.begin(), candidates.end(), farther);
		candidates.pop_back();
	}
	return nullptr;
}
} // namespace dxx_pilot
#endif
