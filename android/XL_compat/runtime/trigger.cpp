#include "preview.h"
#include "route_wall_action.h"
#include "level_metadata_scan.h"
#include "blocked.h"
#include "speed_boost.h"
#include "spawn_points.h"
#include "level_messages.h"
#include "named_audio.h"
#include "ambient_objects.h"
#include "particle_objects.h"
#include "lightning_objects.h"
#include "reactor_countdown.h"
#include "robot_disarm.h"
#include "seismic_gameplay.h"
#include "mission_progress.h"
#include "../mission_flow.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include "object_trigger.h"
#include "trigger_state.h"
#include "slow_motion_runtime.h"
#include "input_demo_replay.h"
#include "../trigger_flags.h"
#include "../player_resources.h"
#include "save_epoch_format.h"
extern "C" {
#include "inferno.h"
#include "object.h"
#include "player.h"
#include "game.h"
#include "segment.h"
#include "switch.h"
#include "hudmsg.h"
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "guidebot_extensions.h"
#endif
#include "wall.h"
#include "timer.h"
#include "rng_shared.h"
#include "sounds.h"
#include "digi.h"
#include "gameseq.h"
#include "mission.h"
#include "endlevel.h"
extern int Entered_from_level;
int xl_object_classic_action(const trigger *action);
}

namespace
{
int depth = -1;
std::uint64_t exit_generation = 0;
std::array<std::int64_t, MAX_TRIGGERS> last_activation{};
std::array<bool, MAX_TRIGGERS> activated{};
std::int64_t cooldown_clock()
{
	input_demo_environment_clock clock{};
	return input_demo_replay_peek_environment(&clock) ? clock.cached_ms : xl_input_demo_cached_clock();
}
struct ScheduledTrigger {
	bool operated = false;
	fix64 started = 0;
	int delay_ms = -1, object = -1, shot = 0;
	bool attached = false;
	int signature = 0;
};
std::array<ScheduledTrigger, MAX_TRIGGERS> scheduled{};
std::array<int, MAX_TRIGGERS> object_destinations{};
std::vector<std::vector<int>> route_wall_roots;
#if defined(INTROSPECT_ON) || defined(DXX_XL_DEVELOPER_PROBE)
std::array<std::array<std::uint64_t, 2>, 2> cue_queries{};
#endif
int stock_bypass = -1;
#ifdef DXX_XL_DEVELOPER_PROBE
int stock_bypass_shot = 0;
void (*operation_observer)(int, int, int) = nullptr;
void observe_operation(int index, int shot, bool pre_exit)
{
	if (operation_observer) operation_observer(index, shot, pre_exit);
}
#endif
constexpr int supported_flags = xl_compat::trigger_flags_mask;
bool delayed(const trigger &action)
{
	// Shake duration is in seconds, but XL IsDelayed also uses the
	// same field in milliseconds before DoShakeMine runs.
	if (action.type == 25 || action.type == 29 || action.type == 30) return false;
	const auto magnitude = std::abs(std::int64_t(action.time));
	return magnitude >= 100 && magnitude <= 900000;
}
fix delay_ticks(int milliseconds)
{
	// Reference MSEC2X uses a float multiply and truncates to fixed point
	return static_cast<fix>(float(milliseconds) * (65536.0f / 1000.0f));
}
int opposite(int type)
{
	static constexpr int pairs[] = { 1, 0, 2, 3, 4, 6, 5, 8, 7, 10, 9, 11, 13, 12, 14 };
	return type <= 14 ? pairs[type] : type == 32 ? 33
	                              : type == 33   ? 32
	                                             : type;
}
struct TriggerDepth {
	TriggerDepth()
	{
		++depth;
	}
	~TriggerDepth()
	{
		--depth;
	}
};
struct MissionExitWorld {
	trigger &action;
	int flags;
	int index, shot;
	int local_player() const
	{
		return Player_num;
	}
	bool d1() const
	{
		return EMULATING_D1;
	}
	int current() const
	{
		return Current_level_num;
	}
	int version() const
	{
		return xl_source_level_version();
	}
	int shield() const
	{
		return Players[Player_num].shields;
	}
	bool dead() const
	{
		return Player_is_dead != 0;
	}
	int destination_state() const
	{
		return xl_mission_progress_state(Next_level_num);
	}
	void stop_audio()
	{
		digi_stop_digi_sounds();
	}
	void stop_boost(int player)
	{
		xl_speed_boost_stop(Players[player].objnum);
	}
	void advance(std::int32_t value)
	{
		Next_level_num = xl_compat::mission_exit_destination(d1(), version(), current(), Entered_from_level, value, Next_level_num);
	}
	void end_sequence()
	{
		// Publish flags before a synchronous level change invalidates this action
		action.flags = static_cast<ubyte>(flags);
		++exit_generation;
#ifdef DXX_XL_DEVELOPER_PROBE
		observe_operation(index, shot, true);
#endif
		start_endlevel_sequence();
	}
	void exit_secret()
	{
		action.flags = static_cast<ubyte>(flags);
		++exit_generation;
#ifdef DXX_XL_DEVELOPER_PROBE
		observe_operation(index, shot, true);
#endif
		ExitSecretLevel();
	}
};
int linked_trigger(const trigger &source, int link)
{
	const int segment = source.seg[link], side = source.side[link];
	if (segment < 0 || segment > Highest_segment_index || side < 0 || side >= 6) return -1;
	const int wall = Segments[segment].sides[side].wall_num;
	if (wall < 0 || wall >= Num_walls) return -1;
	const int target = wall_trigger_index(Walls[wall].trigger);
	return target >= 0 && target < Num_triggers ? target : -1;
}

bool route_trigger_can_be_disabled(int target);

int route_gate_reverse_wall(int segment, int side);

// A scheduled door cycle can run throughout the visit. Its timing is immaterial
// only when the complete route avoids both faces of every door it can affect.
bool collect_cycling_doors(int root, unsigned char *avoid, int count, bool active_cycle)
{
	if (root < 0 || root >= Num_triggers || (avoid && count < Num_walls))
		return false;
	std::vector<int> affected;
	std::vector<int> queue{ root };
	std::vector<unsigned char> seen(Num_triggers);
	seen[root] = 1;
	for (std::size_t i = 0; i < queue.size(); ++i) {
		const auto &timer = Triggers[queue[i]];
		if (timer.type != 31 || timer.value || timer.time < 100 || (timer.flags & ~(8 | TF_NO_MESSAGE)) ||
		    timer.num_links < 1 || timer.num_links > MAX_WALLS_PER_LINK)
			return false;
		for (int link = 0; link < timer.num_links; ++link) {
			const int child = linked_trigger(timer, link);
			if (child < 0)
				return false;
			const auto &effect = Triggers[child];
			if (effect.type == 31) {
				if (!seen[child]) {
					seen[child] = 1;
					queue.push_back(child);
				}
				continue;
			}
			if ((effect.type != TT_OPEN_DOOR && effect.type != TT_CLOSE_DOOR) ||
			    (effect.flags & ~(TF_NO_MESSAGE | 8 | 16)) || delayed(effect) ||
			    effect.num_links < 1 || effect.num_links > MAX_WALLS_PER_LINK)
				return false;
			for (int door = 0; door < effect.num_links; ++door) {
				const int room = effect.seg[door], side = effect.side[door];
				if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
					return false;
				const int face = Segments[room].sides[side].wall_num;
				const int back = route_gate_reverse_wall(room, side);
				if (face < 0 || face >= Num_walls || back < 0 || back >= Num_walls ||
				    !((Walls[face].type == WALL_DOOR && Walls[back].type == WALL_DOOR) ||
				      (active_cycle && Walls[face].type == WALL_OPEN && Walls[back].type == WALL_OPEN)) ||
				    Walls[face].linked_wall >= 0 || Walls[back].linked_wall >= 0)
					return false;
				if (avoid) {
					affected.push_back(face);
					affected.push_back(back);
				}
			}
		}
	}
	for (const int wall : affected)
		avoid[wall] = 1;
	return true;
}

bool route_spawn_points(const trigger &action)
{
	if (action.type != 28 || (action.flags & ~TF_NO_MESSAGE) || delayed(action) ||
	    action.num_links <= 0 || action.num_links > MAX_WALLS_PER_LINK)
		return false;
	for (int i = 0; i < action.num_links; ++i)
		if (action.seg[i] < 0 || action.seg[i] >= Num_segments || action.side[i] < 0 || action.side[i] >= 6)
			return false;
	return true;
}

int master_contact_teleport(int root, bool require_repeatable = true, unsigned char *avoid = nullptr, int count = 0, bool active_cycle = false)
{
	const auto &master = Triggers[root];
	if (master.type != 31 || master.value != 0 || master.num_links < 2 || master.num_links > 3 ||
	    (master.flags & ~TF_NO_MESSAGE) || delayed(master))
		return -1;
	int teleport = -1, spawn = -1, timer = -1;
	for (int link = 0; link < master.num_links; ++link) {
		const int child = linked_trigger(master, link);
		if (child < 0)
			return -1;
		switch (Triggers[child].type) {
			case 14: teleport = child; break;
			case 28: spawn = child; break;
			case 31: timer = child; break;
			default: return -1;
		}
	}
	if (teleport < 0 || spawn < 0 || (master.num_links == 3 && timer < 0))
		return -1;
	const auto &travel = Triggers[teleport];
	const auto &respawn = Triggers[spawn];
	if (xl_wall_teleport_target_count(&travel) <= 0 || (travel.flags & ~TF_NO_MESSAGE) ||
	    delayed(travel) || !route_spawn_points(respawn) ||
	    (require_repeatable && (timer >= 0 || route_trigger_can_be_disabled(root) ||
	                            route_trigger_can_be_disabled(teleport) || route_trigger_can_be_disabled(spawn))))
		return -1;
	if (timer >= 0 && !collect_cycling_doors(timer, avoid, count, active_cycle))
		return -1;
	return teleport;
}
// A repeating timer admits aimed fire from the safe side of a door. Return
// only the guaranteed time after its complete opening animation. The ship
// never needs to cross the moving doorway.
bool recurring_firing_windows(int entry, int *windows, int count)
{
	if (!windows || count < Num_walls || entry < 0 || entry >= Num_triggers)
		return false;
	const auto &source = scheduled[entry];
	const bool active_cycle = ConsoleObject && source.operated && source.object == Players[Player_num].objnum &&
	                          source.signature == ConsoleObject->signature;
	if (master_contact_teleport(entry, false, nullptr, 0, active_cycle) < 0)
		return false;
	const auto &portal = Triggers[entry];
	int first = -1;
	for (int i = 0; i < portal.num_links; ++i) {
		const int child = linked_trigger(portal, i);
		if (child >= 0 && Triggers[child].type == 31)
			first = child;
	}
	if (first < 0)
		return false;
	std::vector<unsigned char> timers(Num_triggers), leaves(Num_triggers);
	std::vector<int> controller(Num_walls, -1);
	int shortest = 900000, timer = first;
	do {
		if (timer < 0 || timers[timer] || route_trigger_can_be_disabled(timer))
			return false;
		timers[timer] = 1;
		const auto &phase = Triggers[timer];
		if (!(phase.flags & 8) || !delayed(phase) || phase.time < 100)
			return false;
		shortest = (std::min) (shortest, int(phase.time));
		int successor = -1;
		std::vector<int> phase_leaves;
		for (int i = 0; i < phase.num_links; ++i) {
			const int child = linked_trigger(phase, i);
			if (child < 0)
				return false;
			const auto &effect = Triggers[child];
			if (effect.type == 31) {
				if (successor >= 0)
					return false;
				successor = child;
				continue;
			}
			if ((effect.flags & (8 | 16)) != (8 | 16) || route_trigger_can_be_disabled(child) ||
			    std::find(phase_leaves.begin(), phase_leaves.end(), child) != phase_leaves.end())
				return false;
			phase_leaves.push_back(child);
			leaves[child] = 1;
			for (int j = 0; j < effect.num_links; ++j) {
				const int room = effect.seg[j], side = effect.side[j];
				for (const int face : { int(Segments[room].sides[side].wall_num), route_gate_reverse_wall(room, side) }) {
					if (face < 0 || face >= Num_walls || (controller[face] >= 0 && controller[face] != child) ||
					    (Walls[face].type != WALL_OPEN &&
					     (Walls[face].clip_num < 0 || Walls[face].clip_num >= Num_wall_anims || (Walls[face].flags & WALL_DOOR_AUTO))))
						return false;
					controller[face] = child;
				}
			}
		}
		timer = successor;
	} while (timer != first);
	// Reject interference with the cycle. A plain permanent open-wall
	// switch can only make the same firing lane available sooner.
	for (int n = 0; n < Num_triggers; ++n) {
		if (n == entry || timers[n] || leaves[n])
			continue;
		const auto &other = Triggers[n];
		for (int i = 0; i < other.num_links && i < MAX_WALLS_PER_LINK; ++i) {
			const int room = other.seg[i], side = other.side[i];
			if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
				continue;
			const int wall = Segments[room].sides[side].wall_num;
			const int child = linked_trigger(other, i);
			if ((child >= 0 && (timers[child] || leaves[child])) ||
			    (wall >= 0 && wall < Num_walls && controller[wall] >= 0 &&
			     (other.type != TT_OPEN_WALL || (other.flags & 16))))
				return false;
		}
	}
	if (xl_object_actions_affect_cycle(controller.data(), timers.data(), leaves.data()))
		return false;
	for (int wall = 0; wall < Num_walls; ++wall) {
		if (controller[wall] < 0)
			continue;
		// A permanent open-wall switch can remove this door during flight.
		// Its paired faces and every other action have been checked above.
		if (active_cycle && Walls[wall].type == WALL_OPEN) {
			windows[wall] = shortest;
			continue;
		}
		const fix animation = WallAnims[Walls[wall].clip_num].play_time;
		if (animation <= 0)
			continue;
		windows[wall] = (std::max) (0, shortest - int((std::int64_t(animation) * 1000 + F1_0 - 1) / F1_0));
	}
	return true;
}

// A return master can open a passage, change the texture on its outbound
// portal, disable that portal, update the spawn, and send the pilot back.
int return_master_teleport(int root, int &opening, int &disabled)
{
	const auto &master = Triggers[root];
	if (master.type != 31 || master.value != 0 || (master.flags & ~TF_NO_MESSAGE) ||
	    delayed(master) || master.num_links < 4 || master.num_links > 5)
		return -1;
	int travel = -1, spawn = -1, texture = -1;
	opening = disabled = -1;
	for (int link = 0; link < master.num_links; ++link) {
		const int child = linked_trigger(master, link);
		if (child < 0)
			return -1;
		const auto &action = Triggers[child];
		if ((action.flags & ~TF_NO_MESSAGE) || delayed(action) || action.num_links < 1 || action.num_links > MAX_WALLS_PER_LINK)
			return -1;
		switch (action.type) {
			case 14:
				if (travel >= 0 || !xl_wall_teleport_target_count(&action))
					return -1;
				travel = child;
				break;
			case 28:
				if (spawn >= 0 || !route_spawn_points(action))
					return -1;
				spawn = child;
				break;
			case TT_OPEN_WALL:
				if (opening >= 0)
					return -1;
				for (int i = 0; i < action.num_links; ++i) {
					const int room = action.seg[i], side = action.side[i];
					if (room < 0 || room >= Num_segments || side < 0 || side >= 6 ||
					    Segments[room].children[side] < 0 || Segments[room].sides[side].wall_num < 0)
						return -1;
				}
				opening = child;
				break;
			case 19:
				if (texture >= 0 || action.num_links != 1 || !xl_trigger_texture_valid(&action))
					return -1;
				texture = child;
				break;
			case 33:
				if (disabled >= 0 || (disabled = linked_trigger(action, 0)) < 0)
					return -1;
				// Additional negative-side targets control only sound or visual effects.
				for (int i = 1; i < action.num_links; ++i)
					if (action.side[i] >= 0)
						return -1;
				break;
			default:
				return -1;
		}
	}
	if (opening < 0 || spawn < 0 || disabled < 0 ||
	    (texture >= 0 && linked_trigger(Triggers[texture], 0) != disabled))
		return -1;
	return travel;
}

} // namespace

