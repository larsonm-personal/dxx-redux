#include "object_trigger.h"
#include "route_wall_action.h"
#include "../effect_targets.h"
#include "preview.h"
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
#include "../capacity.h"
#include "boss_spawn.h"
#include "../trigger_flags.h"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>
extern "C" {
#include "inferno.h"
#include "object.h"
#include "player.h"
#include "powerup.h"
#include "weapon.h"
#include "game.h"
#include "hudmsg.h"
#include "gameseq.h"
#include "gameseg.h"
#include "segment.h"
#include "switch.h"
#include "wall.h"
#include "robot.h"
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
#include "guidebot_route_internal.h"
#endif
#include "rng_shared.h"
#include "boss_health_shared.h"
int xl_object_classic_action(const trigger *action);
int xl_object_master_action(const trigger *action, int object_index);
int xl_object_master_supported(const trigger *action);
}

namespace
{
struct ObjectAction {
	trigger action{};
	int authored_owner = -1, owner = -1, signature = -1, destination = 0;
	int audio_key = -1;
	bool operated = false;
};
std::vector<ObjectAction> actions, authored;
// Positive entries are one-based direct actions. Values below -1
// identify groups. Zero is absent and -1 is ambiguous.
struct CountedUnlock {
	int master, opening;
	std::vector<int> bindings;
};
std::vector<CountedUnlock> counted_unlocks;
short robot_unlock[DXX_XL_MAX_WALLS]{};
constexpr int flags_mask = xl_compat::trigger_flags_mask;

int opposite(int type)
{
	static constexpr int pairs[] = { 1, 0, 2, 3, 4, 6, 5, 8, 7, 10, 9, 11, 13, 12, 14 };
	return type <= 14 ? pairs[type] : type == 32 ? 33
	                              : type == 33   ? 32
	                                             : type;
}

// Match BuildObjTriggerRef's owner/type quicksort, including equal-key swaps
void sort_actions(int left, int right)
{
	int l = left, r = right;
	const auto median = actions[(l + r) / 2];
	const auto less = [](const ObjectAction &a, const ObjectAction &b) {
		return a.authored_owner < b.authored_owner || (a.authored_owner == b.authored_owner && a.action.type < b.action.type);
	};
	do {
		while (less(actions[l], median)) ++l;
		while (less(median, actions[r])) --r;
		if (l <= r) {
			if (l < r) std::swap(actions[l], actions[r]);
			++l;
			--r;
		}
	} while (l <= r);
	if (l < right) sort_actions(l, right);
	if (left < r) sort_actions(left, r);
}

bool bound(const ObjectAction &entry)
{
	return entry.owner >= 0 && entry.owner <= Highest_object_index &&
	       (xl_wall_teleport_actor(entry.owner) || (entry.action.type == 16 && (Objects[entry.owner].type == 16 || Objects[entry.owner].type == 20))) && Objects[entry.owner].signature == entry.signature;
}

void operate(ObjectAction &entry)
{
	auto &action = entry.action;
	if (!bound(entry) || (action.flags & TF_DISABLED)) return;
	// CTrigger::Operate rejects OBJ_CAMBOT and OBJ_EFFECT before recording operation or flags
	if (Objects[entry.owner].type == 16 || Objects[entry.owner].type == 20) return;
	if (action.type == 25 && !xl_countdown_valid(&action)) return;
	if (action.type == 34 && !xl_disarm_action_valid(&action)) return;
	if (action.type == 36 && !xl_seismic_action_valid(&action)) return;
	entry.operated = true;
	if (xl_compat::legacy_smoke_action(action.type)) {
		// Retain object-event bookkeeping and post-action flags around the empty body
	} else if (action.type == 29) xl_message_action(&action);
	else if (action.type == 30) xl_named_audio_action(&action, entry.audio_key);
	else if (action.type == 19) xl_trigger_texture_action(&action);
	else if (action.type == 25) xl_countdown_action(&action);
	else if (action.type == 34) xl_disarm_action(&action);
	else if (action.type == 36) xl_seismic_action(&action);
	else if (action.type == 28) xl_spawn_action(&action);
	else if (action.type == 15) xl_speed_boost_action(&action, -1, entry.owner, 0);
	else if (action.type == 14) xl_object_teleport_action(&action, entry.owner, &entry.destination);
	else if (action.type == 26) {
		xl_boss_spawn_action(entry.owner, action.num_links ? action.seg[0] : -1);
		// XL announces the attempt even when the boss is still on cooldown.
		if (!(action.flags & TF_NO_MESSAGE)) HUD_init_message_literal(HM_DEFAULT, "Robot is summoning help!");
	} else if (action.type == 31) xl_object_master_action(&action, entry.owner);
	else if (action.type == 32 || action.type == 33) {
		for (int link = 0; link < action.num_links; ++link) {
			if (action.side[link] < 0) {
				if (!xl_ambient_object_set_enabled(action.seg[link], action.type == 32) && !xl_particle_object_set_enabled(action.seg[link], action.type == 32) && !xl_lightning_object_set_enabled(action.seg[link], action.type == 32)) break;
				continue;
			}
			if (action.seg[link] < 0 || action.seg[link] > Highest_segment_index || action.side[link] >= 6) break;
			const auto wall = Segments[action.seg[link]].sides[action.side[link]].wall_num;
			if (wall < 0 || wall >= Num_walls) continue;
			const auto index = wall_trigger_index(Walls[wall].trigger);
			if (index < 0 || index >= Num_triggers) continue;
			xl_set_linked_trigger_enabled(index, action.type == 32);
			if (action.type == 32 && (action.flags & (8 | TF_DISABLED)) == 8) entry.operated = false;
		}
		xl_announce_trigger_toggle(action);
	} else xl_object_classic_action(&action);
	if (action.flags & TF_ONE_SHOT) action.flags |= TF_DISABLED;
	if (action.flags & 16) action.type = opposite(action.type);
}

float remaining_shields(const object &object)
{
	const auto &robot = Robot_info[object.id];
	fix maximum = robot.strength;
	if (robot.thief || robot.companion) maximum = d2_thief_or_companion_health_maximum(maximum, Current_level_num, Difficulty_level, robot.companion);
	else if (robot.boss_flag) maximum = boss_health_maximum_for_difficulty(maximum, Difficulty_level);
	if (maximum <= 0) return 1.0f;
	return std::clamp(float(object.shields) / float(maximum), 0.0f, 1.0f);
}
} // namespace

