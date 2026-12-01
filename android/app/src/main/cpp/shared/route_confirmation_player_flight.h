#ifndef DXX_ROUTE_CONFIRMATION_PLAYER_FLIGHT_H
#define DXX_ROUTE_CONFIRMATION_PLAYER_FLIGHT_H

#include "route_confirmation.h"

namespace route_player_flight
{
bool configured();
bool start(route_confirmation_summary &summary, unsigned int time_limit_seconds);
bool player_matches(const object *player);
void before_frame();
void after_frame();
} // namespace route_player_flight

#endif