#ifdef DXX_XL_DEVELOPER_PROBE
extern "C" void xl_wall_trigger_set_operation_observer(void (*observer)(int, int, int))
{
	operation_observer = observer;
}
#endif

extern "C" void xl_wall_trigger_reset(void)
{
	route_wall_roots.clear();
	activated.fill(false);
	scheduled.fill({});
	object_destinations.fill(0);
}

extern "C" int xl_wall_trigger_stock_active(void)
{
	return stock_bypass >= 0;
}

extern "C" int xl_trigger_cue_enabled(const trigger *action, int sound)
{
	if (!xl_level_extensions_active() || !action) return 1;
	const int slot = sound == SOUND_FORCEFIELD_OFF ? 0 : sound == SOUND_WALL_REMOVED ? 1
	                                                                                 : -1;
	if (slot < 0) return 1;
	const bool enabled = xl_compat::trigger_cue_enabled(action->flags, slot ? xl_compat::TriggerCue::IllusionOff : xl_compat::TriggerCue::ForcefieldOff);
#if defined(INTROSPECT_ON) || defined(DXX_XL_DEVELOPER_PROBE)
	++cue_queries[slot][enabled ? 1 : 0];
#endif
	return enabled;
}

extern "C" std::uint64_t xl_trigger_cue_queries(int sound, int enabled)
{
#if defined(INTROSPECT_ON) || defined(DXX_XL_DEVELOPER_PROBE)
	const int slot = sound == SOUND_FORCEFIELD_OFF ? 0 : sound == SOUND_WALL_REMOVED ? 1
	                                                                                 : -1;
	if (slot >= 0 && (enabled == 0 || enabled == 1)) return cue_queries[slot][enabled];
#else
	(void) sound;
	(void) enabled;
#endif
	return 0;
}

extern "C" void xl_wall_trigger_exit(void)
{
	xl_speed_boost_stop(Players[Player_num].objnum);
	if (depth >= 0) {
		++exit_generation;
#ifdef DXX_XL_DEVELOPER_PROBE
		// The stock leaf has passed its exit gates and is about to tear down this level
		if (stock_bypass >= 0) observe_operation(stock_bypass, stock_bypass_shot, true);
#endif
	}
}

extern "C" void xl_wall_trigger_bind_effect_targets(void)
{
	// The stock loader skips these mixed wall/object lists. Preserve the source
	// wall back-pointers for positive sides without interpreting negative sides
	// as geometry. Later authored triggers retain precedence
	for (int index = 0; index < Num_triggers; ++index) {
		const auto &action = Triggers[index];
		if (action.type != 32 && action.type != 33) continue;
		for (int link = 0; link < action.num_links; ++link) {
			const int segment = action.seg[link], side = action.side[link];
			if (segment < 0 || segment > Highest_segment_index || side < 0 || side >= 6) continue;
			const int wall = Segments[segment].sides[side].wall_num;
			if (wall >= 0 && wall < Num_walls && index > wall_trigger_index(Walls[wall].controlling_trigger))
				Walls[wall].controlling_trigger = static_cast<sbyte>(index);
		}
	}
}

bool xl_route_terminal_destination(int destination)
{
	if (!xl_level_extensions_active() || EMULATING_D1 || (Game_mode & GM_MULTI) || Current_level_num <= 0)
		return false;
	if (xl_mission_progress_active())
		return destination > Last_level;
	return Current_level_num == Last_level && destination == Last_level + 1;
}