bool xl_object_actions_can_disable_trigger(int target)
{
	return std::any_of(authored.begin(), authored.end(), [target](const ObjectAction &entry) {
		return xl_action_can_disable_trigger(entry.action, target);
	});
}

bool xl_object_actions_affect_cycle(const int *walls, const unsigned char *timers, const unsigned char *leaves)
{
	for (const auto &entry : authored) {
		const auto &effect = entry.action;
		for (int i = 0; i < effect.num_links && i < MAX_WALLS_PER_LINK; ++i) {
			const int room = effect.seg[i], side = effect.side[i];
			if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
				continue;
			const int face = Segments[room].sides[side].wall_num;
			if (face < 0 || face >= Num_walls)
				continue;
			const int marker = wall_trigger_index(Walls[face].trigger);
			if (walls[face] >= 0 || (marker >= 0 && marker < Num_triggers && (timers[marker] || leaves[marker])))
				return true;
		}
	}
	return false;
}

// Cold metadata must cover every authored placement. After autoplay the real
// object and its signature determine which placement the pilot should visit.
extern "C" int xl_route_robot_placements(int owner, int *segments, int capacity)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || !segments ||
	    owner < 0 || owner > Highest_object_index || Objects[owner].type != OBJ_ROBOT)
		return 0;
	int count = 0;
	for (const auto &entry : actions) {
		const auto &effect = entry.action;
		if (entry.owner != owner || !bound(entry) || effect.type != 14)
			continue;
		if (count || effect.num_links < 1 || effect.num_links > MAX_WALLS_PER_LINK ||
		    effect.num_links > capacity || effect.time > 0 || (effect.flags & ~(128 | TF_NO_MESSAGE | TF_ONE_SHOT | TF_DISABLED)) ||
		    !(effect.flags & 128))
			return 0;
		if (entry.operated) {
			if (!(effect.flags & TF_DISABLED))
				return 0;
			segments[count++] = Objects[owner].segnum;
			continue;
		}
		if (effect.flags & TF_DISABLED)
			return 0;
		for (int i = 0; i < effect.num_links; ++i) {
			const int room = effect.seg[i];
			if (room < 0 || room >= Num_segments)
				return 0;
			segments[count++] = room;
		}
	}
	return count;
}

// A hostage may operate its own doors as well as advance a counted master.
// Only immediate, persistent, additive effects are safe to project together.
static bool hostage_door_action(const trigger &action)
{
	if ((action.type != TT_OPEN_DOOR && action.type != TT_UNLOCK_DOOR) ||
	    (action.flags & ~TF_ONE_SHOT) || action.time > 0 || action.num_links < 1 || action.num_links > MAX_WALLS_PER_LINK)
		return false;
	for (int i = 0; i < action.num_links; ++i) {
		const int room = action.seg[i], side = action.side[i];
		if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
			return false;
		const int wall = Segments[room].sides[side].wall_num;
		if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR ||
		    Walls[wall].linked_wall >= 0 || Walls[wall].keys != KEY_NONE ||
		    (action.type == TT_OPEN_DOOR && (Walls[wall].flags & WALL_DOOR_AUTO)))
			return false;
	}
	return true;
}

static bool hostage_counter_action(const trigger &action)
{
	if (action.type != 32 || (action.flags & ~TF_ONE_SHOT) || action.time > 0 || action.num_links != 1)
		return false;
	const int room = action.seg[0], side = action.side[0];
	if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
		return false;
	const int wall = Segments[room].sides[side].wall_num;
	return wall >= 0 && wall < Num_walls && xl_route_counted_master_opening(wall_trigger_index(Walls[wall].trigger)).opening >= 0;
}

