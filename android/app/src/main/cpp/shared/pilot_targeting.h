#ifndef DXX_PILOT_TARGETING_H
#define DXX_PILOT_TARGETING_H

#include <cstdint>
#include <utility>
#include <vector>

struct object;
struct vms_vector;

namespace dxx_pilot
{
// Native collision tests walls and intervening bodies from a proposed shot position.
bool target_visible_from(int actor, const vms_vector &from, int segment, const object &target, std::int32_t range);

class target_acquisition
{
	// Object slot breaks equal-distance ties. Each pilot retains its scratch capacity.
	using candidate = std::pair<std::int32_t, int>;
	std::vector<candidate> candidates;

  public:
	const object *nearest_visible_robot(int actor, std::int32_t range);
};
} // namespace dxx_pilot

#endif