xl_route_wall_action xl_route_action_at(int segment, int side)
{
	if (!xl_level_extensions_active() || segment < 0 || segment >= Num_segments || side < 0 || side >= 6)
		return {};
	const int wall = Segments[segment].sides[side].wall_num;
	if (wall < 0 || wall >= Num_walls)
		return {};
	const int index = wall_trigger_index(Walls[wall].trigger);
	if (index < 0 || index >= Num_triggers)
		return {};
	const auto &action = Triggers[index];
	if ((action.flags & TF_DISABLED) || delayed(action))
		return { xl_route_action_kind::none, index, -1, -1, action.value };
	if (action.type == TT_EXIT && !EMULATING_D1 && Current_level_num > 0) {
		const int destination = xl_compat::mission_exit_destination(false, xl_source_level_version(), Current_level_num, Entered_from_level, action.value, Next_level_num);
		const bool terminal = xl_route_terminal_destination(destination);
		if (destination > 0 && (terminal || (destination <= Last_level && xl_mission_progress_state(destination) >= 0)))
			return { xl_route_action_kind::exit, index, destination, -1, action.value };
	}
	if (action.type == TT_EXIT && !EMULATING_D1 && !(Game_mode & GM_MULTI) && Current_level_num < 0)
		return { xl_route_action_kind::secret_return, index, -1, -1, action.value };
	if (action.type == TT_SECRET_EXIT && !EMULATING_D1 && !(Game_mode & GM_MULTI) &&
	    !is_SHAREWARE && !is_MAC_SHARE && Current_level_num > 0) {
		const int destination = find_secret_level_destination(Current_level_num);
		if (destination < 0 && !p_secret_level_destroyed())
			return { xl_route_action_kind::exit, index, destination, -1, action.value };
	}
	if (action.type == 15 && action.num_links >= 0 && action.num_links <= MAX_WALLS_PER_LINK) {
		if (!action.value || !action.num_links)
			return { xl_route_action_kind::release, index, -1, -1, action.value };
		if (action.seg[0] >= 0 && action.seg[0] < Num_segments && action.side[0] >= 0 && action.side[0] < 6)
			return { xl_route_action_kind::boost, index, action.seg[0], action.side[0], action.value };
	}
	int transport = action.type == 31 ? master_contact_teleport(index, false) : index;
	if (transport < 0 && action.type == 31) {
		int opening, disabled;
		transport = return_master_teleport(index, opening, disabled);
	}
	if (transport < 0)
		return { xl_route_action_kind::none, index, -1, -1, action.value };
	const auto &travel = Triggers[transport];
	const int landing_count = xl_wall_teleport_target_count(&travel);
	if (landing_count > 0 && !(Game_mode & GM_MULTI) && !(travel.flags & ~supported_flags)) {
		xl_route_wall_action result{ xl_route_action_kind::teleport, index, -1, -1, travel.value };
		result.transport_trigger = transport;
		result.landings.reserve(landing_count);
		for (int i = 0; i < landing_count; ++i)
			result.landings.push_back({ travel.seg[i], travel.side[i] });
		if (landing_count == 1) {
			result.destination = result.landings.front().segment;
			result.target_side = result.landings.front().side;
		}
		return result;
	}
	return { xl_route_action_kind::none, index, -1, -1, action.value };
}

namespace
{
bool opens_route_gate(int type)
{
	return type == TT_UNLOCK_DOOR || type == TT_OPEN_WALL || type == TT_OPEN_DOOR;
}

int route_gate_reverse_wall(int segment, int side)
{
	const int child = Segments[segment].children[side];
	if (child < 0 || child >= Num_segments)
		return -1;
	const int reverse_side = find_connect_side(&Segments[segment], &Segments[child]);
	return reverse_side < 0 ? -1 : Segments[child].sides[reverse_side].wall_num;
}

void index_gate_root(int root_wall, int index, int depth, std::array<bool, MAX_TRIGGERS> &seen)
{
	if (index < 0 || index >= Num_triggers || index >= MAX_TRIGGERS || depth >= 16 || seen[index])
		return;
	seen[index] = true;
	const auto &action = Triggers[index];
	const int links = std::clamp(int(action.num_links), 0, MAX_WALLS_PER_LINK);
	if (opens_route_gate(action.type) || ((action.flags & 16) && opens_route_gate(opposite(action.type)))) {
		const auto index_wall = [root_wall](int wall) {
			if (wall >= 0 && wall < Num_walls && (route_wall_roots[wall].empty() || route_wall_roots[wall].back() != root_wall))
				route_wall_roots[wall].push_back(root_wall);
		};
		const bool opens_both_faces = action.type == TT_OPEN_WALL || ((action.flags & 16) && opposite(action.type) == TT_OPEN_WALL);
		for (int link = 0; link < links; ++link) {
			const int segment = action.seg[link], side = action.side[link];
			if (segment < 0 || segment >= Num_segments || side < 0 || side >= 6)
				continue;
			const int wall = Segments[segment].sides[side].wall_num;
			if (wall < 0 || wall >= Num_walls)
				continue;
			index_wall(wall);
			if (opens_both_faces)
				index_wall(route_gate_reverse_wall(segment, side));
		}
	}
	if (action.type == 31)
		for (int link = 0; link < links; ++link)
			index_gate_root(root_wall, linked_trigger(action, link), depth + 1, seen);
}

int gate_trigger_effect(int index, int segment, int side, int depth, std::array<bool, MAX_TRIGGERS> &seen)
{
	if (index < 0 || index >= Num_triggers || index >= MAX_TRIGGERS || depth >= 16 || seen[index])
		return 0;
	seen[index] = true;
	const auto &action = Triggers[index];
	if (action.flags & TF_DISABLED)
		return 0;
	const int links = std::clamp(int(action.num_links), 0, MAX_WALLS_PER_LINK);
	if (opens_route_gate(action.type)) {
		for (int link = 0; link < links; ++link) {
			const int linked_segment = action.seg[link], linked_side = action.side[link];
			if (linked_segment == segment && linked_side == side)
				return action.type == TT_UNLOCK_DOOR ? 1 : 2;
			if (action.type == TT_OPEN_WALL && linked_segment >= 0 && linked_segment < Num_segments &&
			    linked_side >= 0 && linked_side < 6 && Segments[linked_segment].sides[linked_side].wall_num >= 0 &&
			    route_gate_reverse_wall(linked_segment, linked_side) == Segments[segment].sides[side].wall_num)
				return 2;
		}
	}
	if (action.type == 31) {
		for (int link = 0; link < links; ++link) {
			const int effect = gate_trigger_effect(linked_trigger(action, link), segment, side, depth + 1, seen);
			if (effect)
				return effect;
		}
	}
	return 0;
}
} // namespace

bool xl_action_can_disable_trigger(const trigger &action, int target)
{
	if (action.type != 33 && !(action.type == 32 && (action.flags & 16)))
		return false;
	for (int link = 0; link < std::clamp(int(action.num_links), 0, MAX_WALLS_PER_LINK); ++link)
		if (linked_trigger(action, link) == target)
			return true;
	return false;
}

static bool flyable_contact_source(int wall)
{
	const auto &source = Walls[wall];
	const int segment = source.segnum, side = source.sidenum;
	return (source.type == WALL_OPEN || source.type == WALL_ILLUSION) &&
	       segment >= 0 && segment < Num_segments && side >= 0 && side < 6 &&
	       Segments[segment].sides[side].wall_num == wall && Segments[segment].children[side] >= 0 &&
	       Segments[segment].children[side] < Num_segments && !xl_blocked_segment(Segments[segment].children[side]) &&
	       (WALL_IS_DOORWAY(&Segments[segment], side) & WID_FLY_FLAG);
}

// Report uncertain teleports separately so a proposed walking leg cannot
// silently cross an active transport before it reaches the intended source.
static int contact_transport_destination(int wall, bool allow_multiple)
{
	if (wall < 0 || wall >= Num_walls)
		return -1;
	const auto &source = Walls[wall];
	const int trigger = wall_trigger_index(source.trigger);
	if (trigger < 0 || trigger >= Num_triggers ||
	    !xl_level_extensions_active() || (Game_mode & GM_MULTI) || (Triggers[trigger].flags & TF_DISABLED))
		return -1;
	if (Triggers[trigger].type != 14) {
		if (Triggers[trigger].type != 31)
			return -1;
		if (master_contact_teleport(trigger, false) < 0) {
			int opening, disabled;
			return allow_multiple && return_master_teleport(trigger, opening, disabled) >= 0 ? -2 : -1;
		}
		if (master_contact_teleport(trigger) < 0)
			return allow_multiple ? -2 : -1;
	}
	if (!flyable_contact_source(wall))
		return -2;
	const auto action = xl_route_action_at(source.segnum, source.sidenum);
	// The XL orientation flag applies to speed boosts. Teleports use the destination face.
	constexpr int orientation_flag = 32;
	if (action.kind != xl_route_action_kind::teleport || action.trigger != trigger || action.landings.empty() || ((!allow_multiple || Triggers[trigger].type != 14) && action.landings.size() != 1) ||
	    (Triggers[trigger].flags & ~(TF_NO_MESSAGE | orientation_flag)))
		return -2;
	for (int other = 0; other < Num_triggers; ++other)
		if (xl_action_can_disable_trigger(Triggers[other], trigger))
			return -2;
	if (xl_object_actions_can_disable_trigger(trigger))
		return -2;
	return action.landings.size() == 1 ? action.landings.front().segment : LEVEL_METADATA_ROUTE_MULTIPLE_LANDINGS;
}

extern "C" int xl_route_contact_transport_destination(int wall)
{
	return contact_transport_destination(wall, false);
}