static bool accessible_removal_owner(const object &object)
{
	if (object.type == OBJ_ROBOT || object.type == OBJ_CNTRLCEN || (object.type == OBJ_HOSTAGE && !(Game_mode & GM_MULTI))) return true;
	if (object.type != OBJ_POWERUP || (Game_mode & GM_MULTI) || Player_num < 0 || Player_num >= MAX_PLAYERS || object.id == POW_LASER) return false;
	for (int weapon = 0; weapon < MAX_PRIMARY_WEAPONS; ++weapon)
		if (object.id == Primary_weapon_to_powerup[weapon] && !(Players[Player_num].primary_weapon_flags & (1 << weapon)))
			return std::none_of(Objects, Objects + Highest_object_index + 1, [&](const auto &other) {
				return &other != &object && other.type == OBJ_POWERUP && other.id == object.id && !(other.flags & OF_SHOULD_BE_DEAD);
			});
	return false;
}

extern "C" int xl_route_robot_removal_countdown(int owner)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || owner < 0 || owner > Highest_object_index ||
	    Objects[owner].type != OBJ_ROBOT)
		return 0;
	int duration = 0;
	for (const auto &entry : actions) {
		const auto &action = entry.action;
		if (entry.owner != owner || action.type != 25 || !bound(entry) || entry.operated || (action.flags & TF_DISABLED))
			continue;
		if (duration || action.num_links != 0 || (action.flags & ~TF_ONE_SHOT) || action.time <= 0 || !xl_countdown_valid(&action))
			return 0;
		duration = action.time;
	}
	return duration;
}

extern "C" void xl_visit_object_removal_openings(void (*visit)(void *, int, int, int), void *context)
{
	if (!xl_level_extensions_active() || !visit || actions.empty())
		return;
	const auto safe_illusion_action = [](const trigger &action) {
		return action.type == TT_ILLUSORY_WALL && !(action.flags & ~TF_ONE_SHOT) &&
		       action.time <= 0 && action.num_links > 0 && action.num_links <= MAX_WALLS_PER_LINK;
	};
	const auto paired_illusion_texture = [&](const ObjectAction &entry) {
		const auto &texture = entry.action;
		if (texture.type != 19 || (texture.flags & ~TF_ONE_SHOT) || texture.time > 0 ||
		    texture.num_links <= 0 || texture.num_links > MAX_WALLS_PER_LINK ||
		    !xl_trigger_texture_valid(&texture))
			return false;
		for (int link = 0; link < texture.num_links; ++link) {
			if (std::none_of(actions.begin(), actions.end(), [&](const auto &other) {
				    if (other.owner != entry.owner || !bound(other) || !safe_illusion_action(other.action))
					    return false;
				    for (int target = 0; target < other.action.num_links; ++target)
					    if (texture.seg[link] == other.action.seg[target] &&
					        texture.side[link] == other.action.side[target])
						    return true;
				    return false;
			    }))
				return false;
		}
		return true;
	};
	const auto cosmetic_on_removal = [](const trigger &action) {
		if (action.type == 16 || action.type == 14 || action.type == TT_MATCEN)
			return true; // Camera and generators leave walls alone. Robot teleport fires on damage.
		if (action.type != 19 && action.type != TT_ILLUSION_OFF)
			return false;
		if ((action.flags & ~(TF_NO_MESSAGE | TF_ONE_SHOT)) || action.time > 0 || action.num_links < 1 ||
		    action.num_links > MAX_WALLS_PER_LINK || (action.type == 19 && !xl_trigger_texture_valid(&action)))
			return false;
		for (int link = 0; link < action.num_links; ++link) {
			const int room = action.seg[link], side = action.side[link];
			if (room < 0 || room >= Num_segments || side < 0 || side >= 6)
				return false;
			const auto &segment = Segments[room];
			const int wall = segment.sides[side].wall_num;
			if (action.type == 19 ? segment.children[side] >= 0 : wall < 0 || wall >= Num_walls || (Walls[wall].type != WALL_OPEN && Walls[wall].type != WALL_ILLUSION) || !(WALL_IS_DOORWAY(&Segments[room], side) & WID_FLY_FLAG))
				return false;
		}
		return true;
	};
	// A competing removal action can reverse a projected opening. The named
	// sound on a weapon pickup does not alter either side of its door.
	std::vector<unsigned char> ambiguous(Highest_object_index + 1);
	for (const auto &entry : actions) {
		if (!bound(entry) || (entry.action.flags & TF_DISABLED)) continue;
		const auto type = entry.action.type;
		const auto owner_type = Objects[entry.owner].type;
		if (owner_type == OBJ_HOSTAGE && (hostage_door_action(entry.action) || hostage_counter_action(entry.action) ||
		                                  (type == 29 && !entry.action.num_links && !(entry.action.flags & ~TF_ONE_SHOT))))
			continue;
		if (type == TT_OPEN_WALL) continue;
		if (owner_type == OBJ_ROBOT &&
		    ((type == TT_UNLOCK_DOOR && !(entry.action.flags & ~TF_ONE_SHOT) && entry.action.time <= 0) ||
		     xl_compat::legacy_smoke_action(type)))
			continue;
		if ((owner_type == OBJ_ROBOT || owner_type == OBJ_CNTRLCEN) &&
		    (safe_illusion_action(entry.action) || paired_illusion_texture(entry)))
			continue;
		if (owner_type == OBJ_CNTRLCEN && type == 25 && entry.action.num_links == 0 &&
		    !(entry.action.flags & ~TF_ONE_SHOT) && xl_countdown_valid(&entry.action))
			continue;
		if (owner_type == OBJ_ROBOT && type == 25 && xl_route_robot_removal_countdown(entry.owner) > 0)
			continue;
		// Type 26 spawns a robot on damage and does not alter the removal action's walls.
		if (owner_type == OBJ_ROBOT && (type == 26 || cosmetic_on_removal(entry.action))) continue;
		// The visitor below only reports ordinary doors that stay open.
		if (type == TT_OPEN_DOOR &&
		    (owner_type == OBJ_POWERUP || owner_type == OBJ_CNTRLCEN || owner_type == OBJ_ROBOT))
			continue;
		if (owner_type == OBJ_POWERUP && type == 30) continue;
		// A non-modal message on a robot's removal has no wall effects.
		if (owner_type == OBJ_ROBOT && type == 29 && entry.action.num_links == 0 &&
		    entry.action.time >= 0 && !(entry.action.flags & ~TF_ONE_SHOT))
			continue;
		ambiguous[entry.owner] = 1;
	}
	for (const auto &entry : actions) {
		const auto &action = entry.action;
		const bool illusory = safe_illusion_action(action);
		const bool unlock = action.type == TT_UNLOCK_DOOR && action.time <= 0;
		if ((action.type != TT_OPEN_WALL && action.type != TT_OPEN_DOOR && !illusory && !unlock) || (action.flags & ~TF_ONE_SHOT) ||
		    !bound(entry) || ambiguous[entry.owner] || !accessible_removal_owner(Objects[entry.owner]) ||
		    (Objects[entry.owner].flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)) ||
		    action.num_links < 0 || action.num_links > MAX_WALLS_PER_LINK)
			continue;
		if (action.type != TT_OPEN_DOOR && xl_route_robot_removal_countdown(entry.owner) > 0)
			continue;
		for (int i = 0; i < action.num_links; ++i) {
			const int segment = action.seg[i], side = action.side[i];
			if (segment < 0 || segment >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
				continue;
			const auto &source = Segments[segment];
			const int wall = source.sides[side].wall_num;
			if (source.children[side] < 0 || wall < 0 || wall >= Num_walls)
				continue;
			const auto &target = Walls[wall];
			if (action.type == TT_OPEN_DOOR && (target.type != WALL_DOOR || target.state != WALL_DOOR_CLOSED ||
			                                    (target.flags & WALL_DOOR_AUTO) || target.linked_wall >= 0))
				continue;
			if (illusory && (target.type != WALL_CLOSED || target.linked_wall >= 0 ||
			                 (Objects[entry.owner].type != OBJ_ROBOT && Objects[entry.owner].type != OBJ_CNTRLCEN)))
				continue;
			if (unlock && (target.type != WALL_DOOR || target.keys != KEY_NONE ||
			               !(target.flags & WALL_DOOR_LOCKED) || (Objects[entry.owner].type != OBJ_ROBOT && Objects[entry.owner].type != OBJ_HOSTAGE)))
				continue;
			visit(context, entry.owner, wall, action.type);
		}
	}
}

