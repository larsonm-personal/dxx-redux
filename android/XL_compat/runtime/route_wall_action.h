#ifndef DXX_XL_ROUTE_WALL_ACTION_H
#define DXX_XL_ROUTE_WALL_ACTION_H

#include <vector>

struct trigger;
bool xl_action_can_disable_trigger(const trigger &action, int target);
bool xl_object_actions_affect_cycle(const int *walls, const unsigned char *timers, const unsigned char *leaves);
bool xl_object_actions_can_disable_trigger(int target);

struct xl_counted_gate_opening {
	int opening = -1;
	int timed_master = -1;
};

xl_counted_gate_opening xl_route_counted_master_opening(int root);
bool xl_route_autoplay_queued(int index);

enum class xl_route_action_kind { none,
	                              boost,
	                              release,
	                              exit,
	                              teleport,
	                              secret_return };

struct xl_route_teleport_landing {
	int segment;
	int side;
};

struct xl_route_wall_action {
	xl_route_action_kind kind = xl_route_action_kind::none;
	int trigger = -1;
	int destination = -1;
	int target_side = -1;
	int value = 0;
	std::vector<xl_route_teleport_landing> landings{};
	int transport_trigger = -1;
};

xl_route_wall_action xl_route_action_at(int segment, int side);
bool xl_route_terminal_destination(int destination);

enum class xl_route_gate_kind { pickup,
	                            shoot,
	                            contact,
	                            open_door,
	                            key_carrier,
	                            wait_for_object_removal,
	                            shoot_gate_robot };

struct xl_route_gate {
	xl_route_gate_kind kind;
	int source_segment, source_side, source_object, source_signature;
	int trigger, target_segment, target_side;
	bool unlock_only;
};

std::vector<xl_route_gate> xl_route_pickup_gates(int target_segment);
bool xl_route_pickup_gate_operated(const xl_route_gate &gate);
std::vector<xl_route_gate> xl_route_pending_object_gates();
bool xl_route_robot_unlock_gate(int owner, int target_segment, int target_side, xl_route_gate &gate);
bool xl_route_object_removal_gate_operated(const xl_route_gate &gate);
std::vector<xl_route_gate> xl_route_wall_gates(int target_segment, int target_side);
std::vector<xl_route_gate> xl_route_flight_gates(int segment, int side);

#endif