extern "C" int xl_route_contact_master_transport_trigger(int wall, int *opening, int *disabled, unsigned char *avoid, int count)
{
	if (wall < 0 || wall >= Num_walls || (Game_mode & GM_MULTI) || !xl_level_extensions_active())
		return -1;
	const auto &surface = Walls[wall];
	if ((surface.type != WALL_OPEN && surface.type != WALL_ILLUSION) ||
	    surface.segnum < 0 || surface.segnum >= Num_segments || surface.sidenum < 0 || surface.sidenum >= 6 ||
	    Segments[surface.segnum].sides[surface.sidenum].wall_num != wall)
		return -1;
	const int root = wall_trigger_index(surface.trigger);
	if (root < 0 || root >= Num_triggers || !opening || !disabled)
		return -1;
	*opening = *disabled = -1;
	const int outward = master_contact_teleport(root, false, avoid, count);
	return outward >= 0 ? outward : return_master_teleport(root, *opening, *disabled);
}

// Return 1 for a repeatable crossing station, 2 for a mandatory startup
// operation. Only paired, persistent doors may change navigation.
// A contact can open the walls of an arrival chamber and restore the same
// walls after a fixed delay. The optional materializer changes no doors.
extern "C" int xl_route_temporary_wall_opening(int root, int *opening, int *duration)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || root < 0 || root >= Num_triggers ||
	    !opening || !duration)
		return 0;
	const auto &master = Triggers[root];
	if (master.type != 31 || master.value || delayed(master) || (master.flags & ~TF_NO_MESSAGE) ||
	    master.num_links < 2 || master.num_links > 3 || route_trigger_can_be_disabled(root))
		return 0;
	int open = -1, close = -1;
	for (int i = 0; i < master.num_links; ++i) {
		const int child = linked_trigger(master, i);
		if (child < 0)
			return 0;
		const auto &action = Triggers[child];
		if (action.flags & ~(TF_NO_MESSAGE | 8) || route_trigger_can_be_disabled(child) ||
		    action.num_links < 1 || action.num_links > MAX_WALLS_PER_LINK)
			return 0;
		switch (action.type) {
			case TT_MATCEN:
				if (delayed(action))
					return 0;
				break;
			case TT_OPEN_WALL:
				if (open >= 0 || delayed(action))
					return 0;
				open = child;
				break;
			case TT_CLOSE_WALL:
				if (close >= 0 || !delayed(action) || action.time <= 0 || scheduled[child].operated)
					return 0;
				close = child;
				break;
			default: return 0;
		}
	}
	if (open < 0 || close < 0 || Triggers[open].num_links != Triggers[close].num_links)
		return 0;
	const auto links = [](const trigger &t) {
		std::vector<std::pair<int, int>> result;
		for (int i = 0; i < t.num_links; ++i) {
			const int room = t.seg[i], side = t.side[i];
			if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
				return decltype(result){};
			const int wall = Segments[room].sides[side].wall_num;
			const int opposite = route_gate_reverse_wall(room, side);
			if (wall < 0 || wall >= Num_walls || opposite < 0 || opposite >= Num_walls ||
			    Walls[wall].type != WALL_CLOSED || Walls[opposite].type != WALL_CLOSED ||
			    Walls[wall].linked_wall >= 0 || Walls[opposite].linked_wall >= 0)
				return decltype(result){};
			result.emplace_back(room, side);
		}
		std::sort(result.begin(), result.end());
		return result;
	};
	const auto opened = links(Triggers[open]);
	if (opened.empty() || opened != links(Triggers[close]))
		return 0;
	*opening = open;
	*duration = Triggers[close].time;
	return 1;
}

extern "C" int xl_route_recurring_firing_windows(int root, int *milliseconds, int count)
{
	return xl_level_extensions_active() && !(Game_mode & GM_MULTI) && recurring_firing_windows(root, milliseconds, count);
}

extern "C" int xl_route_door_station_mode(int root)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || root < 0 || root >= Num_triggers)
		return 0;
	const auto &master = Triggers[root];
	const bool startup = (master.flags & 128) != 0;
	if (master.type != 31 || master.value || delayed(master) || master.num_links < 2 ||
	    master.num_links > MAX_WALLS_PER_LINK || route_trigger_can_be_disabled(root))
		return 0;
	const int allowed = startup ? (128 | TF_ONE_SHOT | TF_NO_MESSAGE) : (8 | TF_NO_MESSAGE);
	if ((master.flags & ~allowed) || (startup && (!(master.flags & TF_ONE_SHOT) || scheduled[root].operated)))
		return 0;
	bool opens = false, closes = false;
	for (int i = 0; i < master.num_links; ++i) {
		const int child = linked_trigger(master, i);
		if (child < 0)
			return 0;
		const auto &leaf = Triggers[child];
		if (leaf.type == 29 && !leaf.num_links)
			continue;
		if ((leaf.type != TT_OPEN_DOOR && leaf.type != TT_CLOSE_DOOR) ||
		    (leaf.flags & ~(TF_NO_MESSAGE | 8)) || delayed(leaf) ||
		    leaf.num_links < 1 || leaf.num_links > MAX_WALLS_PER_LINK || route_trigger_can_be_disabled(child))
			return 0;
		for (int j = 0; j < leaf.num_links; ++j) {
			const int room = leaf.seg[j], side = leaf.side[j];
			if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
				return 0;
			const int face = Segments[room].sides[side].wall_num;
			const int reverse = route_gate_reverse_wall(room, side);
			for (int wall : { face, reverse }) {
				if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR ||
				    Walls[wall].keys != KEY_NONE || Walls[wall].linked_wall >= 0 ||
				    (Walls[wall].flags & WALL_DOOR_AUTO))
					return 0;
			}
		}
		opens |= leaf.type == TT_OPEN_DOOR;
		closes |= leaf.type == TT_CLOSE_DOOR;
	}
	return opens && (startup ? !closes : closes) ? (startup ? 2 : 1) : 0;
}

extern "C" int xl_route_scan_contact_destination(int wall)
{
	return contact_transport_destination(wall, true);
}

// A direct spawn switch updates the respawn table without moving
// either actor. A master with the same child can also teleport.
extern "C" int xl_route_spawn_contact(int wall)
{
	if (!xl_level_extensions_active() || wall < 0 || wall >= Num_walls || !flyable_contact_source(wall))
		return 0;
	const auto &face = Walls[wall];
	if (face.type != WALL_OPEN || face.flags || (face.keys && face.keys != KEY_NONE))
		return 0;
	const int index = wall_trigger_index(face.trigger);
	return index >= 0 && index < Num_triggers && route_spawn_points(Triggers[index]);
}

// Consecutive turning boosts point at the next contact face.
// Leave releases, delayed actions and switches that can change
// state on contact to the normal trigger path.
extern "C" int xl_route_speed_boost_pair(int first, int next)
{
	if (!xl_level_extensions_active() || first == next || first < 0 || first >= Num_walls || next < 0 || next >= Num_walls)
		return 0;
	constexpr int orientation_flag = 32;
	for (int w : { first, next }) {
		const auto &face = Walls[w];
		const int index = wall_trigger_index(face.trigger);
		if (face.type != WALL_OPEN || face.flags || (face.keys && face.keys != KEY_NONE) ||
		    face.segnum < 0 || face.segnum >= Num_segments || face.sidenum < 0 || face.sidenum >= 6 ||
		    Segments[face.segnum].sides[face.sidenum].wall_num != w || index < 0 || index >= Num_triggers)
			return 0;
		const auto &action = Triggers[index];
		if (action.type != 15 || action.flags != orientation_flag || action.num_links != 1 ||
		    action.value < 1 || action.value > 10)
			return 0;
		const auto boost = xl_route_action_at(face.segnum, face.sidenum);
		if (boost.kind != xl_route_action_kind::boost)
			return 0;
		if (w == first && (boost.destination != Walls[next].segnum || boost.target_side != Walls[next].sidenum))
			return 0;
	}
	return Walls[first].trigger != Walls[next].trigger;
}

// A linkless release ends a boost. Its opposite face can point
// straight back through the same opening. Only the release direction
// is eligible for a change of approach.
extern "C" int xl_route_speed_release_pair(int room, int side, int child, int back)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || room < 0 || room >= Num_segments ||
	    child < 0 || child >= Num_segments || side < 0 || side >= 6 || back < 0 || back >= 6 ||
	    Segments[room].children[side] != child || Segments[child].children[back] != room)
		return 0;
	const int forward = Segments[room].sides[side].wall_num, reverse = Segments[child].sides[back].wall_num;
	for (int wall : { forward, reverse }) {
		if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_OPEN || Walls[wall].flags ||
		    (Walls[wall].keys && Walls[wall].keys != KEY_NONE) ||
		    Walls[wall].segnum != (wall == forward ? room : child) ||
		    Walls[wall].sidenum != (wall == forward ? side : back))
			return 0;
		const int index = wall_trigger_index(Walls[wall].trigger);
		if (index < 0 || index >= Num_triggers || Triggers[index].type != 15 || Triggers[index].flags ||
		    Triggers[index].num_links != (wall == forward ? 0 : 1))
			return 0;
	}
	const auto release = xl_route_action_at(room, side);
	const auto boost = xl_route_action_at(child, back);
	return release.kind == xl_route_action_kind::release && boost.kind == xl_route_action_kind::boost &&
	       boost.destination == room && boost.target_side == side;
}