extern "C" void xl_visit_counted_gate_openings(void (*visit)(void *, int, int, int, const int *, int), void *context)
{
	if (!xl_level_extensions_active() || (Game_mode & GM_MULTI) || !visit || actions.empty())
		return;
	for (int master = 0; master < Num_triggers; ++master) {
		const auto gate = xl_route_counted_master_opening(master);
		const int remaining = Triggers[master].value;
		if (gate.opening < 0 || remaining > static_cast<int>(actions.size()))
			continue;
		if (remaining == 0) {
			// The regular scheduler owns the transition after the final removal
			visit(context, master, gate.opening, gate.timed_master, nullptr, 0);
			continue;
		}
		std::vector<int> owners;
		bool ambiguous = false;
		for (const auto &entry : actions) {
			const auto &action = entry.action;
			if (action.type != 32 || !bound(entry) || (action.flags & TF_DISABLED))
				continue;
			int matches = 0;
			for (int link = 0; link < action.num_links; ++link) {
				const int segment = action.seg[link], side = action.side[link];
				if (segment < 0 || segment >= Num_segments || side < 0 || side >= 6)
					continue;
				const int wall = Segments[segment].sides[side].wall_num;
				if (wall >= 0 && wall < Num_walls && wall_trigger_index(Walls[wall].trigger) == master)
					++matches;
			}
			if (matches == 0)
				continue;
			const auto &object = Objects[entry.owner];
			const bool eligible_robot = object.type == OBJ_ROBOT && object.id >= 0 && object.id < N_robot_types &&
			                            !Robot_info[object.id].boss_flag && !Robot_info[object.id].companion;
			if (matches != 1 || entry.operated || (action.flags & ~TF_ONE_SHOT) ||
			    (object.flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED | OF_EXPLODING)) ||
			    (object.type != OBJ_HOSTAGE && !eligible_robot) ||
			    std::find(owners.begin(), owners.end(), entry.owner) != owners.end()) {
				ambiguous = true;
				break;
			}
			if (std::any_of(actions.begin(), actions.end(), [&](const auto &other) {
				    const bool light_only = other.action.type == TT_LIGHT_OFF || other.action.type == TT_LIGHT_ON;
				    return other.owner == entry.owner && &other != &entry && bound(other) &&
				           !(other.action.flags & TF_DISABLED) && other.action.type != 32 &&
				           !(eligible_robot && other.action.type == 26) &&
				           !(object.type == OBJ_HOSTAGE && (hostage_door_action(other.action) ||
				                                            (other.action.type == 29 && !other.action.num_links && !(other.action.flags & ~TF_ONE_SHOT)))) &&
				           !(light_only && !(other.action.flags & ~(TF_ONE_SHOT | TF_NO_MESSAGE)));
			    })) {
				ambiguous = true;
				break;
			}
			owners.push_back(entry.owner);
		}
		if (!ambiguous && static_cast<int>(owners.size()) == remaining)
			visit(context, master, gate.opening, gate.timed_master, owners.data(), static_cast<int>(owners.size()));
	}
}

