#ifndef DXX_PILOT_CONTROLS_H
#define DXX_PILOT_CONTROLS_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace dxx_pilot
{
struct local_axes {
	double right, up, forward;
};

struct thrust_input {
	std::int32_t forward, sideways, vertical;
};

inline thrust_input track_velocity(std::int32_t frame_time, const local_axes &direction, double speed, const local_axes &velocity)
{
	const auto axis = [frame_time](double error) {
		return static_cast<std::int32_t>(frame_time * std::clamp(error / 12, -1.0, 1.0));
	};
	return { axis(direction.forward * speed - velocity.forward), axis(direction.right * speed - velocity.right),
		     axis(direction.up * speed - velocity.up) };
}

struct turn_input {
	std::int32_t heading, pitch;
};

inline turn_input track_heading(std::int32_t frame_time, const local_axes &look, double pitch_rate, double heading_rate)
{
	const double heading = 8 * std::atan2(look.right, look.forward) - 1.5 * heading_rate;
	const double pitch = -16 * std::atan2(look.up, std::hypot(look.right, look.forward)) - 3 * pitch_rate;
	return { static_cast<std::int32_t>(frame_time * std::clamp(heading, -1.0, 1.0)),
		     static_cast<std::int32_t>((frame_time / 2) * std::clamp(pitch, -1.0, 1.0)) };
}
} // namespace dxx_pilot

#endif