// A live request observes eligibility changes on the actual triggers.
// Inspect only this contact and its direct links. The static scan needs
// a repeatability proof over all potential disablers, which can be costly.
extern "C" int xl_route_live_contact_destination(int wall, unsigned char *observed_trigger)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || wall < 0 || wall >= Num_walls)
		return -1;
	const int root = wall_trigger_index(Walls[wall].trigger);
	if (root < 0 || root >= Num_triggers || (Triggers[root].type != 14 && Triggers[root].type != 31))
		return -1;
	const auto &action = Triggers[root];
	int transport = root;
	if (action.type == 31) {
		int travel = -1, spawn = -1;
		for (int i = 0; i < action.num_links && i < MAX_WALLS_PER_LINK; ++i) {
			const int child = linked_trigger(action, i);
			if (child >= 0 && Triggers[child].type == 14)
				travel = child;
			else if (child >= 0 && Triggers[child].type == 28)
				spawn = child;
		}
		if (travel < 0)
			return -1;
		observed_trigger[travel] = 1;
		if (spawn >= 0)
			observed_trigger[spawn] = 1;
		// A timer or further effects require a separate route proof.
		transport = action.num_links == 2 ? master_contact_teleport(root, false) : -1;
	}
	observed_trigger[root] = 1;
	if (action.flags & TF_DISABLED)
		return -1;
	if (transport < 0 || !flyable_contact_source(wall))
		return -2;
	const auto &travel = Triggers[transport];
	constexpr int orientation_flag = 32;
	if (xl_wall_teleport_target_count(&travel) != 1 || delayed(travel) ||
	    (travel.flags & ~(TF_NO_MESSAGE | orientation_flag)) || xl_blocked_segment(travel.seg[0]))
		return -2;
	return travel.seg[0];
}

namespace
{
constexpr int xl_permanent_trigger = 8;

bool route_trigger_can_be_disabled(int target)
{
	for (int i = 0; i < Num_triggers; ++i)
		if (xl_action_can_disable_trigger(Triggers[i], target))
			return true;
	return xl_object_actions_can_disable_trigger(target);
}

bool route_door_links_valid(const trigger &action)
{
	for (int i = 0; i < action.num_links; ++i) {
		const int segment = action.seg[i], side = action.side[i];
		if (segment < 0 || segment > Highest_segment_index || side < 0 || side >= 6)
			return false;
		const int wall = Segments[segment].sides[side].wall_num;
		if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR ||
		    (action.type == TT_UNLOCK_DOOR && Walls[wall].keys != KEY_NONE))
			return false;
	}
	return true;
}

bool route_exterior_textures_only(const trigger &action)
{
	if (!xl_trigger_texture_valid(&action))
		return false;
	for (int i = 0; i < action.num_links; ++i) {
		const auto &segment = Segments[action.seg[i]];
		const int side = action.side[i];
		if (segment.children[side] != -1 || segment.sides[side].wall_num >= 0)
			return false;
	}
	return true;
}

// A lock and an opening on the same face require a final-state analysis.
// Keep them out of the single-opening index, including paired open-wall effects.
bool route_lock_overlaps_opening(const trigger &lock, const trigger &opening)
{
	for (int i = 0; i < opening.num_links; ++i) {
		const int segment = opening.seg[i], side = opening.side[i];
		if (segment < 0 || segment > Highest_segment_index || side < 0 || side >= 6)
			return true;
		const int front = Segments[segment].sides[side].wall_num;
		const int back = opening.type == TT_OPEN_WALL ? route_gate_reverse_wall(segment, side) : -1;
		for (int j = 0; j < lock.num_links; ++j) {
			const auto wall = Segments[lock.seg[j]].sides[lock.side[j]].wall_num;
			if (wall == front || wall == back)
				return true;
		}
	}
	return false;
}
} // namespace

xl_counted_gate_opening xl_route_counted_master_opening(int root)
{
	if (root < 0 || root >= Num_triggers)
		return {};
	const auto &master = Triggers[root];
	constexpr int autoplay = 128;
	if (master.type != 31 || !(master.flags & autoplay) ||
	    (master.flags & ~(autoplay | TF_DISABLED | TF_ONE_SHOT | TF_NO_MESSAGE)) ||
	    master.value < 0 || delayed(master) ||
	    master.num_links < 1 || master.num_links > MAX_WALLS_PER_LINK || route_trigger_can_be_disabled(root))
		return {};
	const bool awaiting_owners = master.value > 0;
	if (awaiting_owners ? !(master.flags & TF_DISABLED) || scheduled[root].operated
	                    : (master.flags & TF_DISABLED) && !scheduled[root].operated)
		return {};
	for (int index = 0; index < Num_triggers; ++index) {
		const auto &action = Triggers[index];
		if (action.type != 32 && !(action.type == 33 && (action.flags & 16)))
			continue;
		for (int link = 0; link < std::clamp(int(action.num_links), 0, MAX_WALLS_PER_LINK); ++link)
			if (linked_trigger(action, link) == root)
				return {};
	}
	std::vector<std::pair<int, bool>> children;
	xl_counted_gate_opening result;
	for (int link = 0; link < master.num_links; ++link) {
		const int child = linked_trigger(master, link);
		if (child < 0 || child >= Num_triggers)
			return {};
		const auto &action = Triggers[child];
		if (action.type != 31) {
			children.emplace_back(child, false);
			continue;
		}
		const bool timer_fired = !awaiting_owners && action.time == 0 && (action.flags & TF_DISABLED) &&
		                         scheduled[child].operated && scheduled[child].delay_ms >= 100;
		const bool valid_timer = action.time > 0 && delayed(action) && !(action.flags & TF_DISABLED) &&
		                         (!awaiting_owners || !scheduled[child].operated);
		if (result.timed_master >= 0 || (!valid_timer && !timer_fired) ||
		    (action.flags & ~(TF_NO_MESSAGE | TF_DISABLED)) || action.num_links < 1 || action.num_links > MAX_WALLS_PER_LINK ||
		    route_trigger_can_be_disabled(child))
			return {};
		if (!awaiting_owners && scheduled[root].operated && !scheduled[child].operated)
			return {};
		result.timed_master = child;
		for (int target = 0; target < action.num_links; ++target) {
			const int leaf = linked_trigger(action, target);
			if (leaf < 0 || leaf >= Num_triggers)
				return {};
			children.emplace_back(leaf, true);
		}
	}
	if (!awaiting_owners && result.timed_master < 0)
		return {};
	for (const auto &[child, timed] : children) {
		const auto &action = Triggers[child];
		if (action.num_links < 0 || action.num_links > MAX_WALLS_PER_LINK)
			return {};
		switch (action.type) {
			case TT_OPEN_WALL:
				if (result.opening >= 0 || delayed(action) || (action.flags & ~TF_NO_MESSAGE) ||
				    action.num_links == 0 || route_trigger_can_be_disabled(child) ||
				    (result.timed_master >= 0 && (!timed || action.num_links != 1)))
					return {};
				for (int target = 0; target < action.num_links; ++target) {
					const int segment = action.seg[target], side = action.side[target];
					if (segment < 0 || segment >= Num_segments || side < 0 || side >= 6 ||
					    Segments[segment].children[side] < 0)
						return {};
					const int wall = Segments[segment].sides[side].wall_num;
					if (wall < 0 || wall >= Num_walls ||
					    (Walls[wall].type != WALL_CLOSED &&
					     (awaiting_owners || Walls[wall].state != WALL_DOOR_CLOAKING)))
						return {};
					if (timed && Triggers[result.timed_master].time == 0 &&
					    (Walls[wall].state != WALL_DOOR_CLOAKING ||
					     (WALL_IS_DOORWAY(&Segments[segment], side) & WID_FLY_FLAG)))
						return {};
				}
				result.opening = child;
				break;
			case TT_OPEN_DOOR:
				if (result.opening >= 0 || result.timed_master >= 0 || delayed(action) ||
				    (action.flags & ~TF_NO_MESSAGE) || action.num_links == 0 ||
				    route_trigger_can_be_disabled(child) || !route_door_links_valid(action))
					return {};
				for (int target = 0; target < action.num_links; ++target) {
					const int segment = action.seg[target], side = action.side[target];
					const int wall = Segments[segment].sides[side].wall_num;
					const int reverse = route_gate_reverse_wall(segment, side);
					// The triggered face owns the opening and any auto-close timer.
					if (!(Walls[wall].flags & WALL_DOOR_LOCKED) ||
					    (Walls[wall].flags & WALL_DOOR_AUTO) || Walls[wall].keys != KEY_NONE ||
					    reverse < 0 || reverse >= Num_walls || Walls[reverse].type != WALL_DOOR ||
					    Walls[reverse].keys != KEY_NONE)
						return {};
				}
				result.opening = child;
				break;
			case TT_UNLOCK_DOOR:
				if (delayed(action) || (action.flags & ~(TF_NO_MESSAGE | xl_permanent_trigger)) ||
				    action.num_links == 0 || route_trigger_can_be_disabled(child) ||
				    !route_door_links_valid(action) ||
				    (!timed && result.timed_master >= 0) ||
				    (result.opening >= 0 && (!timed || result.opening != result.timed_master)))
					return {};
				// A direct unlock belongs to the last counted owner. A timer owns
				// the full group of unlocks after the scheduling delay.
				result.opening = timed ? result.timed_master : child;
				break;
			case TT_MATCEN:
			case TT_LIGHT_ON:
			case TT_LIGHT_OFF:
			case 29: // Level message.
			case 30: // Named sound.
				break;
			case 32:
			case 33:
				// Effect-object toggles cannot change a route or a trigger counter.
				if (std::any_of(action.side, action.side + action.num_links, [](int side) { return side >= 0; }))
					return {};
				break;
			default:
				return {};
		}
	}
	if (result.opening >= 0 && result.opening == result.timed_master &&
	    scheduled[result.timed_master].operated && Triggers[result.timed_master].time == 0)
		return {};
	return result;
}