std::vector<xl_route_gate> xl_route_pickup_gates(int target_segment)
{
	std::vector<xl_route_gate> result;
	if (!xl_level_extensions_active() || target_segment < 0 || target_segment >= Num_segments)
		return result;
	for (int index = 0; index < static_cast<int>(actions.size()); ++index) {
		const auto &entry = actions[index];
		const auto &action = entry.action;
		if (!bound(entry) || (action.flags & TF_DISABLED) ||
		    (action.type != TT_OPEN_DOOR && action.type != TT_OPEN_WALL))
			continue;
		const auto &item = Objects[entry.owner];
		if (item.type != OBJ_POWERUP || (item.flags & OF_SHOULD_BE_DEAD))
			continue;
		const int links = std::clamp(int(action.num_links), 0, MAX_WALLS_PER_LINK);
		for (int link = 0; link < links; ++link) {
			const int side = action.side[link];
			if (action.seg[link] == target_segment && side >= 0 && side < 6 &&
			    Segments[target_segment].children[side] >= 0 &&
			    !(WALL_IS_DOORWAY(&Segments[target_segment], side) & WID_FLY_FLAG))
				result.push_back({ xl_route_gate_kind::pickup, item.segnum, -1, entry.owner, entry.signature,
				                   index, target_segment, side, false });
		}
	}
	return result;
}

bool xl_route_pickup_gate_operated(const xl_route_gate &gate)
{
	if (gate.trigger < 0 || gate.trigger >= xl_object_trigger_count())
		return false;
	const auto &entry = actions[gate.trigger];
	return entry.signature == gate.source_signature && entry.operated;
}

std::vector<xl_route_gate> xl_route_pending_object_gates()
{
	std::vector<xl_route_gate> result;
	if (!xl_level_extensions_active())
		return result;
	for (int index = 0; index < static_cast<int>(actions.size()); ++index) {
		const auto &entry = actions[index];
		const auto &action = entry.action;
		if (entry.operated || action.type != TT_ILLUSORY_WALL || (action.flags & TF_DISABLED) || !bound(entry))
			continue;
		const auto &owner = Objects[entry.owner];
		if (owner.type != OBJ_ROBOT || owner.shields >= 0 || !(owner.flags & OF_EXPLODING) || (owner.flags & OF_DESTROYED))
			continue;
		const bool removal_pending = (owner.flags & OF_SHOULD_BE_DEAD) ||
		                             std::any_of(Objects, Objects + Highest_object_index + 1, [&](const object &effect) {
			                             return effect.type == OBJ_FIREBALL && effect.control_type == CT_EXPLOSION &&
			                                    effect.ctype.expl_info.delete_objnum == entry.owner &&
			                                    (effect.ctype.expl_info.spawn_time >= 0 || effect.ctype.expl_info.delete_time >= 0);
		                             });
		if (!removal_pending)
			continue;
		for (int link = 0; link < action.num_links; ++link) {
			const int segment = action.seg[link], side = action.side[link];
			if (segment < 0 || segment >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
				continue;
			const int wall = Segments[segment].sides[side].wall_num;
			if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_CLOSED ||
			    Segments[segment].children[side] < 0 || (WALL_IS_DOORWAY(&Segments[segment], side) & WID_FLY_FLAG))
				continue;
			result.push_back({ xl_route_gate_kind::wait_for_object_removal, segment, side, entry.owner, entry.signature,
			                   index, segment, side, false });
		}
	}
	return result;
}

bool xl_route_robot_unlock_gate(int owner, int target_segment, int target_side, xl_route_gate &gate)
{
	if (!xl_level_extensions_active() || owner < 0 || owner > Highest_object_index || Objects[owner].type != OBJ_ROBOT ||
	    target_segment < 0 || target_segment >= Num_segments || target_side < 0 || target_side >= MAX_SIDES_PER_SEGMENT)
		return false;
	const int wall = Segments[target_segment].sides[target_side].wall_num;
	if (wall < 0 || wall >= Num_walls || Walls[wall].type != WALL_DOOR || !(Walls[wall].flags & WALL_DOOR_LOCKED))
		return false;
	for (int index = 0; index < static_cast<int>(actions.size()); ++index) {
		const auto &entry = actions[index];
		const auto &action = entry.action;
		if (entry.owner != owner || !bound(entry) || entry.operated || action.type != TT_UNLOCK_DOOR ||
		    (action.flags & ~TF_ONE_SHOT) || action.time > 0 || action.num_links > MAX_WALLS_PER_LINK)
			continue;
		for (int link = 0; link < action.num_links; ++link)
			if (action.seg[link] == target_segment && action.side[link] == target_side) {
				gate = { xl_route_gate_kind::shoot_gate_robot, Objects[owner].segnum, -1, owner, entry.signature,
					     index, target_segment, target_side, true };
				return true;
			}
	}
	return false;
}

