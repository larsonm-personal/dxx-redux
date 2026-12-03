#include "pilot_controls.h"

#include <cstdio>

int main()
{
	using namespace dxx_pilot;
	constexpr std::int32_t frame_time = 1024;
	constexpr local_axes forward = { 0, 0, 1 };
	constexpr local_axes right = { 1, 0, 0 };
	constexpr local_axes up = { 0, 1, 0 };

	const auto thrust = track_velocity(frame_time, forward, 18, { 0, 0, 12 });
	const auto turn = track_heading(frame_time, right, 0, 0);
	if (thrust.forward != frame_time / 2 || thrust.sideways || thrust.vertical || turn.heading != frame_time || turn.pitch) {
		std::fputs("Pilot should translate along the route while turning toward a separate target\n", stderr);
		return 1;
	}

	const auto brake = track_velocity(frame_time, {}, 0, { 15, -15, 6 });
	const auto dampen = track_heading(frame_time, forward, 0.5, -0.5);
	if (brake.forward != -frame_time / 2 || brake.sideways != -frame_time || brake.vertical != frame_time ||
	    dampen.heading != frame_time * 3 / 4 || dampen.pitch != -frame_time / 2) {
		std::fputs("Pilot should brake and oppose motion within normal control limits\n", stderr);
		return 1;
	}

	const auto pitch = track_heading(frame_time, up, 0, 0);
	if (pitch.heading || pitch.pitch != -frame_time / 2) {
		std::fputs("Pilot should retain the native pitch convention and range\n", stderr);
		return 1;
	}
}