static int route_master_opening_child(int root, bool timed_contact, int *pending, bool live_transport = false,
                                      unsigned char *observed = nullptr)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || root < 0 || root >= Num_triggers)
		return -1;
	const auto &master = Triggers[root];
	const bool scheduled_contact = timed_contact && scheduled[root].operated && scheduled[root].delay_ms >= 100;
	const bool finished_timer = scheduled_contact && master.time == 0 && (master.flags & TF_DISABLED);
	if (master.type != 31 || (master.flags & ~(TF_ONE_SHOT | TF_NO_MESSAGE | xl_permanent_trigger | (finished_timer ? TF_DISABLED : 0))) ||
	    master.num_links < 1 || master.num_links > MAX_WALLS_PER_LINK)
		return -1;
	if (timed_contact ? (!(master.flags & TF_ONE_SHOT) || (!delayed(master) && !finished_timer)) : delayed(master))
		return -1;
	int opening = -1, lock_count = 0;
	std::array<int, MAX_WALLS_PER_LINK> locks{};
	for (int link = 0; link < master.num_links; ++link) {
		const int child = linked_trigger(master, link);
		if (child < 0 || child >= Num_triggers)
			return -1;
		const auto &action = Triggers[child];
		// A live opening can watch eligibility changes instead of scanning
		// all potential disablers. Keep locks and texture edits out of this
		// proof because they may change other steps of the same request.
		if (observed) {
			observed[child] = 1;
			if (action.type != TT_OPEN_WALL && action.type != 33 &&
			    !((action.type == 29 || action.type == 30) && !action.num_links))
				return -1;
		}
		// A disabled, unlinked sound or message cannot change a passage.
		if (!timed_contact && (action.flags & TF_DISABLED) && !action.num_links &&
		    (action.type == 29 || action.type == 30))
			continue;
		// The first dispatch of an enabled one-shot wall opening still opens it.
		const int allowed = TF_NO_MESSAGE | xl_permanent_trigger |
		                    ((live_transport && action.type == TT_OPEN_WALL) ? TF_ONE_SHOT : 0);
		if (delayed(action) || (action.flags & ~allowed) ||
		    action.num_links < 0 || action.num_links > MAX_WALLS_PER_LINK)
			return -1;
		switch (action.type) {
			case TT_UNLOCK_DOOR:
				if (!route_door_links_valid(action)) return -1;
				[[fallthrough]];
			case TT_OPEN_WALL:
				if (opening >= 0 && opening != child) return -1;
				opening = child;
				break;
			case TT_LOCK_DOOR:
				if (!route_door_links_valid(action)) return -1;
				locks[lock_count++] = child;
				break;
			case 19: // Texture changes on exterior faces cannot alter a passage or switch.
				if (!route_exterior_textures_only(action)) return -1;
				break;
			case 33: // Object and sound disables cannot alter a passage.
				for (int i = 0; i < action.num_links; ++i) {
					if (action.side[i] < 0) continue;
					const int target = linked_trigger(action, i);
					if (!live_transport || target < 0 || target >= Num_triggers ||
					    Triggers[target].type != 30 || Triggers[target].num_links) return -1;
				}
				break;
			case 29: // Message
			case 30: // Sound
				break;
			default:
				return -1;
		}
	}
	if (opening < 0 || (!observed && (route_trigger_can_be_disabled(root) || route_trigger_can_be_disabled(opening))))
		return -1;
	if (timed_contact) {
		const auto &effect = Triggers[opening];
		if (effect.type != TT_OPEN_WALL || effect.num_links == 0)
			return -1;
		for (int link = 0; link < effect.num_links; ++link) {
			const int segment = effect.seg[link], side = effect.side[link];
			if (segment < 0 || segment >= Num_segments || side < 0 || side >= 6)
				return -1;
			const int wall = Segments[segment].sides[side].wall_num;
			const int reverse = route_gate_reverse_wall(segment, side);
			if (wall < 0 || wall >= Num_walls || reverse < 0 || reverse >= Num_walls ||
			    (Walls[wall].type != WALL_CLOSED && Walls[wall].type != WALL_CLOAKED &&
			     Walls[wall].type != WALL_OPEN))
				return -1;
		}
	}
	for (int i = 0; i < lock_count; ++i)
		if (route_trigger_can_be_disabled(locks[i]) || route_lock_overlaps_opening(Triggers[locks[i]], Triggers[opening]))
			return -1;
	if (pending)
		*pending = scheduled_contact;
	return opening;
}

bool xl_route_autoplay_queued(int index)
{
	return xl_level_extensions_active() && index >= 0 && index < Num_triggers && index < MAX_TRIGGERS &&
	       !scheduled[index].operated && (Triggers[index].flags & (128 | TF_DISABLED | 8)) == 128 && !delayed(Triggers[index]);
}

extern "C" int xl_route_trigger_pending(int index)
{
	return xl_level_extensions_active() && index >= 0 && index < Num_triggers && index < MAX_TRIGGERS &&
	       scheduled[index].operated && !(Triggers[index].flags & TF_DISABLED) && delayed(Triggers[index]);
}

extern "C" int xl_route_master_opening_child(int root)
{
	return route_master_opening_child(root, false, nullptr);
}

extern "C" int xl_route_live_master_opening_child(void *, int root, unsigned char *observed_trigger)
{
	return route_master_opening_child(root, false, nullptr, false, observed_trigger);
}

extern "C" int xl_route_transport_opening_child(int root)
{
	return route_master_opening_child(root, false, nullptr, true);
}

// A master dispatches its children in order. If its only navigation action
// is delayed, the child's clock owns the wait and its wall owns completion.
static int route_master_delayed_wall(int root, int *pending)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || root < 0 || root >= Num_triggers)
		return -1;
	const auto &master = Triggers[root];
	if (master.type != 31 || delayed(master) || (master.flags & ~TF_NO_MESSAGE) ||
	    master.num_links < 1 || master.num_links > MAX_WALLS_PER_LINK)
		return -1;
	int opening = -1;
	for (int i = 0; i < master.num_links; ++i) {
		const int child = linked_trigger(master, i);
		if (child < 0 || child >= Num_triggers)
			return -1;
		const auto &action = Triggers[child];
		if (action.num_links < 0 || action.num_links > MAX_WALLS_PER_LINK ||
		    (action.flags & ~(TF_NO_MESSAGE | xl_permanent_trigger | TF_DISABLED)))
			return -1;
		switch (action.type) {
			case TT_OPEN_WALL: {
				const auto &timer = scheduled[child];
				const bool finished = action.time == 0 && (action.flags & TF_DISABLED) &&
				                      timer.operated && timer.delay_ms >= 100;
				if (opening >= 0 || action.num_links < 1 || (action.flags & xl_permanent_trigger) ||
				    (!finished && ((action.flags & TF_DISABLED) || action.time < 100 || !delayed(action))))
					return -1;
				for (int link = 0; link < action.num_links; ++link) {
					const int room = action.seg[link], side = action.side[link];
					if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
						return -1;
					const int wall = Segments[room].sides[side].wall_num;
					const int reverse = route_gate_reverse_wall(room, side);
					if (wall < 0 || wall >= Num_walls || reverse < 0 || reverse >= Num_walls)
						return -1;
					for (const int face : { wall, reverse })
						if (Walls[face].type != WALL_CLOSED && Walls[face].type != WALL_CLOAKED &&
						    Walls[face].type != WALL_OPEN)
							return -1;
				}
				opening = child;
				break;
			}
			case 19:
				if (!route_exterior_textures_only(action)) return -1;
				break;
			case 31:
				for (int link = 0; link < action.num_links; ++link) {
					const int audio = linked_trigger(action, link);
					if (audio < 0 || audio >= Num_triggers ||
					    (Triggers[audio].type != 29 && Triggers[audio].type != 30))
						return -1;
				}
				break;
			case 29:
			case 30:
				break;
			default:
				return -1;
		}
	}
	if (opening < 0 || route_trigger_can_be_disabled(root) || route_trigger_can_be_disabled(opening))
		return -1;
	if (pending)
		*pending = scheduled[opening].operated && scheduled[opening].delay_ms >= 100;
	return opening;
}

extern "C" int xl_route_timed_contact_opening_child(int root, int *pending)
{
	const int child = route_master_opening_child(root, true, pending);
	return child >= 0 ? child : route_master_delayed_wall(root, pending);
}

std::vector<xl_route_gate> xl_route_wall_gates(int segment, int side)
{
	std::vector<xl_route_gate> result;
	if (!xl_level_extensions_active() || segment < 0 || segment >= Num_segments || side < 0 || side >= 6)
		return result;
	const int target_wall = Segments[segment].sides[side].wall_num;
	if (target_wall < 0 || target_wall >= Num_walls)
		return result;
	if (route_wall_roots.empty()) {
		route_wall_roots.resize(Num_walls);
		for (int wall = 0; wall < Num_walls; ++wall) {
			std::array<bool, MAX_TRIGGERS> seen = {};
			index_gate_root(wall, wall_trigger_index(Walls[wall].trigger), 0, seen);
		}
	}
	for (int wall : route_wall_roots[target_wall]) {
		const auto &source = Walls[wall];
		const int index = wall_trigger_index(source.trigger);
		if (index < 0 || index >= Num_triggers || source.segnum < 0 || source.segnum >= Num_segments ||
		    source.sidenum < 0 || source.sidenum >= 6)
			continue;
		std::array<bool, MAX_TRIGGERS> seen = {};
		const int value = gate_trigger_effect(index, segment, side, 0, seen);
		if (!value)
			continue;
		const int source_segment = source.segnum, source_side = source.sidenum;
		const bool normally_openable = source.type == WALL_DOOR && source.keys == KEY_NONE && !(source.flags & WALL_DOOR_LOCKED);
		const auto kind = Segments[source_segment].children[source_side] >= 0 &&
		                          (normally_openable || (WALL_IS_DOORWAY(&Segments[source_segment], source_side) & WID_FLY_FLAG))
		                      ? xl_route_gate_kind::contact
		                      : xl_route_gate_kind::shoot;
		// Native weapon impacts can only dispatch a trigger through its overlay
		if (kind == xl_route_gate_kind::shoot && !(Segments[source_segment].sides[source_side].tmap_num2 & 0x3fff))
			continue;
		result.push_back({ kind, source_segment, source_side, -1, -1, index, segment, side, value == 1 });
	}
	return result;
}