bool xl_route_object_removal_gate_operated(const xl_route_gate &gate)
{
	if (gate.trigger < 0 || gate.trigger >= xl_object_trigger_count())
		return false;
	const auto &entry = actions[gate.trigger];
	return entry.authored_owner == gate.source_object && entry.signature == gate.source_signature &&
	       entry.operated && entry.owner < 0;
}

extern "C" int xl_object_teleport_action(const trigger *action, int object_index, int *destination)
{
	if (!xl_level_extensions_active() || !action || !destination || !xl_wall_teleport_actor(object_index) || action->num_links < 0 || action->num_links > MAX_WALLS_PER_LINK) return 1;
	for (int i = 0; i < action->num_links; ++i)
		if (action->seg[i] < 0 || action->seg[i] > Highest_segment_index) return 1;
	if (!action->num_links) return 0;
	int segment = action->seg[0];
	if (action->num_links > 1) {
		bool distinct = false;
		for (int i = 1; i < action->num_links; ++i) distinct |= action->seg[i] != segment;
		if (!distinct) return 1;
		do {
			segment = action->seg[d_rand() % action->num_links];
		} while (segment == *destination);
		*destination = segment;
	}
	auto &object = Objects[object_index];
	if (object.segnum != segment) {
		compute_segment_center(&object.pos, &Segments[segment]);
		obj_relink(object_index, segment);
		xl_boss_object_teleported(object_index);
	}
	return 0;
}

void xl_object_trigger_load(const xl_compat::Inventory &level)
{
	if (level.object_trigger_records.size() > DXX_XL_MAX_TRIGGERS) throw std::runtime_error("object trigger capacity exceeds 254 inspected records");
	xl_object_trigger_clear();
	for (const auto &record : level.object_trigger_records) {
		const auto &source = record.action;
		const bool camera_binding = source.type == 16 && record.object >= 0 && record.object <= Highest_object_index &&
		                            (Objects[record.object].type == 16 || Objects[record.object].type == OBJ_ROBOT || Objects[record.object].type == 20);
		if ((source.type > 14 && source.type != 15 && !camera_binding && !xl_compat::legacy_smoke_action(source.type) && source.type != 19 && source.type != 25 && source.type != 26 && source.type != 28 && source.type != 29 && source.type != 30 && source.type != 34 && source.type != 36 && (source.type < 31 || source.type > 33)) || (source.flags & ~flags_mask) || source.targets.size() > MAX_WALLS_PER_LINK || (source.type == 28 && source.targets.empty()))
			throw std::runtime_error("object trigger action or flags are not implemented");
		ObjectAction entry;
		entry.audio_key = DXX_XL_MAX_TRIGGERS + int(actions.size());
		entry.authored_owner = entry.owner = record.object;
		if (entry.owner >= 0) {
			if (entry.owner > Highest_object_index || Objects[entry.owner].type == OBJ_NONE)
				throw std::runtime_error("object trigger owner is missing after level loading");
			entry.signature = Objects[entry.owner].signature;
		}
		entry.action.type = source.type;
		entry.action.flags = source.flags;
		entry.action.value = source.type == 31 ? 0 : source.value;
		// CTrigger::Read clears other attached timers, including
		// mine shakes, which then use their default duration.
		entry.action.time = source.type == 25 || source.type == 29 || source.type == 30 ? source.time : -1;
		const auto targets = xl_compat::effect_targets(source, level.segments.size(), level.objects.size(), true);
		entry.action.num_links = static_cast<short>(targets.size());
		for (std::size_t link = 0; link < targets.size(); ++link) {
			entry.action.seg[link] = targets[link][0];
			entry.action.side[link] = targets[link][1];
		}
		actions.push_back(entry);
	}
	if (!actions.empty()) sort_actions(0, static_cast<int>(actions.size()) - 1);
	authored = actions;
	// Keep topology across lock and wall changes. Only damage-time spawning
	// (26) can accompany this action without another removal effect.
	for (std::size_t i = 0; i < actions.size(); ++i) {
		const auto &entry = actions[i];
		const auto &action = entry.action;
		if (entry.owner < 0 || (action.type != TT_UNLOCK_DOOR && action.type != TT_OPEN_WALL) || (action.flags & ~TF_ONE_SHOT) ||
		    Objects[entry.owner].type != OBJ_ROBOT || (i && actions[i - 1].owner == entry.owner))
			continue;
		// Actions are sorted by owner then type.
		std::size_t next = i + 1;
		while (next < actions.size() && actions[next].owner == entry.owner && actions[next].action.type == 26)
			++next;
		if (next < actions.size() && actions[next].owner == entry.owner)
			continue;
		for (int j = 0; j < action.num_links; ++j) {
			const int room = action.seg[j], side = action.side[j];
			if (room < 0 || room >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
				continue;
			const int wall = Segments[room].sides[side].wall_num;
			if (wall >= 0 && wall < Num_walls && wall < DXX_XL_MAX_WALLS) {
				const short link = static_cast<short>(i + 1);
				if (robot_unlock[wall] != link)
					robot_unlock[wall] = robot_unlock[wall] ? -1 : link;
			}
		}
	}
	// Resolve stable reverse links once. Leave timed and mixed-owner
	// sequences to the full planner.
	xl_visit_counted_gate_openings([](void *, int master, int opening, int timer, const int *owners, int count) {
		if (timer >= 0 || count <= 0 || count > MAX_WALLS_PER_LINK || Triggers[master].num_links != 1)
			return;
		CountedUnlock group{ master, opening, {} };
		for (int i = 0; i < count; ++i) {
			if (Objects[owners[i]].type != OBJ_ROBOT)
				return;
			auto it = std::find_if(actions.begin(), actions.end(), [&](const ObjectAction &entry) {
				return entry.owner == owners[i] && entry.action.type == 32 && !(entry.action.flags & TF_DISABLED);
			});
			if (it == actions.end() || it->action.num_links != 1)
				return;
			const int seg = it->action.seg[0], side = it->action.side[0];
			if (seg < 0 || seg >= Num_segments || side < 0 || side >= MAX_SIDES_PER_SEGMENT)
				return;
			const int wall = Segments[seg].sides[side].wall_num;
			if (wall < 0 || wall >= Num_walls || wall_trigger_index(Walls[wall].trigger) != master)
				return;
			group.bindings.push_back(static_cast<int>(it - actions.begin()));
		}
		const auto &action = Triggers[opening];
		const auto link = static_cast<short>(-2 - static_cast<int>(counted_unlocks.size()));
		counted_unlocks.push_back(std::move(group));
		for (int i = 0; i < action.num_links; ++i) {
			const int wall = Segments[action.seg[i]].sides[action.side[i]].wall_num;
			if (wall >= 0 && wall < DXX_XL_MAX_WALLS && robot_unlock[wall] != link)
				robot_unlock[wall] = robot_unlock[wall] ? -1 : link;
		}
	},
	                               nullptr);
}

extern "C" int xl_route_robot_unlock_owners(void *, int wall, int *owners, int capacity)
{
	if (!xl_level_extensions_active() || wall < 0 || wall >= Num_walls || wall >= DXX_XL_MAX_WALLS || capacity < 1 || !owners)
		return 0;
	const int index = robot_unlock[wall];
	if (!index || index == -1)
		return 0;
	if (index < -1) {
		const auto &group = counted_unlocks[-index - 2];
		const auto &master = Triggers[group.master];
		if (Walls[wall].type != WALL_CLOSED || (Triggers[group.opening].flags & TF_DISABLED))
			return 0;
		// The last removal enables the master. Its child runs on the
		// next scheduler update, before the wall begins fading.
		if (!master.value && xl_route_autoplay_queued(group.master))
			return -1;
		if (!(master.flags & TF_DISABLED) || master.value <= 0 || master.value > capacity)
			return 0;
		int count = 0;
		for (int binding : group.bindings) {
			const auto &entry = actions[binding];
			if (entry.owner < 0)
				continue;
			if (entry.operated || (entry.action.flags & TF_DISABLED) || !bound(entry) || count >= capacity)
				return 0;
			const auto &owner = Objects[entry.owner];
			if (owner.type != OBJ_ROBOT || (owner.flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED | OF_EXPLODING)))
				return 0;
			owners[count++] = entry.owner;
		}
		return count == master.value ? count : 0;
	}
	const auto &entry = actions[index - 1];
	if (entry.operated || (entry.action.flags & TF_DISABLED) || !bound(entry))
		return 0;
	if (entry.action.type == TT_OPEN_WALL ? Walls[wall].type != WALL_CLOSED : Walls[wall].type != WALL_DOOR)
		return 0;
	const auto &owner = Objects[entry.owner];
	if (owner.type != OBJ_ROBOT || (owner.flags & (OF_SHOULD_BE_DEAD | OF_DESTROYED)))
		return 0;
	owners[0] = entry.owner;
	return 1;
}

extern "C" void xl_object_trigger_clear(void)
{
	counted_unlocks.clear();
	std::fill_n(robot_unlock, DXX_XL_MAX_WALLS, short{});
	actions.clear();
	authored.clear();
}

extern "C" void xl_object_trigger_event(int object_index, int damage)
{
	if (!xl_level_extensions_active() || object_index < 0 || object_index > Highest_object_index) return;
	const auto &object = Objects[object_index];
	if (object.type != OBJ_ROBOT && object.type != OBJ_DEBRIS && object.type != OBJ_CNTRLCEN && object.type != OBJ_HOSTAGE && object.type != OBJ_POWERUP) return;
	if (damage && object.type != OBJ_ROBOT) return;
	for (auto &entry : actions) {
		if (entry.owner != object_index) continue;
		if (!bound(entry)) {
			entry.owner = -1;
			continue;
		}
		auto &action = entry.action;
		if (bool(damage) == (action.type == 14 || action.type == 26)) {
			bool fire = true;
			if (damage) {
				const auto value = action.value >= F1_0 ? action.value / F1_0 : action.value;
				const auto threshold = 10 - std::int64_t(value);
				fire = threshold < 10 && static_cast<int>(remaining_shields(object) * 100) <= threshold * 10;
				if (fire && !(action.flags & 8)) action.value = 0;
			}
			if (fire) operate(entry);
		}
		// Removal consumes the binding even for disabled or damage-only actions
		if (!damage) entry.owner = -1;
	}
}