std::vector<xl_route_gate> xl_route_flight_gates(int segment, int side)
{
	auto result = xl_route_wall_gates(segment, side);
	if (!xl_level_extensions_active() || segment < 0 || segment >= Num_segments || side < 0 || side >= 6)
		return result;
	const int wall = Segments[segment].sides[side].wall_num;
	const int child = Segments[segment].children[side];
	if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR || !(Walls[wall].flags & WALL_DOOR_LOCKED) ||
	    child < 0 || child >= Num_segments)
		return result;
	const int reverse_side = find_connect_side(&Segments[segment], &Segments[child]);
	if (reverse_side < 0)
		return result;
	const int reverse_wall = Segments[child].sides[reverse_side].wall_num;
	if (reverse_wall < 0 || reverse_wall >= Num_walls || Walls[reverse_wall].type != WALL_DOOR || Walls[reverse_wall].keys != KEY_NONE)
		return result;
	if (Walls[reverse_wall].flags & WALL_DOOR_LOCKED) {
		const auto reverse_actions = xl_route_wall_gates(child, reverse_side);
		result.insert(result.end(), reverse_actions.begin(), reverse_actions.end());
	} else if (!(WALL_IS_DOORWAY(&Segments[segment], side) & WID_FLY_FLAG)) {
		result.push_back({ xl_route_gate_kind::open_door, child, reverse_side, -1, -1, -1, segment, side, false });
	}
	return result;
}

// XL reports the operation once, including on contact and removal.
// Use the action before alternation, independent of the target count.
void xl_announce_trigger_toggle(const trigger &action)
{
	if (!(action.flags & TF_NO_MESSAGE))
		HUD_init_message_literal(HM_DEFAULT, action.type == 32 ? "Triggers have been enabled!" : "Triggers have been disabled!");
}

// Object and wall chains share counted masters. Changing a count alone
// does not change whether a linked switch can be used
void xl_set_linked_trigger_enabled(int index, bool enabled)
{
	auto &target = Triggers[index];
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	const auto flags = target.flags;
#endif
	if (enabled) {
		if (target.type == 31 && target.value > 0) --target.value;
		if (target.type != 31 || target.value <= 0) target.flags &= ~TF_DISABLED;
	} else {
		target.flags |= TF_DISABLED;
		if (target.type == 31) target.value = static_cast<std::int32_t>(std::uint32_t(target.value) + 1u);
	}
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if ((flags ^ target.flags) & TF_DISABLED)
		escort_route_notify_trigger_eligibility_changed(index);
#endif
}

// Return -1 for ordinary engine dispatch; children retain the original actor
static int operate_wall(int index, int object_index, int shot, bool attached, int signature = -1, bool *route_notified = nullptr)
{
	if (!xl_level_extensions_active() || index < 0 || index >= Num_triggers) return -1;
	if (stock_bypass == index) return -1;
	if (depth > 15) return 1;
	auto &action = Triggers[index];
	const bool chain = action.type >= 31 && action.type <= 33;
	const bool resource = xl_compat::player_resource_action(action.type);
	if (!chain && action.type > 14 && action.type != 15 && action.type != 16 && !xl_compat::legacy_smoke_action(action.type) && action.type != 19 && action.type != 25 && action.type != 28 && action.type != 29 && action.type != 30 && action.type != 34 && action.type != 36 && !resource) return 1;
	if ((Game_mode & GM_MULTI) || (action.flags & TF_DISABLED) || index >= MAX_TRIGGERS || object_index < 0 || object_index >= MAX_OBJECTS) return 1;
	if (action.type == 19 && !xl_trigger_texture_valid(&action)) return 1;
	if (action.type == 25 && !xl_countdown_valid(&action)) return 1;
	if (action.type == 34 && !xl_disarm_action_valid(&action)) return 1;
	if (action.type == 36 && !xl_seismic_action_valid(&action)) return 1;
	const bool live = object_index <= Highest_object_index && (Objects[object_index].type == OBJ_PLAYER || xl_wall_teleport_actor(object_index)) && (signature < 0 || Objects[object_index].signature == signature);
	// Attached events outlive their owner; geometry work does not require an actor
	// Motion still requires the same live object, never a recycled slot
	if (!live && (!attached || signature < 0)) return 1;
	if (signature < 0) signature = Objects[object_index].signature;
	const int actor = live ? Objects[object_index].type : OBJ_NONE;
	const bool player = actor == OBJ_PLAYER;
	if (player) {
		if (object_index != Players[Player_num].objnum) return 1;
	} else if (!attached && action.type != 31 && action.type != 14 && action.type != 15) return 1;
	if ((action.flags & ~supported_flags) || action.num_links < 0 || action.num_links > MAX_WALLS_PER_LINK || (action.type == 28 && !action.num_links)) return 1;
	for (int i = 0; !resource && action.type != 25 && action.type != 29 && action.type != 30 && action.type != 34 && action.type != 36 && i < action.num_links; ++i)
		if ((action.type == 32 || action.type == 33) && action.side[i] < 0) continue;
		else if (action.seg[i] < 0 || action.seg[i] > Highest_segment_index || action.side[i] < 0 || action.side[i] >= 6) return 1;
	TriggerDepth scope;
	const auto entry_exit = exit_generation;
	if (!depth && !attached && action.type != 14 && action.type != 15) {
		input_demo_environment_clock clock{};
		xl_input_demo_observe("wall_trigger", index, &clock);
		// Pinned CTrigger::Operate consumes cached integer SDL milliseconds
		const auto now = std::int64_t(clock.cached_ms);
		if (activated[index] && now - last_activation[index] < 750) return 1;
		activated[index] = true;
		last_activation[index] = now;
	}
	auto &state = scheduled[index];
	if (!state.operated) {
		state.operated = true;
		state.started = GameTime64;
		state.object = object_index;
		state.shot = shot;
		state.attached = attached;
		state.signature = signature;
		if (delayed(action)) {
			if (action.time > 0) state.delay_ms = action.time;
			else {
				const int tenth = -action.time / 10;
				state.delay_ms = tenth + tenth * (d_rand() % 10);
			}
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			escort_route_note_trigger_schedule(index);
#endif
		}
	}
	if (delayed(action) && GameTime64 - state.started < delay_ticks(state.delay_ms)) {
		activated[index] = false;
		return 1;
	}
	bool notified = false;
	if (action.type == TT_EXIT) {
		MissionExitWorld world{ action, action.flags, index, shot };
		if (xl_compat::operate_mission_exit(world, player ? Player_num : -1, world.flags, action.value)) return 1;
	} else if (action.type == 16 || xl_compat::legacy_smoke_action(action.type)) {
		// Pinned CAMERA and legacy smoke dispatch have no action; retain scheduling and post-action flags
	} else if (action.type == 25) {
		xl_countdown_action(&action);
	} else if (action.type == 36) {
		xl_seismic_action(&action);
	} else if (action.type == 34) {
		xl_disarm_action(&action);
	} else if (action.type == 29) {
		xl_message_action(&action);
	} else if (action.type == 30) {
		xl_named_audio_action(&action, index);
	} else if (action.type == 19) {
		xl_trigger_texture_action(&action);
	} else if (action.type == 28) {
		xl_spawn_action(&action);
	} else if (action.type == 15) {
		if (live) xl_speed_boost_action(&action, index, object_index, shot);
	} else if (resource) {
		xl_player_resource_trigger(&action);
	} else if (action.type == 14) {
		// A dead player's teleport skips motion but still reaches post-action flags
		if (attached) {
			if (live) xl_object_teleport_action(&action, object_index, &object_destinations[index]);
		} else {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			// Player teleports report a trigger event only for selected activations
			const auto generation = escort_get_route_trigger_generation();
#endif
			xl_wall_teleport_action(index, object_index, shot);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			notified = generation != escort_get_route_trigger_generation();
#endif
		}
	} else if (!chain && attached) {
		xl_object_classic_action(&action);
	} else if (!chain) {
		const int previous = stock_bypass;
#ifdef DXX_XL_DEVELOPER_PROBE
		const int previous_shot = stock_bypass_shot;
		stock_bypass_shot = shot;
#endif
		stock_bypass = index;
		// Successful stock dispatch already reports this trigger
		notified = check_trigger_sub(index, Player_num, shot) == 0;
		stock_bypass = previous;
#ifdef DXX_XL_DEVELOPER_PROBE
		stock_bypass_shot = previous_shot;
#endif
		if (exit_generation != entry_exit) return 1;
		// XL announces a shot even when the wall was already illusory.
		if (notified && action.type == TT_ILLUSORY_WALL && shot && !(action.flags & TF_NO_MESSAGE))
			HUD_init_message_literal(HM_DEFAULT, "Creating Illusion!");
	}
	for (int i = 0; chain && i < action.num_links; ++i) {
		if (action.type != 31 && action.side[i] < 0) {
			// Source stops this target loop at a missing/non-effect object, then
			// Operate still applies the action's one-shot/alternate flags
			if (!xl_ambient_object_set_enabled(action.seg[i], action.type == 32) && !xl_particle_object_set_enabled(action.seg[i], action.type == 32) && !xl_lightning_object_set_enabled(action.seg[i], action.type == 32)) break;
			continue;
		}
		const int target_index = linked_trigger(action, i);
		if (target_index < 0) continue;
		if (action.type == 31) {
			if (attached) operate_wall(target_index, object_index, 0, true, signature);
			else if (player) {
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				// The child reports its own index. A companion following this
				// contact also needs the identity of the entrance the pilot used.
				const int from = Objects[object_index].segnum;
				const bool entrance = !depth && !shot && action.num_links == 2 &&
				                      escort_get_route_goal_objective_trigger() == index &&
				                      escort_get_route_goal_activation_kind() == LEVEL_METADATA_ROUTE_ACTIVATION_ENTER_TELEPORT &&
				                      master_contact_teleport(index, false) == target_index;
#endif
				check_trigger_sub(target_index, Player_num, 0);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				if (entrance && exit_generation == entry_exit && Objects[object_index].segnum != from)
					escort_route_notify_trigger_changed(index);
#endif
			} else xl_wall_trigger(target_index, object_index, 0);
			if (exit_generation != entry_exit) return 1;
		} else {
			xl_set_linked_trigger_enabled(target_index, action.type == 32);
			if (action.type == 32 && (action.flags & (8 | TF_DISABLED)) == 8) state.operated = false;
		}
	}
	if (action.type == 32 || action.type == 33)
		xl_announce_trigger_toggle(action);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	const auto type = action.type;
	const auto flags = action.flags;
#endif
	if (action.flags & TF_ONE_SHOT) action.flags |= TF_DISABLED;
	if (action.flags & 16) action.type = opposite(action.type);
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (!notified && (type != action.type || ((flags ^ action.flags) & TF_DISABLED))) {
		escort_route_notify_trigger_eligibility_changed(index);
		notified = true;
	}
#endif
	if (route_notified) *route_notified = notified;
#ifdef DXX_XL_DEVELOPER_PROBE
	if (exit_generation == entry_exit) observe_operation(index, shot, false);
#endif
	xl_preview_trigger_result(index, shot, 0);
	return 0;
}