extern "C" void xl_object_trigger_frame(void)
{
	if (!xl_level_extensions_active()) return;
	for (auto &entry : actions)
		if ((entry.action.flags & 128) && entry.owner >= 0 && !entry.operated) {
			operate(entry);
			entry.action.flags |= TF_DISABLED;
		}
}

extern "C" int xl_object_trigger_count(void)
{
	return xl_level_extensions_active() ? static_cast<int>(actions.size()) : 0;
}

extern "C" int xl_object_trigger_has_attachment(int object)
{
	if (!xl_level_extensions_active() || !xl_wall_teleport_actor(object)) return 0;
	for (const auto &entry : actions)
		if (entry.authored_owner == object && Objects[object].signature == entry.signature) return 1;
	return 0;
}

extern "C" int xl_object_trigger_has_spawn(int object)
{
	if (!xl_level_extensions_active()) return 0;
	for (const auto &entry : actions)
		if (entry.owner == object && entry.action.type == 26 && bound(entry)) return 1;
	return 0;
}

extern "C" int xl_object_trigger_state_get(int index, xl_object_trigger_state *result)
{
	if (!result || index < 0 || index >= xl_object_trigger_count()) return 0;
	auto &entry = actions[index];
	if (entry.owner >= 0 && !bound(entry)) entry.owner = -1;
	*result = { entry.owner, entry.signature, entry.action.type, entry.action.flags, entry.action.value, entry.operated ? 1 : 0, entry.destination };
	return 1;
}

nlohmann::json xl_compat::object_trigger_snapshot()
{
	auto result = nlohmann::json::array();
	for (const auto &entry : actions) {
		const auto &action = entry.action;
		auto segments = nlohmann::json::array(), sides = nlohmann::json::array();
		for (int index = 0; index < MAX_WALLS_PER_LINK; ++index) {
			segments.push_back(int(action.seg[index]));
			sides.push_back(int(action.side[index]));
		}
		result.push_back({ { "authored_owner", entry.authored_owner }, { "owner", entry.owner }, { "signature", entry.signature }, { "destination", entry.destination }, { "audio_key", entry.audio_key }, { "operated", entry.operated }, { "type", int(action.type) }, { "flags", int(action.flags) }, { "value", int(action.value) }, { "time", int(action.time) }, { "num_links", int(action.num_links) }, { "pad", int(action.pad) }, { "segments", segments }, { "sides", sides } });
	}
	return result;
}

extern "C" int xl_object_trigger_restore(const xl_object_trigger_state *states, int count, int apply)
{
	if (count != xl_object_trigger_count() || (!states && count)) return 0;
	for (int i = 0; i < count; ++i) {
		const auto &state = states[i];
		const auto &original = authored[i];
		if (original.action.type == 31 && !xl_object_master_supported(&original.action)) return 0;
		if (state.owner != -1 && state.owner != original.authored_owner) return 0;
		if (state.signature < (original.authored_owner < 0 ? -1 : 0) || (original.authored_owner < 0 && state.signature != -1)) return 0;
		if (state.owner >= 0 && (state.owner > Highest_object_index || Objects[state.owner].type == OBJ_NONE || Objects[state.owner].signature != state.signature)) return 0;
		if (state.operated < 0 || state.operated > 1 || (state.type != original.action.type && (!(original.action.flags & 16) || state.type != opposite(original.action.type)))) return 0;
		if ((state.flags & ~TF_DISABLED) != (original.action.flags & ~TF_DISABLED) || (state.flags & ~flags_mask)) return 0;
		if ((original.action.flags & TF_DISABLED) && !(state.flags & TF_DISABLED)) return 0;
		if (state.value != original.action.value && (state.value != 0 || (original.action.type != 14 && original.action.type != 26) || (original.action.flags & 8))) return 0;
		if (state.destination != 0) {
			bool found = false;
			for (int link = 0; link < original.action.num_links; ++link) found |= original.action.seg[link] == state.destination;
			if (original.action.type != 14 || !found) return 0;
		}
	}
	if (apply)
		for (int i = 0; i < count; ++i) {
			const auto &state = states[i];
			auto &entry = actions[i];
#if defined(__ANDROID__) || defined(DXX_GUIDEBOT_ROUTE_PLANNER)
			if ((entry.action.type == TT_UNLOCK_DOOR || entry.action.type == TT_OPEN_WALL || entry.action.type == 32) &&
			    (entry.owner != state.owner || entry.signature != state.signature || entry.action.flags != state.flags ||
			     entry.operated != (state.operated != 0)))
				escort_route_invalidate_request();
#endif
			entry.owner = state.owner;
			entry.signature = state.signature;
			entry.action.type = state.type;
			entry.action.flags = state.flags;
			entry.action.value = state.value;
			entry.operated = state.operated != 0;
			entry.destination = state.destination;
		}
	return 1;
}