extern "C" int xl_wall_trigger(int index, int object_index, int shot)
{
	return operate_wall(index, object_index, shot, false);
}
extern "C" int xl_wall_has_permanent_trigger(int wall_index)
{
	if (!xl_level_extensions_active() || wall_index < 0 || wall_index >= Num_walls) return 0;
	const int index = wall_trigger_index(Walls[wall_index].trigger);
	// Pinned XL TF_PERMANENT preserves a shootable panel and its light
	return index >= 0 && index < Num_triggers && (Triggers[index].flags & xl_permanent_trigger);
}
extern "C" uint64_t xl_wall_trigger_generation(void)
{
	return exit_generation;
}

extern "C" int xl_object_master_action(const trigger *action, int object_index)
{
	if (!xl_level_extensions_active() || !action || depth > 15 || !xl_wall_teleport_actor(object_index)) return 1;
	TriggerDepth scope;
	for (int link = 0; link < action->num_links; ++link) {
		const int child = linked_trigger(*action, link);
		if (child >= 0) operate_wall(child, object_index, 0, true);
	}
	return 0;
}

extern "C" int xl_object_master_supported(const trigger *action)
{
	if (!action) return 0;
	std::array<bool, MAX_TRIGGERS> seen{};
	std::array<int, MAX_TRIGGERS> pending{};
	int count = 0;
	const auto add = [&](const trigger &master) {
		for (int link = 0; link < master.num_links; ++link) {
			const int child = linked_trigger(master, link);
			if (child >= 0 && child < MAX_TRIGGERS && !seen[child]) {
				seen[child] = true;
				pending[count++] = child;
			}
		}
	};
	add(*action);
	while (count) {
		const auto &child = Triggers[pending[--count]];
		if (child.type == 14 && child.num_links > 1) {
			bool distinct = false;
			for (int i = 1; i < child.num_links; ++i) distinct |= child.seg[i] != child.seg[0];
			if (!distinct) return 0;
		}
		if (child.type == 31) add(child);
	}
	return 1;
}

static void consume_scheduled_trigger(int index, bool route_notified)
{
	auto &action = Triggers[index];
	if (action.flags & TF_DISABLED) return;
	action.flags |= TF_DISABLED;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
	if (!route_notified) escort_route_notify_trigger_eligibility_changed(index);
#endif
}

extern "C" void xl_wall_trigger_frame(void)
{
	if (!xl_level_extensions_active()) return;
	xl_named_audio_frame();
	xl_message_frame();
	for (int index = 0; index < Num_triggers && index < MAX_TRIGGERS; ++index) {
		auto &action = Triggers[index];
		if (action.flags & TF_DISABLED) continue;
		auto &state = scheduled[index];
		const auto generation = exit_generation;
		if ((action.flags & 128) && !state.operated && (delayed(action) || !(action.flags & 8))) {
			bool notified = false;
			operate_wall(index, Players[Player_num].objnum, 0, false, -1, &notified);
			if (exit_generation != generation) return;
			if (!delayed(action)) consume_scheduled_trigger(index, notified);
		}
		xl_named_audio_wall_frame(index);
		if (state.operated && delayed(action) && GameTime64 - state.started >= delay_ticks(state.delay_ms)) {
			bool notified = false;
			operate_wall(index, state.object, state.shot, state.attached, state.signature, &notified);
			if (exit_generation != generation) return;
			if (action.flags & 8) {
				state.operated = false;
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
				// Attached effects or a rejected actor can rearm without a stock event.
				if (!notified) escort_route_note_trigger_schedule(index);
#endif
			} else {
				action.time = 0;
				consume_scheduled_trigger(index, notified);
			}
		}
	}
	xl_object_trigger_frame();
	xl_speed_boost_frame();
}

extern "C" int xl_wall_trigger_state(int index, xl_trigger_state *result)
{
	if (!xl_level_extensions_active() || !result || index < 0 || index >= Num_triggers || index >= MAX_TRIGGERS) return 0;
	const auto &state = scheduled[index];
	*result = state.operated ? xl_trigger_state{ GameTime64 - state.started, state.delay_ms, state.object, state.shot, 1 } : xl_trigger_state{ 0, -1, -1, 0, 0 };
	result->destination = object_destinations[index];
	result->attached = state.operated && state.attached;
	result->signature = state.operated ? state.signature : 0;
	result->cooldown_active = activated[index];
	// All ages at or above 750 ms have the same next-activation behavior
	result->cooldown_age_ms = activated[index] ? int(std::clamp(cooldown_clock() - last_activation[index], std::int64_t(0), std::int64_t(750))) : 0;
	return 1;
}

extern "C" int xl_wall_trigger_restore(const xl_trigger_state *states, int count)
{
	return xl_wall_trigger_restore_mode(states, count, 1);
}

extern "C" int xl_wall_trigger_restore_mode(const xl_trigger_state *states, int count, int apply)
{
	if (!xl_level_extensions_active() || (!states && count) || count != Num_triggers || count < 0 || count > MAX_TRIGGERS) return 0;
	for (int i = 0; i < count; ++i) {
		const auto &state = states[i];
		const auto &action = Triggers[i];
		const bool resource = xl_compat::player_resource_action(action.type);
		if (action.type == 19 && !xl_trigger_texture_valid(&action)) return 0;
		if (action.type == 25 && !xl_countdown_valid(&action)) return 0;
		if (action.type == 34 && !xl_disarm_action_valid(&action)) return 0;
		if (action.type == 36 && !xl_seismic_action_valid(&action)) return 0;
		if ((action.type > 14 && action.type != 15 && action.type != 16 && !xl_compat::legacy_smoke_action(action.type) && action.type != 19 && action.type != 25 && action.type != 28 && action.type != 29 && action.type != 30 && action.type != 34 && action.type != 36 && !resource && (action.type < 31 || action.type > 33)) || (action.flags & ~supported_flags) || action.num_links < 0 || action.num_links > MAX_WALLS_PER_LINK || (action.type == 28 && !action.num_links)) return 0;
		for (int target = 0; !resource && action.type != 25 && action.type != 29 && action.type != 30 && action.type != 34 && action.type != 36 && target < action.num_links; ++target)
			if ((action.type == 32 || action.type == 33) && action.side[target] < 0) continue;
			else if (action.seg[target] < 0 || action.seg[target] > Highest_segment_index || action.side[target] < 0 || action.side[target] >= 6) return 0;
		if (state.destination < 0 || state.destination > Highest_segment_index) return 0;
		if (state.destination) {
			if (!xl_object_trigger_count() || action.type != 14) return 0;
			bool found = false;
			for (int link = 0; link < action.num_links; ++link) found |= action.seg[link] == state.destination;
			if (!found) return 0;
		}
		if (state.operated < 0 || state.operated > 1 || state.elapsed < 0 || state.elapsed > SAVE_EPOCH_MAX || state.delay_ms < -1 || state.delay_ms > 900000 || state.object < -1 || state.object >= MAX_OBJECTS || state.shot < 0 || state.shot > 1) return 0;
		if (state.attached < 0 || state.attached > 1 || state.signature < 0 || (state.attached && !xl_object_trigger_count())) return 0;
		if (!state.operated && (state.attached || state.signature)) return 0;
		if (!state.operated && (state.elapsed || state.delay_ms != -1 || state.object != -1 || state.shot)) return 0;
		if (state.cooldown_active < 0 || state.cooldown_active > 1 || state.cooldown_age_ms < 0 || state.cooldown_age_ms > 750 ||
		    (!state.cooldown_active && state.cooldown_age_ms)) return 0;
		if (state.operated && state.object < 0) return 0;
		// Earlier saves applied long mine shakes immediately. The
		// effect is already in the saved seismic state.
		if (state.operated && delayed(action) && !(action.type == 36 && state.delay_ms == -1)) {
			if (action.time > 0 && state.delay_ms != action.time) return 0;
			if (action.time < 0) {
				const int tenth = -action.time / 10;
				if (state.delay_ms < tenth || state.delay_ms > tenth * 10 || state.delay_ms % tenth) return 0;
			}
		}
	}
	if (!apply) return 1;
	const auto now = cooldown_clock();
	for (int i = 0; i < count; ++i) {
		const auto &state = states[i];
		scheduled[i] = { state.operated != 0, GameTime64 - state.elapsed, state.delay_ms, state.object, state.shot, state.attached != 0, state.signature };
		if (Triggers[i].type == 36 && delayed(Triggers[i]) && state.delay_ms == -1)
			scheduled[i] = {};
		object_destinations[i] = state.destination;
		activated[i] = state.cooldown_active != 0;
		last_activation[i] = now - state.cooldown_age_ms;
	}
	return 1;
}
